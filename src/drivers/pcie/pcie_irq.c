/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: PCIe 中断管理实现 - MSI/MSI-X 支持
 *
 * C6678 平台：MSI 通过 PCIe 控制器的 OB 区域写消息地址触发
 */

#include "pcie.h"
#include "pcie_core.h"
#include "pcie_irq.h"
#include "pcie_cap.h"
#include "pcie_plat.h"

/* 外部平台操作集 */
extern const struct PciPlatOps *g_pcie_plat_ops(void);
static const struct PciPlatOps *get_plat_ops(void) { return g_pcie_plat_ops(); }

/* ============ MSI 使能 ============ */
static int pci_msi_enable(struct PciDevice *dev, int nvec)
{
    uint16_t bdf = dev->bdf;
    uint8_t cap_off = dev->irq_cap_off;
    uint16_t ctrl;
    int i;

    if (cap_off == 0) {
        PCIE_ERR("MSI cap not found");
        return -1;
    }

    /* 分配硬件中断 */
    uint32_t hw_irqs[CONFIG_PCIE_MAX_IRQ_VECTORS];
    const struct PciPlatOps *plat = get_plat_ops();
    int allocated;

    if (plat == NULL || plat->irq_alloc == NULL) {
        PCIE_ERR("platform irq_alloc not available");
        return -1;
    }

    allocated = plat->irq_alloc(nvec, hw_irqs);
    if (allocated <= 0) {
        PCIE_ERR("irq_alloc failed");
        return -1;
    }

    /* 配置 MSI 地址和数据 */
    uintptr_t msi_addr = plat->msi_get_addr ? plat->msi_get_addr() : 0;
    uint32_t msi_data = hw_irqs[0];  /* 第一个中断号 */

    PciCfgWrite32(bdf, cap_off + PCI_MSI_ADDR_LO, (uint32_t)(msi_addr & 0xffffffff));

    ctrl = PciCfgRead16(bdf, cap_off + PCI_MSI_CAP_CTRL);
    if (ctrl & PCI_MSI_CTRL_64BIT) {
        PciCfgWrite32(bdf, cap_off + PCI_MSI_ADDR_HI, (uint32_t)(msi_addr >> 32));
        PciCfgWrite16(bdf, cap_off + PCI_MSI_DATA_64, (uint16_t)msi_data);
    } else {
        PciCfgWrite16(bdf, cap_off + PCI_MSI_DATA_32, (uint16_t)msi_data);
    }

    /* 记录向量 */
    for (i = 0; i < allocated; i++) {
        dev->irq_vecs[i].hw_irq = hw_irqs[i];
        dev->irq_vecs[i].msi_index = (uint16_t)i;
        dev->irq_vecs[i].flags = PCI_IRQ_VEC_MSI;
    }
    dev->irq_count = (uint8_t)allocated;
    dev->irq_mode = PCI_IRQ_MSI;
    dev->flags |= PCI_DEV_F_MSI_ENABLED;

    /* 使能 MSI */
    ctrl |= PCI_MSI_CTRL_ENABLE;
    PciCfgWrite16(bdf, cap_off + PCI_MSI_CAP_CTRL, ctrl);

    PCIE_DBG("MSI enabled: %d vectors, cap_offset=0x%x", allocated, cap_off);
    return allocated;
}

