/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: PCIe 核心逻辑：初始化、枚举、驱动绑定、设备操作
 *
 * 低内存优化：
 *   - 静态池化：所有管理结构使用编译期静态数组
 *   - 位图索引：O(1) 分配/释放，替代链表
 *   - 惰性 BAR 解析：首次访问时读取配置空间
 *   - 受限扫描：平台提供 Bus 范围表
 */

#include "pcie.h"
#include "pcie_core.h"
#include "pcie_config.h"
#include "pcie_cap.h"
#include "pcie_plat.h"
#include "prt_mem.h"

/* ============ 静态池 ============ */
static struct PciDevice g_dev_pool[CONFIG_PCIE_MAX_DEVICES];
static struct PciDriver g_drv_pool[CONFIG_PCIE_MAX_DEVICES];
static uint32_t g_dev_bitmap;
static uint32_t g_drv_bitmap;
static int g_dev_count;
static int g_drv_count;

/* 平台操作集 */
static const struct PciPlatOps *g_plat_ops;

/* 是否已初始化 */
static int g_pcie_inited;

/* ============ 位图池操作 ============ */
static inline int pool_alloc(uint32_t *bitmap, int max)
{
    uint32_t v = ~(*bitmap);
    int idx;
    if (v == 0) return -1;
    /* 查找第一个为0的bit */
    for (idx = 0; idx < max; idx++) {
        if (!(*bitmap & (1U << idx))) {
            *bitmap |= (1U << idx);
            return idx;
        }
    }
    return -1;
}

static inline void pool_free(uint32_t *bitmap, int idx)
{
    *bitmap &= ~(1U << idx);
}

/* ============ BAR 解析 ============ */
static uint32_t decode_bar(uint32_t bar_val)
{
    uint32_t flags;

    if (bar_val & PCI_BASE_ADDRESS_SPACE) {
        flags = bar_val & ~PCI_BASE_ADDRESS_IO_MASK;
        flags |= IORESOURCE_IO;
        return flags;
    }

    flags = bar_val & ~PCI_BASE_ADDRESS_MEM_MASK;
    flags |= IORESOURCE_MEM;
    if (flags & PCI_BASE_ADDRESS_MEM_PREFETCH) {
        flags |= IORESOURCE_PREFETCH;
    }
    if ((bar_val & PCI_BASE_ADDRESS_MEM_TYPE_MASK) == PCI_BASE_ADDRESS_MEM_TYPE_64) {
        flags |= IORESOURCE_MEM_64;
    }
    return flags;
}

static uint64_t pci_bar_size(uint64_t base, uint64_t maxbase, uint64_t mask)
{
    uint64_t size = mask & maxbase;
    if (!size) return 0;
    size = (size & ~(size - 1)) - 1;
    if (base == maxbase && ((base | size) & mask) != mask) return 0;
    return size;
}

