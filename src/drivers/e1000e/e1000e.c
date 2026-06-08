/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: Intel 82574L 网卡驱动 - 硬件初始化、中断、链路管理
 *
 * 使用新 PCIe 驱动框架：
 *   PciRegisterDriver() -> probe() 自动回调
 *   PciAllocIrqVectors() 管理 MSI 中断
 *   PciDmaAlloc() 分配 DMA 缓冲区
 *
 * 低内存优化：
 *   - 仅 64 个 RX/TX 描述符（vs 256+ 在 Linux 驱动中）
 *   - 适配器结构体 < 256 字节
 *   - 描述符和缓冲区使用静态全局数组
 */

#include "e1000e.h"
#include "pcie/pcie.h"
#include "prt_mem.h"
#include <string.h>

/* ============ 静态描述符和缓冲区（避免动态分配） ============ */
static struct E1000eTxDesc g_tx_desc[E1000E_TX_DESC_COUNT]
    __attribute__((aligned(16)));
static struct E1000eRxDesc g_rx_desc[E1000E_RX_DESC_COUNT]
    __attribute__((aligned(16)));
static uint8_t g_rx_buf[E1000E_RX_DESC_COUNT][E1000E_RX_BUF_SIZE]
    __attribute__((aligned(32)));

/* 驱动实例 */
static struct E1000eAdapter g_adapter;
static int g_adapter_inited;

/* 同时支多个 82574L 设备时用此数组 */
static struct E1000eAdapter *g_adapter_ptr = &g_adapter;

/* ============ 寄存器读写 ============ */
static inline uint32_t e1k_reg_read(struct E1000eAdapter *adapter, uint16_t offset)
{
    return *(volatile uint32_t *)((uintptr_t)adapter->hw_addr + offset);
}

static inline void e1k_reg_write(struct E1000eAdapter *adapter,
    uint16_t offset, uint32_t val)
{
    *(volatile uint32_t *)((uintptr_t)adapter->hw_addr + offset) = val;
}

/* 带掩码的写操作：magic "keep" value = 0xffffffff */
static inline void e1k_reg_set(struct E1000eAdapter *adapter,
    uint16_t offset, uint32_t keep_mask, uint32_t set_bits)
{
    uint32_t val = e1k_reg_read(adapter, offset);
    if (keep_mask == 0xffffffff) {
        /* 简化：直接位操作 */
        val |= set_bits;
    } else {
        val = (val & keep_mask) | set_bits;
    }
    e1k_reg_write(adapter, offset, val);
}

/* ============ PHY 访问 (MDIO) ============ */
static uint16_t e1k_phy_read(struct E1000eAdapter *adapter, uint8_t phy_reg)
{
    uint32_t cmd;
    int i;

    cmd = ((uint32_t)E1000E_PHY_ADDR << E1000E_MDIC_PHY_SHIFT) |
          ((uint32_t)phy_reg << E1000E_MDIC_REG_SHIFT) |
          E1000E_MDIC_OP_READ;

    e1k_reg_write(adapter, E1000E_REG_MDIC, cmd);

    for (i = 0; i < 100; i++) {
        cmd = e1k_reg_read(adapter, E1000E_REG_MDIC);
        if (cmd & E1000E_MDIC_READY) break;
    }

    return (uint16_t)(cmd & E1000E_MDIC_DATA_MASK);
}

static void e1k_phy_write(struct E1000eAdapter *adapter, uint8_t phy_reg, uint16_t val)
{
    uint32_t cmd;
    int i;

    cmd = ((uint32_t)E1000E_PHY_ADDR << E1000E_MDIC_PHY_SHIFT) |
          ((uint32_t)phy_reg << E1000E_MDIC_REG_SHIFT) |
          E1000E_MDIC_OP_WRITE |
          ((uint32_t)val & E1000E_MDIC_DATA_MASK);

    e1k_reg_write(adapter, E1000E_REG_MDIC, cmd);

    for (i = 0; i < 100; i++) {
        if (e1k_reg_read(adapter, E1000E_REG_MDIC) & E1000E_MDIC_READY) break;
    }
}