/* ============ MSI-X 使能 ============ */
static int pci_msix_enable(struct PciDevice *dev, int nvec)
{
    uint16_t bdf = dev->bdf;
    uint8_t cap_off = dev->irq_cap_off;
    uint32_t table_offset, table_bir;
    uint16_t ctrl;
    int i;

    if (cap_off == 0) {
        PCIE_ERR("MSI-X cap not found");
        return -1;
    }

    /* 读取 MSI-X Table 位置 */
    table_offset = PciCfgRead32(bdf, cap_off + PCI_MSIX_TABLE_OFFSET);
    table_bir = table_offset & PCI_MSIX_TABLE_BIR;
    table_offset &= ~PCI_MSIX_TABLE_BIR;

    /* 获取 BAR 基地址 */
    uintptr_t table_pa;
    if (table_bir < 6) {
        struct PciBarInfo info;
        if (PciBarGet(dev, (uint8_t)table_bir, &info) != 0 || info.len == 0) {
            PCIE_ERR("MSI-X table BAR%d invalid", table_bir);
            return -1;
        }
        table_pa = (uintptr_t)(info.start + table_offset);
    } else {
        PCIE_ERR("MSI-X table BIR%d not supported", table_bir);
        return -1;
    }

    /* 分配硬件中断 */
    uint32_t hw_irqs[CONFIG_PCIE_MAX_IRQ_VECTORS];
    const struct PciPlatOps *plat = get_plat_ops();
    int allocated;

    if (plat == NULL || plat->irq_alloc == NULL) {
        PCIE_ERR("platform irq_alloc not available");
        return -1;
    }

    allocated = plat->irq_alloc(nvec, hw_irqs);
    if (allocated <= 0) {
        PCIE_ERR("irq_alloc failed");
        return -1;
    }

    /* 映射 MSI-X Table */
    uintptr_t msix_table_va = table_pa;
    if (plat && plat->mmu_map) {
        plat->mmu_map(table_pa, (size_t)(allocated * PCI_MSIX_ENTRY_SIZE), &msix_table_va);
    }

    /* 获取 MSI 地址 */
    uintptr_t msi_addr = plat->msi_get_addr ? plat->msi_get_addr() : 0;

    /* 写入 MSI-X Table 条目 */
    for (i = 0; i < allocated; i++) {
        volatile uint32_t *entry = (volatile uint32_t *)(msix_table_va + i * PCI_MSIX_ENTRY_SIZE);
        entry[0] = (uint32_t)(msi_addr & 0xffffffff);       /* Msg Address Low */
        entry[1] = (uint32_t)(msi_addr >> 32);               /* Msg Address High */
        entry[2] = hw_irqs[i];                                /* Msg Data */
        entry[3] = 0;                                         /* Vector Control: unmasked */
    }

    /* 记录向量 */
    for (i = 0; i < allocated; i++) {
        dev->irq_vecs[i].hw_irq = hw_irqs[i];
        dev->irq_vecs[i].msi_index = (uint16_t)i;
        dev->irq_vecs[i].flags = PCI_IRQ_VEC_MSIX;
    }
    dev->irq_count = (uint8_t)allocated;
    dev->irq_mode = PCI_IRQ_MSIX;
    dev->flags |= PCI_DEV_F_MSIX_ENABLED;

    /* 使能 MSI-X */
    ctrl = PciCfgRead16(bdf, cap_off + PCI_MSIX_CAP_CTRL);
    ctrl |= PCI_MSIX_CTRL_ENABLE;
    PciCfgWrite16(bdf, cap_off + PCI_MSIX_CAP_CTRL, ctrl);

    PCIE_DBG("MSI-X enabled: %d vectors", allocated);
    return allocated;
}

/* ============ 公共 API ============ */
int PciAllocIrqVectors(struct PciDevice *dev, unsigned int min_vecs,
    unsigned int max_vecs, unsigned int flags)
{
    uint8_t cap_off;

    if (dev == NULL) return -1;

    if (max_vecs > CONFIG_PCIE_MAX_IRQ_VECTORS) {
        max_vecs = CONFIG_PCIE_MAX_IRQ_VECTORS;
    }

    if (flags & PCI_IRQ_MSIX) {
        cap_off = PciCapFind(dev, PCI_CAP_ID_MSIX);
        if (cap_off == 0) {
            PCIE_DBG("MSI-X not supported, try MSI");
            flags &= ~PCI_IRQ_MSIX;
            flags |= PCI_IRQ_MSI;
        } else {
            dev->irq_cap_off = cap_off;
            return pci_msix_enable(dev, (int)max_vecs);
        }
    }

    if (flags & PCI_IRQ_MSI) {
        cap_off = PciCapFind(dev, PCI_CAP_ID_MSI);
        if (cap_off == 0) {
            PCIE_ERR("MSI not supported");
            return -1;
        }
        dev->irq_cap_off = cap_off;
        return pci_msi_enable(dev, (int)max_vecs);
    }

    PCIE_ERR("unsupported IRQ flags: 0x%x", flags);
    return -1;
}

int PciIrqVector(struct PciDevice *dev, int idx)
{
    if (dev == NULL || idx < 0 || idx >= dev->irq_count) return 0;
    return (int)dev->irq_vecs[idx].hw_irq;
}

