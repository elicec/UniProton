/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: PCIe 核心数据结构定义
 */

#ifndef _PCIE_CORE_H_
#define _PCIE_CORE_H_

#include "prt_typedef.h"

/* ============ 编译配置默认值 ============ */
#ifndef CONFIG_PCIE_MAX_DEVICES
#define CONFIG_PCIE_MAX_DEVICES     4
#endif
#ifndef CONFIG_PCIE_MAX_IRQ_VECTORS
#define CONFIG_PCIE_MAX_IRQ_VECTORS 8
#endif
#ifndef CONFIG_PCIE_DMA_POOL_COUNT
#define CONFIG_PCIE_DMA_POOL_COUNT  8
#endif
#ifndef CONFIG_PCIE_CAP_CACHE_MAX
#define CONFIG_PCIE_CAP_CACHE_MAX   16
#endif

/* ============ 设备标志位 ============ */
#define PCI_DEV_F_MSI_ENABLED       0x01
#define PCI_DEV_F_MSIX_ENABLED      0x02
#define PCI_DEV_F_MASTER            0x04
#define PCI_DEV_F_ENABLED           0x08
#define PCI_DEV_F_BRIDGE            0x10
#define PCI_DEV_F_DEAD              0x20

/* ============ BAR 信息 ============ */
struct PciBarInfo {
    uint64_t start;
    uint64_t len;
    uint32_t flags;
    uint8_t  parsed : 1;
    uint8_t  mapped : 1;
    uint8_t  reserved : 6;
};

/* ============ Capability 缓存 ============ */
struct PciCapCache {
    uint8_t cap_id[CONFIG_PCIE_CAP_CACHE_MAX];
    uint8_t cap_offset[CONFIG_PCIE_CAP_CACHE_MAX];
    uint8_t count;
};

/* ============ 中断向量 ============ */
struct PciIrqVector {
    uint32_t hw_irq;
    uint16_t msi_index;
    uint16_t flags;
};
#define PCI_IRQ_VEC_FREE     0
#define PCI_IRQ_VEC_MSI      1
#define PCI_IRQ_VEC_MSIX     2

/* PCIe 设备结构体（128 字节） */
struct PciDevice {
    uint16_t vendor;              /* +0 */
    uint16_t device;              /* +2 */
    uint16_t sub_vendor;          /* +4 */
    uint16_t sub_device;          /* +6 */
    uint32_t class_rev;           /* +8 */
    uint16_t bdf;                 /* +12 */
    uint8_t  irq_count;           /* +14 */
    uint8_t  flags;               /* +15 */
    int8_t   drv_idx;             /* +16 */
    int8_t   pool_idx;            /* +17 */
    uint8_t  pad[2];              /* +18 */
    struct PciBarInfo bars[6];    /* +20: 96B */
    struct PciCapCache caps;      /* +116: 33B */
    struct PciIrqVector irq_vecs[CONFIG_PCIE_MAX_IRQ_VECTORS]; /* +149: 8*8=64B */
    uint8_t  irq_mode;            /* PCI_IRQ_MSI / PCI_IRQ_MSIX */
    uint8_t  irq_cap_off;         /* MSI/MSI-X Capability 偏移 */
    uint8_t  _pad2[2];
};  /* 总计: ~220 字节 */

/* PCIe 驱动结构体（32 字节） */
struct PciDeviceId {
    uint16_t vendor;
    uint16_t device;
    uint16_t sub_vendor;
    uint16_t sub_device;
    uint32_t class_mask;
    uint32_t class;
    uintptr_t driver_data;
};

struct PciDriver {
    const char *name;
    const struct PciDeviceId *id_table;
    int  (*probe)(struct PciDevice *dev, const struct PciDeviceId *id);
    void (*remove)(struct PciDevice *dev);
    int8_t  pool_idx;
    int8_t  dev_count;
    uint8_t pad[2];
};

/* ============ 匹配宏 ============ */
#define PCI_ANY_ID  0xffff
#define PCI_DEVICE_ID(_vendor, _device) \
    .vendor = (_vendor), .device = (_device), \
    .sub_vendor = PCI_ANY_ID, .sub_device = PCI_ANY_ID

/* 设备 ID 表哨兵 */
#define PCI_DEVICE_ID_TABLE_END { 0, 0, 0, 0, 0, 0, 0 }

/* ============ 核心 API ============ */
int  PciSubsystemInit(const struct PciConfigOps *cfg_ops);
int  PciRegisterDriver(struct PciDriver *drv);
int  PciUnregisterDriver(struct PciDriver *drv);
struct PciDriver *PciGetDriver(struct PciDevice *dev);
void PciForEachDevice(int (*callback)(struct PciDevice *dev, void *arg), void *arg);

/* 设备操作 */
int  PciEnableDevice(struct PciDevice *dev);
int  PciDisableDevice(struct PciDevice *dev);
void PciSetMaster(struct PciDevice *dev);
void PciClearMaster(struct PciDevice *dev);

/* BAR 操作 */
int  PciBarGet(struct PciDevice *dev, uint8_t bar, struct PciBarInfo *info);
int  PciBarMap(struct PciDevice *dev, uint8_t bar, uintptr_t *va);
int  PciBarUnmap(struct PciDevice *dev, uint8_t bar);

/* BAR 便捷宏 */
#define pci_resource_start(dev, bar)  ((dev)->bars[(bar)].start)
#define pci_resource_len(dev, bar)    ((dev)->bars[(bar)].len)
#define pci_resource_flags(dev, bar)  ((dev)->bars[(bar)].flags)

#endif /* _PCIE_CORE_H_ */