/* ============ 链路检测 ============ */
static void e1k_check_link(struct E1000eAdapter *adapter)
{
    uint32_t status = e1k_reg_read(adapter, E1000E_REG_STATUS);
    uint16_t phy_stat;

    if (status & E1000E_STATUS_LU) {
        adapter->link_up = 1;
        /* 读取速度 */
        switch (status & E1000E_STATUS_SPEED_MASK) {
        case E1000E_STATUS_SPEED_10:
            adapter->speed = 10;
            break;
        case E1000E_STATUS_SPEED_100:
            adapter->speed = 100;
            break;
        case E1000E_STATUS_SPEED_1000:
            adapter->speed = 1000;
            break;
        default:
            adapter->speed = 1000;
            break;
        }
        adapter->duplex = (status & E1000E_STATUS_FD) ? 1 : 0;
    } else {
        adapter->link_up = 0;
    }

    /* PHY 侧验证 */
    phy_stat = e1k_phy_read(adapter, PHY_STATUS);
    if (!(phy_stat & PHY_LINK_STATUS)) {
        adapter->link_up = 0;
    }
}

/* ============ MAC 地址 ============ */
static void e1k_read_mac(struct E1000eAdapter *adapter)
{
    uint32_t ral, rah;
    ral = e1k_reg_read(adapter, E1000E_REG_RAL);
    rah = e1k_reg_read(adapter, E1000E_REG_RAH);

    adapter->mac_addr[0] = (uint8_t)(ral & 0xff);
    adapter->mac_addr[1] = (uint8_t)((ral >> 8) & 0xff);
    adapter->mac_addr[2] = (uint8_t)((ral >> 16) & 0xff);
    adapter->mac_addr[3] = (uint8_t)((ral >> 24) & 0xff);
    adapter->mac_addr[4] = (uint8_t)(rah & 0xff);
    adapter->mac_addr[5] = (uint8_t)((rah >> 8) & 0xff);
}

static void e1k_set_mac(struct E1000eAdapter *adapter, const uint8_t *mac)
{
    uint32_t ral;

    ral = (uint32_t)mac[0] | ((uint32_t)mac[1] << 8) |
          ((uint32_t)mac[2] << 16) | ((uint32_t)mac[3] << 24);
    e1k_reg_write(adapter, E1000E_REG_RAL, ral);

    e1k_reg_write(adapter, E1000E_REG_RAH,
        E1000E_RAH_AV | (uint32_t)mac[4] | ((uint32_t)mac[5] << 8));
}

/* ============ 硬件复位与初始化 ============ */
static int e1k_hw_reset(struct E1000eAdapter *adapter)
{
    uint32_t ctrl;
    int timeout;

    /* 软件复位 */
    ctrl = e1k_reg_read(adapter, E1000E_REG_CTRL);
    ctrl |= E1000E_CTRL_LRST;
    e1k_reg_write(adapter, E1000E_REG_CTRL, ctrl);

    /* 等待 DONE */
    for (timeout = 0; timeout < E1000E_PHY_RESET_TIMEOUT * 1000; timeout++) {
        if (!(e1k_reg_read(adapter, E1000E_REG_CTRL) & E1000E_CTRL_LRST)) {
            break;
        }
    }

    if (timeout >= E1000E_PHY_RESET_TIMEOUT * 1000) {
        printf("[E1000E] reset timeout\n");
        return -1;
    }

    return 0;
}

static int e1k_hw_init(struct E1000eAdapter *adapter)
{
    uint32_t ctrl;

    /* 1. 复位 */
    if (e1k_hw_reset(adapter) != 0) return -1;

    /* 2. 配置控制寄存器 */
    ctrl = e1k_reg_read(adapter, E1000E_REG_CTRL);
    ctrl |= E1000E_CTRL_ASDE;         /* 自动速度检测使能 */
    ctrl &= ~E1000E_CTRL_SLU;         /* 清除强制链路建立 */
    e1k_reg_write(adapter, E1000E_REG_CTRL, ctrl);

    /* 3. 使能链路建立 */
    ctrl = e1k_reg_read(adapter, E1000E_REG_CTRL);
    ctrl |= E1000E_CTRL_SLU;
    e1k_reg_write(adapter, E1000E_REG_CTRL, ctrl);

    /* 4. 等待链路建立 */
    {
        int timeout;
        for (timeout = 0; timeout < E1000E_LINK_TIMEOUT; timeout++) {
            e1k_check_link(adapter);
            if (adapter->link_up) {
                printf("[E1000E] link up: %d Mbps %s\n",
                    adapter->speed,
                    adapter->duplex ? "Full" : "Half");
                break;
            }
            /* 简单延时 1ms */
            {
                volatile int d;
                for (d = 0; d < 10000; d++) __asm__ volatile("" ::: "memory");
            }
        }
    }

    return 0;
}