static int pci_bar_parse_raw(struct PciDevice *dev, uint8_t bar_idx)
{
    uint32_t l, sz;
    uint64_t l64, sz64, mask64;
    uint16_t bdf = dev->bdf;
    struct PciBarInfo *bar = &dev->bars[bar_idx];

    if (bar->parsed) return 0;

    /* 读 BAR 当前值 */
    l = PciCfgRead32(bdf, PCI_REG_BAR(bar_idx));
    /* 写全1探测 BAR 大小 */
    PciCfgWrite32(bdf, PCI_REG_BAR(bar_idx), 0xffffffff);
    sz = PciCfgRead32(bdf, PCI_REG_BAR(bar_idx));
    /* 恢复原值 */
    PciCfgWrite32(bdf, PCI_REG_BAR(bar_idx), l);

    if (sz == 0xffffffff) sz = 0;
    if (l == 0xffffffff) l = 0;

    bar->flags = decode_bar(l);
    bar->flags |= IORESOURCE_SIZEALIGN;

    if (bar->flags & IORESOURCE_IO) {
        l64 = l & PCI_BASE_ADDRESS_IO_MASK;
        sz64 = sz & PCI_BASE_ADDRESS_IO_MASK;
        mask64 = PCI_BASE_ADDRESS_IO_MASK & (uint32_t)IO_SPACE_LIMIT;
    } else {
        l64 = l & PCI_BASE_ADDRESS_MEM_MASK;
        sz64 = sz & PCI_BASE_ADDRESS_MEM_MASK;
        mask64 = (uint32_t)PCI_BASE_ADDRESS_MEM_MASK;
    }

    /* 64位 BAR 需要读下一个 BAR 寄存器 */
    if (bar->flags & IORESOURCE_MEM_64) {
        uint32_t l_hi, sz_hi;
        l_hi = PciCfgRead32(bdf, PCI_REG_BAR(bar_idx + 1));
        PciCfgWrite32(bdf, PCI_REG_BAR(bar_idx + 1), 0xffffffff);
        sz_hi = PciCfgRead32(bdf, PCI_REG_BAR(bar_idx + 1));
        PciCfgWrite32(bdf, PCI_REG_BAR(bar_idx + 1), l_hi);
        l64 |= ((uint64_t)l_hi << 32);
        sz64 |= ((uint64_t)sz_hi << 32);
        mask64 |= ((uint64_t)~0U << 32);
    }

    sz64 = pci_bar_size(l64, sz64, mask64);
    if (!sz64) {
        bar->flags = 0;
    }

    bar->start = l64;
    bar->len = sz64;
    bar->parsed = 1;

    PCIE_DBG("BAR%d: start=0x%llx len=0x%llx flags=0x%x",
        bar_idx, bar->start, bar->len, bar->flags);

    return (bar->flags & IORESOURCE_MEM_64) ? 1 : 0;
}

/* ============ 设备创建 ============ */
static struct PciDevice *pci_dev_create(uint16_t bdf)
{
    int idx = pool_alloc(&g_dev_bitmap, CONFIG_PCIE_MAX_DEVICES);
    struct PciDevice *dev;

    if (idx < 0) {
        PCIE_ERR("device pool full (max=%d)", CONFIG_PCIE_MAX_DEVICES);
        return NULL;
    }

    dev = &g_dev_pool[idx];
    dev->vendor = PciCfgRead16(bdf, PCI_VENDOR_ID);
    dev->device = PciCfgRead16(bdf, PCI_DEVICE_ID);
    dev->sub_vendor = PciCfgRead16(bdf, PCI_SUBSYSTEM_VENDOR_ID);
    dev->sub_device = PciCfgRead16(bdf, PCI_SUBSYSTEM_ID);
    dev->class_rev = PciCfgRead32(bdf, PCI_CLASS_REVISION);
    dev->bdf = bdf;
    dev->irq_count = 0;
    dev->flags = 0;
    dev->drv_idx = -1;
    dev->pool_idx = (int8_t)idx;

    g_dev_count++;
    return dev;
}

static void pci_dev_destroy(struct PciDevice *dev)
{
    if (dev->flags & PCI_DEV_F_ENABLED) {
        PciDisableDevice(dev);
    }
    pool_free(&g_dev_bitmap, dev->pool_idx);
    g_dev_count--;
}

