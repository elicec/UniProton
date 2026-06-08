/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: TMS320C6678 PCIe 平台适配层
 *
 * C6678 PCIe 控制器特性：
 *   - PCIe Gen2 x1/x2
 *   - RC 模式：通过 OB (Outbound) 区域访问远端配置空间
 *   - 配置空间通过 OB 窗口映射访问
 *   - 中断通过 CIC (Chip Interrupt Controller) 路由
 *   - 无 MMU，物理地址直接访问
 *   - 无 IOMMU，DMA 地址 = 物理地址
 *
 * C6678 PCIe 寄存器基地址（典型值，需根据实际硬件配置调整）：
 *   - PCIE_CFG_BASE: 0x21800000 (本地配置空间)
 *   - PCIE_APP_BASE: 0x21800000 (应用寄存器)
 */

#include "pcie.h"
#include "pcie_plat.h"
#include "pcie_config.h"

/* ============ C6678 PCIe 控制器寄存器定义 ============ */

/* PCIe 配置空间基地址（RC 本地配置空间） */
#define C6678_PCIE_CFG_BASE         0x21800000ULL

/* 远端配置空间访问窗口（用于访问 EP 的配置空间） */
#define C6678_PCIE_REMOTE_CFG_BASE  0x21801000ULL

/* 应用寄存器偏移 */
#define C6678_PCIE_CMD_STATUS       0x004
#define C6678_PCIE_CFG_SETUP        0x008
#define C6678_PCIE_OB_SIZE          0x030

/* CMD_STATUS 寄存器位 */
#define C6678_PCIE_LTSSM_EN         0x00000001
#define C6678_PCIE_DBI_CS2          0x00000002
#define C6678_PCIE_XMLH_LINK_UP     0x00000010

/* ============ C6678 配置空间访问实现 ============ */

/*
 * C6678 RC 模式下访问远端设备配置空间
 *
 * 原理：C6678 PCIe 控制器在 RC 模式下，通过设置 OB 区域
 * 将本地地址窗口映射到远端 PCIe 配置空间。
 * 简化实现：直接通过远端配置空间访问窗口读写。
 *
 * 远端配置空间地址计算：
 *   addr = remote_cfg_base + (bdf << 12) + offset
 */
static uintptr_t g_remote_cfg_base = C6678_PCIE_REMOTE_CFG_BASE;

static uint32_t c6678_cfg_read(uint16_t bdf, uint8_t offset, uint8_t width)
{
    uintptr_t addr = g_remote_cfg_base + (((uintptr_t)bdf) << 12) + offset;

    switch (width) {
    case PCI_CFG_WIDTH_BYTE:
        return *(volatile uint8_t *)addr;
    case PCI_CFG_WIDTH_HALFWORD:
        return *(volatile uint16_t *)addr;
    case PCI_CFG_WIDTH_WORD:
        return *(volatile uint32_t *)addr;
    default:
        return 0xffffffff;
    }
}

static void c6678_cfg_write(uint16_t bdf, uint8_t offset, uint8_t width, uint32_t val)
{
    uintptr_t addr = g_remote_cfg_base + (((uintptr_t)bdf) << 12) + offset;

    switch (width) {
    case PCI_CFG_WIDTH_BYTE:
        *(volatile uint8_t *)addr = (uint8_t)val;
        break;
    case PCI_CFG_WIDTH_HALFWORD:
        *(volatile uint16_t *)addr = (uint16_t)val;
        break;
    case PCI_CFG_WIDTH_WORD:
        *(volatile uint32_t *)addr = val;
        break;
    default:
        break;
    }
}

static const struct PciConfigOps g_c6678_cfg_ops = {
    .read  = c6678_cfg_read,
    .write = c6678_cfg_write,
};

/* ============ C6678 平台操作集实现 ============ */

/* C6678 通常只有一个 Bus 范围（Bus 0） */
static const struct PciBusRange g_c6678_bus_ranges[] = {
    { 0x00, 0x00 },
};