/* ============ RX/TX 初始化（调用 e1000e_rxtx.c 中的函数） ============ */
extern int e1k_rxtx_init(struct E1000eAdapter *adapter,
    struct E1000eTxDesc *tx_desc, struct E1000eRxDesc *rx_desc,
    uint8_t (*rx_buf)[E1000E_RX_BUF_SIZE]);
extern void e1k_rxtx_enable(struct E1000eAdapter *adapter);

/* ============ 中断处理 ============ */
static void e1k_isr(uintptr_t dev_data)
{
    struct E1000eAdapter *adapter = (struct E1000eAdapter *)dev_data;
    uint32_t icr;

    if (adapter == NULL) return;

    icr = e1k_reg_read(adapter, E1000E_REG_ICR);

    if (icr == 0 || icr == 0xffffffff) return;

    /* 链路状态变化 */
    if (icr & E1000E_ICR_LSC) {
        e1k_check_link(adapter);
    }

    /* RX 中断 */
    if (icr & E1000E_ICR_RX_MASK) {
        adapter->rx_stat++;
    }

    /* TX 中断 */
    if (icr & E1000E_ICR_TX_MASK) {
        adapter->tx_stat++;
    }

    /* 错误统计 */
    if (icr & (E1000E_ICR_RXSEQ | E1000E_ICR_RXO)) {
        adapter->err_stat++;
    }
}

/* ============ PCIe 驱动: probe/remove ============ */
static int e1000e_probe(struct PciDevice *pci_dev, const struct PciDeviceId *id)
{
    struct E1000eAdapter *adapter;
    uintptr_t bar0_va;
    int ret;

    (void)id;

    if (g_adapter_inited) {
        printf("[E1000E] only one adapter supported in this build\n");
        return -1;
    }

    adapter = g_adapter_ptr;

    /* 1. 启用设备 */
    ret = PciEnableDevice(pci_dev);
    if (ret != 0) {
        printf("[E1000E] PciEnableDevice failed: %d\n", ret);
        return ret;
    }

    PciSetMaster(pci_dev);

    /* 2. 映射 BAR0 (MMIO 寄存器空间) */
    ret = PciBarMap(pci_dev, 0, &bar0_va);
    if (ret != 0) {
        printf("[E1000E] BAR0 map failed: %d\n", ret);
        return ret;
    }

    /* 3. 初始化适配器 */
    adapter->pci_dev = pci_dev;
    adapter->hw_addr = (volatile uint8_t *)bar0_va;
    adapter->link_up = 0;
    adapter->speed = 0;
    adapter->duplex = 0;

    /* 4. 读取 MAC 地址 */
    e1k_read_mac(adapter);

    /* 5. 硬件初始化 */
    ret = e1k_hw_init(adapter);
    if (ret != 0) {
        printf("[E1000E] HW init failed: %d\n", ret);
        return ret;
    }

    /* 6. 分配 MSI 中断 */
    ret = PciAllocIrqVectors(pci_dev, 1, 1, PCI_IRQ_MSI);
    if (ret < 0) {
        printf("[E1000E] MSI alloc failed, try legacy\n");
        /* 降级到 MSI: 部分旧版 82574L 可能需要 */
        ret = PciAllocIrqVectors(pci_dev, 1, 1, PCI_IRQ_MSI);
        if (ret < 0) {
            printf("[E1000E] IRQ alloc failed\n");
            return ret;
        }
    }
    adapter->irq_idx = 0;

    /* 7. 初始化收发队列 */
    ret = e1k_rxtx_init(adapter, g_tx_desc, g_rx_desc, g_rx_buf);
    if (ret != 0) {
        printf("[E1000E] RX/TX init failed: %d\n", ret);
        return ret;
    }

    /* 8. 注册中断 */
    ret = PciRequestIrq(pci_dev, adapter->irq_idx, e1k_isr,
        (uintptr_t)adapter, 0x20);
    if (ret != 0) {
        printf("[E1000E] IRQ request failed: %d\n", ret);
        return ret;
    }

    /* 9. 使能中断 */
    e1k_reg_write(adapter, E1000E_REG_IMS,
        E1000E_ICR_RX_MASK | E1000E_ICR_TX_MASK | E1000E_ICR_OTHER_MASK);

    /* 10. 使能收发 */
    e1k_rxtx_enable(adapter);

    g_adapter_inited = 1;

    printf("[E1000E] initialized: MAC=%02x:%02x:%02x:%02x:%02x:%02x\n",
        adapter->mac_addr[0], adapter->mac_addr[1],
        adapter->mac_addr[2], adapter->mac_addr[3],
        adapter->mac_addr[4], adapter->mac_addr[5]);

    return 0;
}

