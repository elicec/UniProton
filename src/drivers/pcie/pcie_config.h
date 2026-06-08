/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: PCIe 配置空间寄存器定义
 *              基于 PCI 3.0 / PCIe 2.0 规范
 */

#ifndef _PCIE_CONFIG_H_
#define _PCIE_CONFIG_H_

#include "prt_typedef.h"

/* ============ BDF 编码（16位紧凑格式） ============ */
#define PCI_BDF(bus, dev, func) \
    ((uint16_t)(((bus) & 0xff) << 8) | (((dev) & 0x1f) << 3) | ((func) & 0x07))
#define PCI_BDF_BUS(bdf)        ((uint8_t)(((bdf) >> 8) & 0xff))
#define PCI_BDF_DEV(bdf)        ((uint8_t)(((bdf) >> 3) & 0x1f))
#define PCI_BDF_FUNC(bdf)       ((uint8_t)((bdf) & 0x07))

/* ============ 配置空间宽度 ============ */
#define PCI_CFG_WIDTH_BYTE      1
#define PCI_CFG_WIDTH_HALFWORD  2
#define PCI_CFG_WIDTH_WORD      4

/* ============ 标准 PCI 配置空间 (Type 0 头) ============ */
#define PCI_VENDOR_ID           0x00    /* 16 bits */
#define PCI_DEVICE_ID           0x02    /* 16 bits */
#define PCI_COMMAND             0x04    /* 16 bits */
#define PCI_COMMAND_IO           0x0001
#define PCI_COMMAND_MEMORY       0x0002
#define PCI_COMMAND_MASTER       0x0004
#define PCI_COMMAND_SPECIAL      0x0008
#define PCI_COMMAND_INVALIDATE   0x0010
#define PCI_COMMAND_VGA_PALETTE  0x0020
#define PCI_COMMAND_PARITY       0x0040
#define PCI_COMMAND_WAIT         0x0080
#define PCI_COMMAND_SERR         0x0100
#define PCI_COMMAND_FAST_BACK    0x0200
#define PCI_COMMAND_INTX_DISABLE 0x0400
#define PCI_COMMAND_DECODE_ENABLE (PCI_COMMAND_MEMORY | PCI_COMMAND_IO)

#define PCI_STATUS              0x06    /* 16 bits */
#define PCI_STATUS_INTERRUPT     0x0008
#define PCI_STATUS_CAP_LIST      0x0010
#define PCI_STATUS_66MHZ         0x0020
#define PCI_STATUS_FAST_BACK     0x0080
#define PCI_STATUS_DEVSEL_MASK   0x0600

#define PCI_CLASS_REVISION      0x08    /* 32 bits: class[31:8] + revision[7:0] */
#define PCI_REVISION_ID         0x08
#define PCI_CLASS_PROG          0x09
#define PCI_CLASS_DEVICE        0x0a

#define PCI_CACHE_LINE_SIZE     0x0c    /* 8 bits */
#define PCI_LATENCY_TIMER       0x0d    /* 8 bits */
#define PCI_HEADER_TYPE         0x0e    /* 8 bits */
#define PCI_HEADER_TYPE_MASK    0x7f
#define PCI_HEADER_TYPE_NORMAL  0x00
#define PCI_HEADER_TYPE_BRIDGE  0x01
#define PCI_HEADER_TYPE_CARDBUS 0x02
#define PCI_HEADER_TYPE_MULTI_FUNC 0x80

#define PCI_BIST                0x0f    /* 8 bits */

/* ============ BAR 寄存器 ============ */
#define PCI_BASE_ADDRESS_0      0x10
#define PCI_BASE_ADDRESS_1      0x14
#define PCI_BASE_ADDRESS_2      0x18
#define PCI_BASE_ADDRESS_3      0x1c
#define PCI_BASE_ADDRESS_4      0x20
#define PCI_BASE_ADDRESS_5      0x24
#define PCI_REG_BAR(bar)        (PCI_BASE_ADDRESS_0 + (4 * (bar)))

