/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: PCIe 中断管理接口
 */

#ifndef _PCIE_IRQ_H_
#define _PCIE_IRQ_H_

#include "prt_typedef.h"
#include "pcie_core.h"

/* 中断类型标志 */
#define PCI_IRQ_LEGACY  0x01
#define PCI_IRQ_MSI     0x02
#define PCI_IRQ_MSIX    0x04

/* MSI Capability 寄存器偏移 */
#define PCI_MSI_CAP_CTRL        0x02
#define PCI_MSI_CTRL_ENABLE     0x0001
#define PCI_MSI_CTRL_MME_MASK   0x0070
#define PCI_MSI_CTRL_MME_SHIFT  4
#define PCI_MSI_CTRL_64BIT      0x0080
#define PCI_MSI_CTRL_PVM        0x0100

#define PCI_MSI_ADDR_LO         0x04
#define PCI_MSI_ADDR_HI         0x08
#define PCI_MSI_DATA_32         0x08
#define PCI_MSI_DATA_64         0x0c
#define PCI_MSI_MASK_32         0x0c
#define PCI_MSI_MASK_64         0x10
#define PCI_MSI_PENDING_32      0x10
#define PCI_MSI_PENDING_64      0x14

/* MSI-X Capability 寄存器偏移 */
#define PCI_MSIX_CAP_CTRL       0x02
#define PCI_MSIX_CTRL_ENABLE    0x8000
#define PCI_MSIX_CTRL_FMASK     0x4000
#define PCI_MSIX_CTRL_TBL_SIZE  0x07ff

#define PCI_MSIX_TABLE_OFFSET   0x04
#define PCI_MSIX_TABLE_BIR      0x07
#define PCI_MSIX_PBA_OFFSET     0x08
#define PCI_MSIX_PBA_BIR        0x07

/* MSI-X Table 条目 */
#define PCI_MSIX_ENTRY_SIZE     16
#define PCI_MSIX_ENTRY_CTRL_MASK 0x00000001

/* 中断分配 API */
int  PciAllocIrqVectors(struct PciDevice *dev, unsigned int min_vecs,
    unsigned int max_vecs, unsigned int flags);
int  PciIrqVector(struct PciDevice *dev, int idx);
void PciFreeIrqVectors(struct PciDevice *dev);

int  PciRequestIrq(struct PciDevice *dev, int idx,
    void (*handler)(uintptr_t), uintptr_t arg, uint16_t prio);
int  PciFreeIrq(struct PciDevice *dev, int idx);

/* 中断亲和性 */
int PciIrqSetAffinity(struct PciDevice *dev, int idx, uint32_t core_mask);

#endif /* _PCIE_IRQ_H_ */