static void e1000e_remove(struct PciDevice *pci_dev)
{
    struct E1000eAdapter *adapter = g_adapter_ptr;

    if (adapter == NULL || adapter->pci_dev != pci_dev) return;

    /* 禁用中断 */
    e1k_reg_write(adapter, E1000E_REG_IMC, 0xffffffff);

    /* 禁用收发 */
    e1k_reg_write(adapter, E1000E_REG_RCTL, 0);
    e1k_reg_write(adapter, E1000E_REG_TCTL, 0);

    /* 释放中断 */
    PciFreeIrq(pci_dev, 0);
    PciFreeIrqVectors(pci_dev);

    /* 释放 BAR */
    PciBarUnmap(pci_dev, 0);

    PciDisableDevice(pci_dev);
    g_adapter_inited = 0;
}

/* ============ PCIe 设备 ID 表 ============ */
static const struct PciDeviceId e1000e_id_table[] = {
    { 0x8086, 0x10D3, PCI_ANY_ID, PCI_ANY_ID, 0, 0, 0 }, /* 82574L */
    { 0x8086, 0x10F6, PCI_ANY_ID, PCI_ANY_ID, 0, 0, 0 }, /* 82574L (alt) */
    { 0x8086, 0x10D6, PCI_ANY_ID, PCI_ANY_ID, 0, 0, 0 }, /* 82571EB */
    { 0x8086, 0x1502, PCI_ANY_ID, PCI_ANY_ID, 0, 0, 0 }, /* 82579LM */
    PCI_DEVICE_ID_TABLE_END,
};

/* ============ PCIe 驱动结构体 ============ */
static struct PciDriver g_e1000e_driver = {
    .name     = "e1000e",
    .id_table = e1000e_id_table,
    .probe    = e1000e_probe,
    .remove   = e1000e_remove,
};

/* ============ 公共 API ============ */
int E1000eInit(void)
{
    return PciRegisterDriver(&g_e1000e_driver);
}

int E1000eSend(struct E1000eAdapter *adapter, const uint8_t *data, uint16_t len)
{
    extern int e1k_tx_send(struct E1000eAdapter *adapter,
        struct E1000eTxDesc *tx_desc, const uint8_t *data, uint16_t len);
    if (adapter == NULL || data == NULL || len == 0) return -1;
    if (!adapter->link_up) return -1;
    return e1k_tx_send(adapter, g_tx_desc, data, len);
}

int E1000eRecv(struct E1000eAdapter *adapter, uint8_t *buf, uint16_t buf_len,
    uint16_t *recv_len)
{
    extern int e1k_rx_recv(struct E1000eAdapter *adapter,
        struct E1000eRxDesc *rx_desc, uint8_t (*rx_buf)[E1000E_RX_BUF_SIZE],
        uint8_t *buf, uint16_t buf_len, uint16_t *recv_len);
    if (adapter == NULL || buf == NULL) return -1;
    return e1k_rx_recv(adapter, g_rx_desc, g_rx_buf, buf, buf_len, recv_len);
}

void E1000eGetMac(struct E1000eAdapter *adapter, uint8_t *mac)
{
    if (adapter && mac) {
        memcpy(mac, adapter->mac_addr, E1000E_MAC_ADDR_LEN);
    }
}

int E1000eIsLinkUp(struct E1000eAdapter *adapter)
{
    if (adapter == NULL) return 0;
    /* 读取最新状态 */
    uint32_t status = e1k_reg_read(adapter, E1000E_REG_STATUS);
    adapter->link_up = (status & E1000E_STATUS_LU) ? 1 : 0;
    return adapter->link_up;
}

void E1000eGetPciDevice(struct E1000eAdapter *adapter, struct PciDevice **dev)
{
    if (adapter && dev) {
        *dev = adapter->pci_dev;
    }
}