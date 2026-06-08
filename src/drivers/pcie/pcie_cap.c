/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: PCIe Capability 解析实现
 *
 * 低内存优化：
 *   - 仅缓存 Capability ID 和偏移（每项 2 字节）
 *   - 详情按需读配置空间
 */

#include "pcie.h"
#include "pcie_core.h"
#include "pcie_cap.h"
#include "pcie_config.h"

/* ============ 标准 Capability 链表解析 ============ */
int PciCapParse(struct PciDevice *dev)
{
    uint16_t bdf = dev->bdf;
    uint16_t status;
    uint8_t cap_ptr;
    uint8_t count = 0;

    if (dev == NULL) return -1;

    dev->caps.count = 0;

    /* 检查 Capability List 位 */
    status = PciCfgRead16(bdf, PCI_STATUS);
    if (!(status & PCI_STATUS_CAP_LIST)) {
        PCIE_DBG("device %04x:%04x: no capability list",
            dev->vendor, dev->device);
        return 0;  /* 无 Capability 列表，不是错误 */
    }

    cap_ptr = PciCfgRead8(bdf, PCI_CAPABILITY_LIST);

    while (cap_ptr != 0 && count < CONFIG_PCIE_CAP_CACHE_MAX) {
        uint8_t cap_id = PciCfgRead8(bdf, cap_ptr);

        dev->caps.cap_id[count] = cap_id;
        dev->caps.cap_offset[count] = cap_ptr;
        count++;

        cap_ptr = PciCfgRead8(bdf, cap_ptr + 1);  /* Next Capability Pointer */
    }

    dev->caps.count = count;
    PCIE_DBG("device %04x:%04x: %d capabilities cached",
        dev->vendor, dev->device, count);
    return 0;
}

uint8_t PciCapFind(struct PciDevice *dev, uint8_t cap_id)
{
    uint8_t i;

    if (dev == NULL) return 0;

    for (i = 0; i < dev->caps.count; i++) {
        if (dev->caps.cap_id[i] == cap_id) {
            return dev->caps.cap_offset[i];
        }
    }
    return 0;
}

uint32_t PciCapRead(struct PciDevice *dev, uint8_t cap_id,
    uint8_t offset, uint8_t width)
{
    uint8_t cap_off = PciCapFind(dev, cap_id);
    if (cap_off == 0) return 0xffffffff;

    return PciCfgRead32(dev->bdf, cap_off + offset) & ((1U << (width * 8)) - 1);
}

void PciCapWrite(struct PciDevice *dev, uint8_t cap_id,
    uint8_t offset, uint8_t width, uint32_t val)
{
    uint8_t cap_off = PciCapFind(dev, cap_id);
    if (cap_off == 0) return;

    switch (width) {
    case 1: PciCfgWrite8(dev->bdf, cap_off + offset, (uint8_t)val); break;
    case 2: PciCfgWrite16(dev->bdf, cap_off + offset, (uint16_t)val); break;
    case 4: PciCfgWrite32(dev->bdf, cap_off + offset, val); break;
    default: break;
    }
}

/* ============ PCIe 扩展 Capability 解析 ============ */
int PciExtCapParse(struct PciDevice *dev)
{
    uint16_t bdf;
    uint32_t ext_cap;
    uint16_t cap_id, next_off;
    uint8_t count = 0;

    if (dev == NULL) return -1;
    bdf = dev->bdf;

    next_off = PCI_EXT_CAP_OFFSET;

    while (next_off != 0 && next_off < 0x1000 && count < CONFIG_PCIE_CAP_CACHE_MAX) {
        ext_cap = PciCfgRead32(bdf, next_off);
        cap_id = (uint16_t)(ext_cap & 0xffff);
        next_off = (uint16_t)((ext_cap >> 20) & 0xffc);

        if (cap_id == 0) break;

        /* 添加到缓存（区分标准 Cap 和扩展 Cap） */
        if (dev->caps.count < CONFIG_PCIE_CAP_CACHE_MAX) {
            dev->caps.cap_id[dev->caps.count] = (uint8_t)(cap_id & 0xff);
            dev->caps.cap_offset[dev->caps.count] = (uint8_t)(next_off ? next_off : 0);
            dev->caps.count++;
            count++;
        }
    }

    return 0;
}