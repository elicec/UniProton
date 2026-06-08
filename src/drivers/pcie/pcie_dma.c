/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: PCIe DMA 池化分配器实现
 *
 * 低内存优化：
 *   - 固定块池分配，零碎片
 *   - 位图管理，O(1) 分配/释放
 *   - C6678 平台：DMA 缓冲区使用预留物理内存
 */

#include "pcie.h"
#include "pcie_core.h"
#include "pcie_dma.h"
#include "pcie_plat.h"

/* DMA 块描述符 */
struct PciDmaBlock {
    uint32_t size;
    uint8_t  in_use;
    uint8_t  owner_dev;
    uint16_t reserved;
    uint32_t pad;
};

/* DMA 池 */
static struct {
    uintptr_t   base_pa;
    uintptr_t   base_va;
    uintptr_t   base_iova;
    size_t      total_size;
    size_t      block_size;
    uint32_t    alloc_bitmap;
    struct PciDmaBlock blocks[CONFIG_PCIE_DMA_POOL_COUNT];
    int         pool_count;
    int         initialized;
} g_dma_pool;

/* ============ 池初始化 ============ */
int PciDmaPoolInit(uintptr_t base_pa, size_t size, size_t block_sz)
{
    const struct PciPlatOps *plat = NULL;
    extern const struct PciPlatOps *g_pcie_plat_ops(void);
    plat = g_pcie_plat_ops();

    if (g_dma_pool.initialized) {
        PCIE_ERR("DMA pool already initialized");
        return -1;
    }

    if (size == 0 || CONFIG_PCIE_DMA_POOL_COUNT == 0) {
        PCIE_ERR("invalid DMA pool config");
        return -1;
    }

    if (block_sz == 0) {
        block_sz = size / CONFIG_PCIE_DMA_POOL_COUNT;
    }

    g_dma_pool.base_pa = base_pa;
    g_dma_pool.total_size = size;
    g_dma_pool.block_size = block_sz;
    g_dma_pool.pool_count = (int)(size / block_sz);
    g_dma_pool.alloc_bitmap = 0;

    if (g_dma_pool.pool_count > CONFIG_PCIE_DMA_POOL_COUNT) {
        g_dma_pool.pool_count = CONFIG_PCIE_DMA_POOL_COUNT;
    }

    /* MMU 映射：物理地址 -> 虚拟地址 */
    if (plat && plat->mmu_map) {
        plat->mmu_map(base_pa, size, &g_dma_pool.base_va);
    } else {
        /* 无 MMU：物理地址直接作为虚拟地址 */
        g_dma_pool.base_va = base_pa;
    }

    /* IOVA：默认与物理地址相同（无 IOMMU 直通模式） */
    g_dma_pool.base_iova = base_pa;

    /* 初始化块描述符 */
    {
        int i;
        for (i = 0; i < g_dma_pool.pool_count; i++) {
            g_dma_pool.blocks[i].size = (uint32_t)block_sz;
            g_dma_pool.blocks[i].in_use = 0;
            g_dma_pool.blocks[i].owner_dev = 0;
        }
    }

    g_dma_pool.initialized = 1;
    PCIE_INFO("DMA pool: base=0x%lx size=%lu block=%lu count=%d",
        base_pa, size, block_sz, g_dma_pool.pool_count);
    return 0;
}

/* ============ 一致性 DMA 分配 ============ */
int PciDmaAlloc(struct PciDevice *dev, size_t size, struct PciDmaAddr *addr)
{
    int i;

    if (!g_dma_pool.initialized || addr == NULL) {
        return -1;
    }

    if (size > g_dma_pool.block_size) {
        PCIE_ERR("request size %lu exceeds block size %lu",
            size, g_dma_pool.block_size);
        return -1;
    }

    /* 位图查找空闲块 */
    for (i = 0; i < g_dma_pool.pool_count; i++) {
        if (!(g_dma_pool.alloc_bitmap & (1U << i))) {
            g_dma_pool.alloc_bitmap |= (1U << i);
            g_dma_pool.blocks[i].in_use = 1;
            g_dma_pool.blocks[i].owner_dev = (dev != NULL) ? (uint8_t)dev->pool_idx : 0;

            addr->pa   = g_dma_pool.base_pa + i * g_dma_pool.block_size;
            addr->va   = g_dma_pool.base_va + i * g_dma_pool.block_size;
            addr->iova = g_dma_pool.base_iova + i * g_dma_pool.block_size;

            PCIE_DBG("DMA alloc: pa=0x%lx va=0x%lx iova=0x%lx size=%lu",
                addr->pa, addr->va, addr->iova, size);
            return 0;
        }
    }

    PCIE_ERR("DMA pool exhausted (%d blocks)", g_dma_pool.pool_count);
    return -1;
}

void PciDmaFree(struct PciDevice *dev, struct PciDmaAddr *addr)
{
    int i;
    (void)dev;

    if (!g_dma_pool.initialized || addr == NULL) return;

    /* 根据地址查找块索引 */
    if (addr->pa >= g_dma_pool.base_pa &&
        addr->pa < g_dma_pool.base_pa + g_dma_pool.total_size) {
        i = (int)((addr->pa - g_dma_pool.base_pa) / g_dma_pool.block_size);
        if (i < g_dma_pool.pool_count) {
            g_dma_pool.alloc_bitmap &= ~(1U << i);
            g_dma_pool.blocks[i].in_use = 0;
            g_dma_pool.blocks[i].owner_dev = 0;
            PCIE_DBG("DMA free: block %d", i);
        }
    }
}

/* ============ 流式 DMA 映射 ============ */
int PciDmaMapSingle(struct PciDevice *dev, void *cpu_addr, size_t size,
    int dir, uintptr_t *dma_addr)
{
    (void)dev;
    (void)dir;

    if (cpu_addr == NULL || dma_addr == NULL) return -1;

    /* 无 IOMMU：物理地址 = 虚拟地址 */
    *dma_addr = (uintptr_t)cpu_addr;

    /* C6678: 需要 Cache 同步操作（写回/无效化） */
    /* 简化实现：假设平台已配置为 Non-Cacheable */

    return 0;
}

void PciDmaUnmapSingle(struct PciDevice *dev, uintptr_t dma_addr,
    size_t size, int dir)
{
    (void)dev;
    (void)dma_addr;
    (void)size;
    (void)dir;
    /* 无 IOMMU：无需操作 */
}

/* ============ 统计 ============ */
void PciDmaPoolStat(size_t *total, size_t *used, size_t *max_block)
{
    if (!g_dma_pool.initialized) {
        if (total) *total = 0;
        if (used) *used = 0;
        if (max_block) *max_block = 0;
        return;
    }

    if (total) *total = g_dma_pool.total_size;
    if (used) {
        int i;
        size_t u = 0;
        for (i = 0; i < g_dma_pool.pool_count; i++) {
            if (g_dma_pool.blocks[i].in_use) {
                u += g_dma_pool.blocks[i].size;
            }
        }
        *used = u;
    }
    if (max_block) *max_block = g_dma_pool.block_size;
}