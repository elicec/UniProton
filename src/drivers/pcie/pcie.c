/*
 * Copyright (c) 2023-2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: PCIe 旧 API 兼容层 - 封装新实现
 *              原有 pcie.c 函数名映射到新模块实现
 */

#include "prt_typedef.h"
#include "pcie.h"

/*
 * 以下函数为旧 API 兼容封装，内部调用新模块实现。
 * 新代码应直接使用 pcie_core.h / pcie_irq.h / pcie_dma.h 中的接口。
 */

/* 设备匹配 */
int pci_match_dev(struct pci_device_id *pci_dev_id_tbl, uint32_t bdf,
    struct pci_device_id **pci_dev_id)
{
    uint16_t vendor, device, subvendor, subdevice, headertype;
    struct pci_device_id *pdid;

    vendor = PciCfgRead16((uint16_t)bdf, PCI_VENDOR_ID);
    device = PciCfgRead16((uint16_t)bdf, PCI_DEVICE_ID);
    if (vendor == 0xffff && device == 0xffff) return 0;

    headertype = PciCfgRead8((uint16_t)bdf, PCI_HEADER_TYPE);
    if ((headertype & PCI_HEADER_TYPE_MASK) != PCI_HEADER_TYPE_NORMAL) return 0;

    subvendor = PciCfgRead16((uint16_t)bdf, PCI_SUBSYSTEM_VENDOR_ID);
    subdevice = PciCfgRead16((uint16_t)bdf, PCI_SUBSYSTEM_ID);

    for (pdid = pci_dev_id_tbl; (pdid->vendor | pdid->device) != 0; pdid++) {
        if ((pdid->device == PCI_ANY_ID || pdid->device == device) &&
            (pdid->vendor == PCI_ANY_ID || pdid->vendor == vendor) &&
            (pdid->subvendor == PCI_ANY_ID || pdid->subvendor == subvendor) &&
            (pdid->subdevice == PCI_ANY_ID || pdid->subdevice == subdevice)) {
            *pci_dev_id = pdid;
            return 1;
        }
    }
    return 0;
}