static int c6678_early_init(void)
{
    volatile uint32_t *cmd_status;
    uint32_t val;
    int timeout;

    /* 使能 PCIe LTSSM */
    cmd_status = (volatile uint32_t *)(C6678_PCIE_CFG_BASE + C6678_PCIE_CMD_STATUS);
    val = *cmd_status;
    val |= C6678_PCIE_LTSSM_EN;
    *cmd_status = val;

    /* 等待链路建立 */
    PCIE_INFO("waiting for PCIe link up...");
    for (timeout = 0; timeout < 1000000; timeout++) {
        if (*cmd_status & C6678_PCIE_XMLH_LINK_UP) {
            PCIE_INFO("PCIe link up!");
            return 0;
        }
    }

    PCIE_ERR("PCIe link training timeout");
    return -1;
}

static const struct PciBusRange *c6678_get_bus_ranges(int *count)
{
    *count = sizeof(g_c6678_bus_ranges) / sizeof(g_c6678_bus_ranges[0]);
    return g_c6678_bus_ranges;
}

static int c6678_mmu_map(uintptr_t pa, size_t size, uintptr_t *va)
{
    /* C6678 无 MMU，物理地址作为虚拟地址使用 */
    *va = pa;
    (void)size;
    return 0;
}

static void c6678_mmu_unmap(uintptr_t va, size_t size)
{
    (void)va;
    (void)size;
    /* C6678 无 MMU，无需操作 */
}

/* C6678 中断号分配（简化：使用固定中断号池） */
static uint32_t g_c6678_next_irq = 32;  /* 从 32 开始分配（避开系统中断） */
#define C6678_MAX_IRQ  127

static int c6678_irq_alloc(int count, uint32_t *hw_irqs)
{
    int i;

    if (g_c6678_next_irq + count > C6678_MAX_IRQ) {
        PCIE_ERR("C6678 IRQ exhausted");
        return -1;
    }

    for (i = 0; i < count; i++) {
        hw_irqs[i] = g_c6678_next_irq++;
    }
    return count;
}

static void c6678_irq_free(const uint32_t *hw_irqs, int count)
{
    /* C6678: 中断号回收到池中 */
    /* 简化实现：不回收到特定位置，由调用方管理 */
    (void)hw_irqs;
    (void)count;
}

static uintptr_t c6678_msi_get_addr(void)
{
    /*
     * C6678 MSI 地址：
     * 在 RC 模式下，MSI 消息地址指向 C6678 自身的 PCIe 应用寄存器空间
     * 用于接收来自 EP 的 MSI 中断
     */
    return C6678_PCIE_CFG_BASE + 0x054;  /* MSI IRQ 寄存器 */
}

static int c6678_dma_mem_info(uintptr_t *pa, size_t *size)
{
    /*
     * C6678 DMA 缓冲区信息
     * 使用预留的连续物理内存区域
     * 典型值：DDR3 地址空间的预留区域
     */
    *pa = 0x80000000;   /* 示例：DDR3 起始地址 */
    *size = 0x20000;    /* 128KB DMA 池 */
    return 0;
}

/* ============ 平台操作集 ============ */
const struct PciPlatOps g_c6678_pcie_ops = {
    .early_init     = c6678_early_init,
    .get_bus_ranges = c6678_get_bus_ranges,
    .mmu_map        = c6678_mmu_map,
    .mmu_unmap      = c6678_mmu_unmap,
    .irq_alloc      = c6678_irq_alloc,
    .irq_free       = c6678_irq_free,
    .msi_get_addr   = c6678_msi_get_addr,
    .dma_mem_info   = c6678_dma_mem_info,
};

/* ============ 用于 pcie_irq.c 的全局引用 ============ */
const struct PciPlatOps *g_pcie_plat_ops(void)
{
    return &g_c6678_pcie_ops;
}

/* ============ 平台初始化入口 ============ */
void C6678PcieInit(void)
{
    uintptr_t dma_pa;
    size_t dma_size;

    PCIE_INFO("TMS320C6678 PCIe initialization start");

    /* 1. 注册平台操作集 */
    PciPlatRegister(&g_c6678_pcie_ops);

    /* 2. 初始化 DMA 池 */
    if (c6678_dma_mem_info(&dma_pa, &dma_size) == 0) {
        PciDmaPoolInit(dma_pa, dma_size, 0);
    }

    /* 3. 初始化 PCIe 子系统 */
    PciSubsystemInit(&g_c6678_cfg_ops);

    PCIE_INFO("TMS320C6678 PCIe initialization complete");
}