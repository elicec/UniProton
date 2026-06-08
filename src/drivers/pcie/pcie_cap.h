/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: PCIe Capability 解析接口
 */

#ifndef _PCIE_CAP_H_
#define _PCIE_CAP_H_

#include "prt_typedef.h"
#include "pcie_core.h"

/* 标准 Capability ID */
#define PCI_CAP_ID_PM       0x01
#define PCI_CAP_ID_AGP      0x02
#define PCI_CAP_ID_VPD      0x03
#define PCI_CAP_ID_SLOTID   0x04
#define PCI_CAP_ID_MSI      0x05
#define PCI_CAP_ID_CHSWP    0x06
#define PCI_CAP_ID_PCIX     0x07
#define PCI_CAP_ID_HT       0x08
#define PCI_CAP_ID_VNDR     0x09
#define PCI_CAP_ID_DBG      0x0a
#define PCI_CAP_ID_CCRC     0x0b
#define PCI_CAP_ID_SHPC     0x0c
#define PCI_CAP_ID_SSVID    0x0d
#define PCI_CAP_ID_AGP3     0x0e
#define PCI_CAP_ID_SECDEV   0x0f
#define PCI_CAP_ID_EXP      0x10
#define PCI_CAP_ID_MSIX     0x11
#define PCI_CAP_ID_SATA     0x12
#define PCI_CAP_ID_AF       0x13

/* PCIe 扩展 Capability ID */
#define PCI_EXT_CAP_ID_AER      0x0001
#define PCI_EXT_CAP_ID_VC       0x0002
#define PCI_EXT_CAP_ID_DSN      0x0003
#define PCI_EXT_CAP_ID_PWR      0x0004
#define PCI_EXT_CAP_ID_ATS      0x000f
#define PCI_EXT_CAP_ID_SRIOV    0x0010

/* API */
int      PciCapParse(struct PciDevice *dev);
uint8_t  PciCapFind(struct PciDevice *dev, uint8_t cap_id);
uint32_t PciCapRead(struct PciDevice *dev, uint8_t cap_id,
    uint8_t offset, uint8_t width);
void     PciCapWrite(struct PciDevice *dev, uint8_t cap_id,
    uint8_t offset, uint8_t width, uint32_t val);
int      PciExtCapParse(struct PciDevice *dev);

#endif /* _PCIE_CAP_H_ */