/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: PCIe 配置空间访问实现
 *              支持 C6678 控制器本地访问 + 通用 ECAM MMIO
 */

#include "prt_typedef.h"
#include "pcie_config.h"
#include "pcie.h"

/* 全局配置空间操作集 */
const struct PciConfigOps *g_pci_cfg_ops;

int PciConfigInit(const struct PciConfigOps *ops)
{
    if (ops == NULL || ops->read == NULL || ops->write == NULL) {
        PCIE_ERR("invalid config ops");
        return -1;
    }
    g_pci_cfg_ops = ops;
    return 0;
}

/*
 * 通用 ECAM MMIO 配置空间访问
 * ECAM 地址计算: base + (bdf << 12) + offset
 */
static uintptr_t g_ecam_base;

void PcieConfigEcamSetBase(uintptr_t base)
{
    g_ecam_base = base;
}

static uint32_t ecam_read(uint16_t bdf, uint8_t offset, uint8_t width)
{
    volatile uint8_t  *addr8;
    volatile uint16_t *addr16;
    volatile uint32_t *addr32;
    uintptr_t addr = g_ecam_base + (((uintptr_t)bdf) << 12) + offset;

    switch (width) {
    case PCI_CFG_WIDTH_BYTE:
        addr8 = (volatile uint8_t *)addr;
        return *addr8;
    case PCI_CFG_WIDTH_HALFWORD:
        addr16 = (volatile uint16_t *)addr;
        return *addr16;
    case PCI_CFG_WIDTH_WORD:
        addr32 = (volatile uint32_t *)addr;
        return *addr32;
    default:
        return 0xffffffff;
    }
}

static void ecam_write(uint16_t bdf, uint8_t offset, uint8_t width, uint32_t val)
{
    volatile uint8_t  *addr8;
    volatile uint16_t *addr16;
    volatile uint32_t *addr32;
    uintptr_t addr = g_ecam_base + (((uintptr_t)bdf) << 12) + offset;

    switch (width) {
    case PCI_CFG_WIDTH_BYTE:
        addr8 = (volatile uint8_t *)addr;
        *addr8 = (uint8_t)val;
        break;
    case PCI_CFG_WIDTH_HALFWORD:
        addr16 = (volatile uint16_t *)addr;
        *addr16 = (uint16_t)val;
        break;
    case PCI_CFG_WIDTH_WORD:
        addr32 = (volatile uint32_t *)addr;
        *addr32 = val;
        break;
    default:
        break;
    }
}

const struct PciConfigOps g_ecam_config_ops = {
    .read  = ecam_read,
    .write = ecam_write,
};