/* ============ 总线枚举 ============ */
static int pci_bus_enumerate(void)
{
    const struct PciBusRange *ranges;
    int range_count, bus, dev, func;
    int total_devices = 0;

    if (g_plat_ops == NULL || g_plat_ops->get_bus_ranges == NULL) {
        PCIE_ERR("no platform bus ranges");
        return -1;
    }

    ranges = g_plat_ops->get_bus_ranges(&range_count);
    if (ranges == NULL || range_count <= 0) {
        PCIE_ERR("empty bus ranges");
        return -1;
    }

    PCIE_INFO("enumerating %d bus range(s)...", range_count);

    for (bus = 0; bus < range_count; bus++) {
        uint8_t b;
        for (b = ranges[bus].bus_start; b <= ranges[bus].bus_end; b++) {
            for (dev = 0; dev < PCI_DEVICE_NUM_MAX; dev++) {
                uint8_t header_type;
                uint16_t bdf = PCI_BDF(b, dev, 0);
                uint16_t vendor = PciCfgRead16(bdf, PCI_VENDOR_ID);

                if (vendor == 0xffff) continue;

                header_type = PciCfgRead8(bdf, PCI_HEADER_TYPE);
                if ((header_type & PCI_HEADER_TYPE_MASK) != PCI_HEADER_TYPE_NORMAL) {
                    continue; /* 跳过桥设备 */
                }

                {
                    struct PciDevice *pdev = pci_dev_create(bdf);
                    if (pdev == NULL) return total_devices;

                    PciCapParse(pdev);
                    PCIE_INFO("found %04x:%04x at %02x:%02x.%x",
                        pdev->vendor, pdev->device,
                        PCI_BDF_BUS(bdf), PCI_BDF_DEV(bdf), PCI_BDF_FUNC(bdf));
                    total_devices++;

                    if (total_devices >= CONFIG_PCIE_MAX_DEVICES) {
                        PCIE_INFO("max devices reached, stop enumeration");
                        return total_devices;
                    }
                }

                /* 多功能设备 */
                if (header_type & PCI_HEADER_TYPE_MULTI_FUNC) {
                    for (func = 1; func < PCI_FUNCTION_NUM_MAX; func++) {
                        uint16_t fbdf = PCI_BDF(b, dev, func);
                        vendor = PciCfgRead16(fbdf, PCI_VENDOR_ID);
                        if (vendor == 0xffff) continue;

                        {
                            struct PciDevice *pdev = pci_dev_create(fbdf);
                            if (pdev == NULL) return total_devices;
                            PciCapParse(pdev);
                            total_devices++;
                        }
                    }
                }
            }
        }
    }

    PCIE_INFO("enumeration complete: %d device(s) found", total_devices);
    return total_devices;
}

/* ============ 驱动绑定 ============ */
static void pci_driver_bind_all(void)
{
    int i, j;

    for (i = 0; i < CONFIG_PCIE_MAX_DEVICES; i++) {
        struct PciDevice *dev = &g_dev_pool[i];
        if (!(g_dev_bitmap & (1U << i))) continue;
        if (dev->drv_idx >= 0) continue;  /* 已绑定 */

        for (j = 0; j < CONFIG_PCIE_MAX_DEVICES; j++) {
            struct PciDriver *drv = &g_drv_pool[j];
            const struct PciDeviceId *id;
            if (!(g_drv_bitmap & (1U << j))) continue;

            for (id = drv->id_table; id && (id->vendor | id->device) != 0; id++) {
                if ((id->vendor == PCI_ANY_ID || id->vendor == dev->vendor) &&
                    (id->device == PCI_ANY_ID || id->device == dev->device) &&
                    (id->sub_vendor == PCI_ANY_ID || id->sub_vendor == dev->sub_vendor) &&
                    (id->sub_device == PCI_ANY_ID || id->sub_device == dev->sub_device)) {

                    PCIE_INFO("bind %04x:%04x -> %s",
                        dev->vendor, dev->device, drv->name);
                    dev->drv_idx = (int8_t)j;
                    drv->dev_count++;
                    if (drv->probe) {
                        drv->probe(dev, id);
                    }
                    goto next_dev;
                }
            }
        }
next_dev:
        continue;
    }
}

