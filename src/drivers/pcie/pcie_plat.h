/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: PCIe 平台适配层接口
 */

#ifndef _PCIE_PLAT_H_
#define _PCIE_PLAT_H_

#include "prt_typedef.h"

/* Bus 范围 */
struct PciBusRange {
    uint8_t bus_start;
    uint8_t bus_end;
};

/* 平台操作集 */
struct PciPlatOps {
    /* 早期初始化（时钟、电源、PCIe 控制器配置空间映射） */
    int (*early_init)(void);

    /* 获取有效 Bus 范围 */
    const struct PciBusRange *(*get_bus_ranges)(int *count);

    /* MMU 地址映射：物理地址 -> 虚拟地址 */
    int (*mmu_map)(uintptr_t pa, size_t size, uintptr_t *va);

    /* MMU 地址解映射 */
    void (*mmu_unmap)(uintptr_t va, size_t size);

    /* 硬件中断分配（从平台中断控制器获取中断号） */
    int (*irq_alloc)(int count, uint32_t *hw_irqs);

    /* 硬件中断释放 */
    void (*irq_free)(const uint32_t *hw_irqs, int count);

    /* 获取 MSI 目标地址 */
    uintptr_t (*msi_get_addr)(void);

    /* DMA 缓冲区物理内存信息 */
    int (*dma_mem_info)(uintptr_t *pa, size_t *size);
};

/* 注册平台操作集 */
int PciPlatRegister(const struct PciPlatOps *ops);

#endif /* _PCIE_PLAT_H_ */