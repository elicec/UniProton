/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: PCIe 旧 API 兼容层
 */

#ifndef _PCIE_COMPAT_H_
#define _PCIE_COMPAT_H_

#include "pcie_core.h"
#include "pcie_irq.h"
#include "pcie_dma.h"

/* 类型别名 */
#define pci_dev         struct PciDevice
#define pci_driver      struct PciDriver
#define pci_device_id   struct PciDeviceId

/* API 兼容宏 */
#define pci_frame_init(base)        PciSubsystemInit(NULL)
#define pci_register_driver(drv)    PciRegisterDriver(drv)
#define pci_enable_device(dev)      PciEnableDevice(dev)
#define pci_disable_device(dev)     PciDisableDevice(dev)
#define pci_set_master(dev)         PciSetMaster(dev)
#define pci_alloc_irq_vectors(d,mn,mx,f)    PciAllocIrqVectors(d,mn,mx,f)
#define pci_irq_vector(dev, i)              PciIrqVector(dev, i)
#define pci_request_regions(dev, n)         PciRequestRegions(dev, 0x3F)
#define pci_release_regions(dev)            PciReleaseRegions(dev)

/* DMA 兼容封装 */
static inline void *dma_alloc_coherent(struct PciDevice *dev, size_t size,
    uintptr_t *dma_handle, uint32_t gfp)
{
    struct PciDmaAddr addr;
    (void)gfp;
    if (PciDmaAlloc(dev, size, &addr) != 0) return NULL;
    *dma_handle = addr.iova;
    return (void *)addr.va;
}

static inline void dma_free_coherent(struct PciDevice *dev, size_t size,
    void *cpu_addr, uintptr_t dma_handle)
{
    struct PciDmaAddr addr;
    addr.va = (uintptr_t)cpu_addr;
    addr.iova = dma_handle;
    addr.pa = 0;
    (void)size;
    PciDmaFree(dev, &addr);
}

#endif /* _PCIE_COMPAT_H_ */