/* ============ 公共 API ============ */
int PciSubsystemInit(const struct PciConfigOps *cfg_ops)
{
    int ret;

    if (g_pcie_inited) {
        PCIE_ERR("already initialized");
        return -1;
    }

    if (cfg_ops == NULL) {
        cfg_ops = &g_ecam_config_ops;
    }

    ret = PciConfigInit(cfg_ops);
    if (ret != 0) return ret;

    if (g_plat_ops && g_plat_ops->early_init) {
        ret = g_plat_ops->early_init();
        if (ret != 0) {
            PCIE_ERR("platform early init failed: %d", ret);
            return ret;
        }
    }

    ret = pci_bus_enumerate();
    if (ret < 0) {
        PCIE_ERR("bus enumeration failed");
        return ret;
    }

    pci_driver_bind_all();

    g_pcie_inited = 1;
    PCIE_INFO("subsystem initialized, %d device(s), %d driver(s)",
        g_dev_count, g_drv_count);
    return 0;
}

int PciRegisterDriver(struct PciDriver *drv)
{
    int idx;

    if (drv == NULL || drv->id_table == NULL) {
        return -1;
    }

    idx = pool_alloc(&g_drv_bitmap, CONFIG_PCIE_MAX_DEVICES);
    if (idx < 0) {
        PCIE_ERR("driver pool full");
        return -1;
    }

    g_drv_pool[idx] = *drv;
    g_drv_pool[idx].pool_idx = (int8_t)idx;
    g_drv_pool[idx].dev_count = 0;
    g_drv_count++;

    PCIE_DBG("driver '%s' registered", drv->name);

    /* 如果已初始化，尝试绑定已有设备 */
    if (g_pcie_inited) {
        int i;
        for (i = 0; i < CONFIG_PCIE_MAX_DEVICES; i++) {
            struct PciDevice *dev = &g_dev_pool[i];
            const struct PciDeviceId *id;

            if (!(g_dev_bitmap & (1U << i))) continue;
            if (dev->drv_idx >= 0) continue;

            for (id = drv->id_table; id && (id->vendor | id->device) != 0; id++) {
                if ((id->vendor == PCI_ANY_ID || id->vendor == dev->vendor) &&
                    (id->device == PCI_ANY_ID || id->device == dev->device)) {
                    dev->drv_idx = (int8_t)idx;
                    g_drv_pool[idx].dev_count++;
                    if (drv->probe) {
                        drv->probe(dev, id);
                    }
                    break;
                }
            }
        }
    }

    return 0;
}

int PciUnregisterDriver(struct PciDriver *drv)
{
    int i;

    if (drv == NULL || drv->pool_idx < 0) return -1;

    /* 先解绑所有设备 */
    for (i = 0; i < CONFIG_PCIE_MAX_DEVICES; i++) {
        if (g_dev_pool[i].drv_idx == drv->pool_idx) {
            if (drv->remove) {
                drv->remove(&g_dev_pool[i]);
            }
            g_dev_pool[i].drv_idx = -1;
        }
    }

    pool_free(&g_drv_bitmap, drv->pool_idx);
    g_drv_count--;
    return 0;
}

struct PciDriver *PciGetDriver(struct PciDevice *dev)
{
    if (dev == NULL || dev->drv_idx < 0) return NULL;
    return &g_drv_pool[dev->drv_idx];
}

void PciForEachDevice(int (*callback)(struct PciDevice *dev, void *arg), void *arg)
{
    int i;
    if (callback == NULL) return;
    for (i = 0; i < CONFIG_PCIE_MAX_DEVICES; i++) {
        if (g_dev_bitmap & (1U << i)) {
            if (callback(&g_dev_pool[i], arg)) break;
        }
    }
}

/* ============ 设备操作 ============ */
int PciEnableDevice(struct PciDevice *dev)
{
    uint16_t cmd;

    if (dev == NULL) return -1;

    cmd = PciCfgRead16(dev->bdf, PCI_COMMAND);
    cmd |= PCI_COMMAND_IO | PCI_COMMAND_MEMORY;
    PciCfgWrite16(dev->bdf, PCI_COMMAND, cmd);
    dev->flags |= PCI_DEV_F_ENABLED;

    return 0;
}