void PciFreeIrqVectors(struct PciDevice *dev)
{
    const struct PciPlatOps *plat = get_plat_ops();
    uint16_t bdf;
    uint16_t ctrl;

    if (dev == NULL || dev->irq_count == 0) return;

    bdf = dev->bdf;

    /* 禁用 MSI/MSI-X */
    if (dev->flags & PCI_DEV_F_MSIX_ENABLED) {
        ctrl = PciCfgRead16(bdf, dev->irq_cap_off + PCI_MSIX_CAP_CTRL);
        ctrl &= ~PCI_MSIX_CTRL_ENABLE;
        PciCfgWrite16(bdf, dev->irq_cap_off + PCI_MSIX_CAP_CTRL, ctrl);
    } else if (dev->flags & PCI_DEV_F_MSI_ENABLED) {
        ctrl = PciCfgRead16(bdf, dev->irq_cap_off + PCI_MSI_CAP_CTRL);
        ctrl &= ~PCI_MSI_CTRL_ENABLE;
        PciCfgWrite16(bdf, dev->irq_cap_off + PCI_MSI_CAP_CTRL, ctrl);
    }

    /* 释放硬件中断 */
    if (plat && plat->irq_free) {
        uint32_t hw_irqs[CONFIG_PCIE_MAX_IRQ_VECTORS];
        int i;
        for (i = 0; i < dev->irq_count; i++) {
            hw_irqs[i] = dev->irq_vecs[i].hw_irq;
        }
        plat->irq_free(hw_irqs, dev->irq_count);
    }

    dev->irq_count = 0;
    dev->flags &= ~(PCI_DEV_F_MSI_ENABLED | PCI_DEV_F_MSIX_ENABLED);
}

int PciRequestIrq(struct PciDevice *dev, int idx,
    void (*handler)(uintptr_t), uintptr_t arg, uint16_t prio)
{
    int hw_irq;

    if (dev == NULL || handler == NULL) return -1;
    hw_irq = PciIrqVector(dev, idx);
    if (hw_irq <= 0) return -1;

    /* 使用平台中断注册接口 */
    /* 注意：具体实现依赖平台的 PRT_HwiSetAttr/PRT_HwiCreate 接口 */
    extern uint32_t PRT_HwiSetAttr(uint32_t hwiNum, uint16_t hwiPrio, uint16_t mode);
    extern uint32_t PRT_HwiCreate(uint32_t hwiNum, void (*handler)(uintptr_t), uintptr_t arg);
    extern uint32_t PRT_HwiEnable(uint32_t hwiNum);

    uint32_t ret;
    ret = PRT_HwiSetAttr((uint32_t)hw_irq, prio, 0x4000);  /* OS_HWI_MODE_ENGROSS */
    if (ret != 0) {
        PCIE_ERR("HwiSetAttr irq=%d failed: %d", hw_irq, ret);
        return -1;
    }

    ret = PRT_HwiCreate((uint32_t)hw_irq, handler, arg);
    if (ret != 0) {
        PCIE_ERR("HwiCreate irq=%d failed: %d", hw_irq, ret);
        return -1;
    }

    ret = PRT_HwiEnable((uint32_t)hw_irq);
    if (ret != 0) {
        PCIE_ERR("HwiEnable irq=%d failed: %d", hw_irq, ret);
        return -1;
    }

    return 0;
}

int PciFreeIrq(struct PciDevice *dev, int idx)
{
    int hw_irq;
    extern uint32_t PRT_HwiDisable(uint32_t hwiNum);
    extern uint32_t PRT_HwiDelete(uint32_t hwiNum);

    if (dev == NULL) return -1;
    hw_irq = PciIrqVector(dev, idx);
    if (hw_irq <= 0) return -1;

    PRT_HwiDisable((uint32_t)hw_irq);
    PRT_HwiDelete((uint32_t)hw_irq);
    return 0;
}

int PciIrqSetAffinity(struct PciDevice *dev, int idx, uint32_t core_mask)
{
    int hw_irq = PciIrqVector(dev, idx);
    if (hw_irq <= 0) return -1;
    /* 平台相关的中断亲和性设置 */
    extern uint32_t PRT_HwiSetAffinity(uint32_t hwiNum, uint32_t coreMask);
    return (int)PRT_HwiSetAffinity((uint32_t)hw_irq, core_mask);
}