#define PCI_BASE_ADDRESS_SPACE          0x01
#define PCI_BASE_ADDRESS_SPACE_IO       0x01
#define PCI_BASE_ADDRESS_SPACE_MEMORY   0x00
#define PCI_BASE_ADDRESS_MEM_TYPE_MASK  0x06
#define PCI_BASE_ADDRESS_MEM_TYPE_32    0x00
#define PCI_BASE_ADDRESS_MEM_TYPE_1M    0x02
#define PCI_BASE_ADDRESS_MEM_TYPE_64    0x04
#define PCI_BASE_ADDRESS_MEM_PREFETCH   0x08
#define PCI_BASE_ADDRESS_MEM_MASK       (~0x0fUL)
#define PCI_BASE_ADDRESS_IO_MASK        (~0x03UL)

/* ============ 其他 Type 0 寄存器 ============ */
#define PCI_CARDBUS_CIS         0x28
#define PCI_SUBSYSTEM_VENDOR_ID 0x2c
#define PCI_SUBSYSTEM_ID        0x2e
#define PCI_ROM_ADDRESS         0x30
#define PCI_ROM_ADDRESS_ENABLE  0x01
#define PCI_CAPABILITY_LIST     0x34    /* 8 bits - Capability 链表指针 */
#define PCI_INTERRUPT_LINE      0x3c
#define PCI_INTERRUPT_PIN       0x3d

/* ============ PCIe 扩展配置空间 ============ */
#define PCI_EXT_CAP_OFFSET      0x100

/* ============ 资源标志 ============ */
#define IORESOURCE_IO           0x00000100
#define IORESOURCE_MEM          0x00000200
#define IORESOURCE_PREFETCH     0x00002000
#define IORESOURCE_MEM_64       0x00100000
#define IORESOURCE_SIZEALIGN    0x00040000
#define IO_SPACE_LIMIT          0xffffff

/* ============ 枚举范围 ============ */
#define PCI_BUS_NUM_MAX         0x100
#define PCI_DEVICE_NUM_MAX      0x20
#define PCI_FUNCTION_NUM_MAX    0x08

/* ============ 配置空间访问操作集 ============ */
struct PciConfigOps {
    uint32_t (*read)(uint16_t bdf, uint8_t offset, uint8_t width);
    void     (*write)(uint16_t bdf, uint8_t offset, uint8_t width, uint32_t val);
};

/* 便捷内联读写 */
static inline uint8_t PciCfgRead8(uint16_t bdf, uint8_t offset)
{
    extern const struct PciConfigOps *g_pci_cfg_ops;
    return (uint8_t)g_pci_cfg_ops->read(bdf, offset, PCI_CFG_WIDTH_BYTE);
}

static inline uint16_t PciCfgRead16(uint16_t bdf, uint8_t offset)
{
    extern const struct PciConfigOps *g_pci_cfg_ops;
    return (uint16_t)g_pci_cfg_ops->read(bdf, offset, PCI_CFG_WIDTH_HALFWORD);
}

static inline uint32_t PciCfgRead32(uint16_t bdf, uint8_t offset)
{
    extern const struct PciConfigOps *g_pci_cfg_ops;
    return g_pci_cfg_ops->read(bdf, offset, PCI_CFG_WIDTH_WORD);
}

static inline void PciCfgWrite8(uint16_t bdf, uint8_t offset, uint8_t val)
{
    extern const struct PciConfigOps *g_pci_cfg_ops;
    g_pci_cfg_ops->write(bdf, offset, PCI_CFG_WIDTH_BYTE, val);
}

static inline void PciCfgWrite16(uint16_t bdf, uint8_t offset, uint16_t val)
{
    extern const struct PciConfigOps *g_pci_cfg_ops;
    g_pci_cfg_ops->write(bdf, offset, PCI_CFG_WIDTH_HALFWORD, val);
}

static inline void PciCfgWrite32(uint16_t bdf, uint8_t offset, uint32_t val)
{
    extern const struct PciConfigOps *g_pci_cfg_ops;
    g_pci_cfg_ops->write(bdf, offset, PCI_CFG_WIDTH_WORD, val);
}

int PciConfigInit(const struct PciConfigOps *ops);

#endif /* _PCIE_CONFIG_H_ */