int PciDisableDevice(struct PciDevice *dev)
{
    uint16_t cmd;

    if (dev == NULL) return -1;

    cmd = PciCfgRead16(dev->bdf, PCI_COMMAND);
    cmd &= ~(PCI_COMMAND_MASTER | PCI_COMMAND_IO | PCI_COMMAND_MEMORY);
    PciCfgWrite16(dev->bdf, PCI_COMMAND, cmd);
    dev->flags &= ~(PCI_DEV_F_ENABLED | PCI_DEV_F_MASTER);

    return 0;
}

void PciSetMaster(struct PciDevice *dev)
{
    uint16_t cmd;
    if (dev == NULL) return;

    cmd = PciCfgRead16(dev->bdf, PCI_COMMAND);
    cmd |= PCI_COMMAND_MASTER;
    PciCfgWrite16(dev->bdf, PCI_COMMAND, cmd);
    dev->flags |= PCI_DEV_F_MASTER;
}

void PciClearMaster(struct PciDevice *dev)
{
    uint16_t cmd;
    if (dev == NULL) return;

    cmd = PciCfgRead16(dev->bdf, PCI_COMMAND);
    cmd &= ~PCI_COMMAND_MASTER;
    PciCfgWrite16(dev->bdf, PCI_COMMAND, cmd);
    dev->flags &= ~PCI_DEV_F_MASTER;
}

/* ============ BAR 操作 ============ */
int PciBarGet(struct PciDevice *dev, uint8_t bar_idx, struct PciBarInfo *info)
{
    int ret;

    if (dev == NULL || info == NULL || bar_idx >= 6) return -1;

    if (!dev->bars[bar_idx].parsed) {
        ret = pci_bar_parse_raw(dev, bar_idx);
        if (ret > 0) {
            /* 64位 BAR 占用了下一个 BAR，标记已解析 */
            dev->bars[bar_idx + 1].parsed = 1;
        }
    }

    *info = dev->bars[bar_idx];
    return 0;
}

int PciBarMap(struct PciDevice *dev, uint8_t bar_idx, uintptr_t *va)
{
    struct PciBarInfo info;
    int ret;

    if (dev == NULL || va == NULL || bar_idx >= 6) return -1;

    ret = PciBarGet(dev, bar_idx, &info);
    if (ret != 0) return ret;

    if (info.start == 0 || info.len == 0) {
        PCIE_ERR("BAR%d has no valid resource", bar_idx);
        return -1;
    }

    if (dev->bars[bar_idx].mapped) {
        *va = (uintptr_t)info.start;
        return 0;
    }

    if (info.flags & IORESOURCE_IO) {
        /* IO 空间直接使用物理地址 */
        *va = (uintptr_t)info.start;
    } else {
        /* 内存空间：调用平台 MMU 映射 */
        if (g_plat_ops && g_plat_ops->mmu_map) {
            uintptr_t mapped_va;
            ret = g_plat_ops->mmu_map((uintptr_t)info.start, (size_t)info.len, &mapped_va);
            if (ret != 0) {
                PCIE_ERR("BAR%d mmu_map failed: %d", bar_idx, ret);
                return -1;
            }
            *va = mapped_va;
        } else {
            /* 无 MMU，直接使用物理地址 */
            *va = (uintptr_t)info.start;
        }
    }

    dev->bars[bar_idx].mapped = 1;
    return 0;
}

int PciBarUnmap(struct PciDevice *dev, uint8_t bar_idx)
{
    if (dev == NULL || bar_idx >= 6) return -1;
    if (!dev->bars[bar_idx].mapped) return 0;

    if (g_plat_ops && g_plat_ops->mmu_unmap) {
        g_plat_ops->mmu_unmap((uintptr_t)dev->bars[bar_idx].start,
            (size_t)dev->bars[bar_idx].len);
    }

    dev->bars[bar_idx].mapped = 0;
    return 0;
}

/* ============ 平台接口 ============ */
int PciPlatRegister(const struct PciPlatOps *ops)
{
    if (ops == NULL) return -1;
    g_plat_ops = ops;
    return 0;
}