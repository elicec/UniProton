/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: PCIe DMA 管理接口
 */

#ifndef _PCIE_DMA_H_
#define _PCIE_DMA_H_

#include "prt_typedef.h"
#include "pcie_core.h"

/* DMA 地址三元组 */
struct PciDmaAddr {
    uintptr_t pa;     /* 物理地址 */
    uintptr_t va;     /* 虚拟地址（MMU 映射后） */
    uintptr_t iova;   /* IOVA 地址（设备 DMA 访问） */
};

/* DMA 方向 */
#define PCI_DMA_TO_DEVICE   0
#define PCI_DMA_FROM_DEVICE 1
#define PCI_DMA_BIDIR       2

/* DMA 池初始化 */
int  PciDmaPoolInit(uintptr_t base_pa, size_t size, size_t block_sz);

/* 一致性 DMA 分配/释放 */
int  PciDmaAlloc(struct PciDevice *dev, size_t size, struct PciDmaAddr *addr);
void PciDmaFree(struct PciDevice *dev, struct PciDmaAddr *addr);

/* 流式 DMA 映射/解映射 */
int  PciDmaMapSingle(struct PciDevice *dev, void *cpu_addr, size_t size,
    int dir, uintptr_t *dma_addr);
void PciDmaUnmapSingle(struct PciDevice *dev, uintptr_t dma_addr,
    size_t size, int dir);

/* DMA 池统计 */
void PciDmaPoolStat(size_t *total, size_t *used, size_t *max_block);

#endif /* _PCIE_DMA_H_ */