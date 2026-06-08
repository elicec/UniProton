/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: Intel 82574L 网卡驱动 - RX/TX 队列管理
 *
 * 低内存优化：
 *   - 环形队列使用固定数组，无动态分配
 *   - 描述符仅 64 对（vs Linux 256+）
 *   - 单队列模型，简化逻辑
 */

#include "e1000e.h"
#include <string.h>

/* 外部寄存器读写函数 */
extern uint32_t e1k_reg_read(struct E1000eAdapter *adapter, uint16_t offset);
extern void e1k_reg_write(struct E1000eAdapter *adapter,
    uint16_t offset, uint32_t val);

/* TX 队列空余位置 */
static inline int e1k_tx_avail(struct E1000eAdapter *adapter)
{
    if (adapter->tx_tail >= adapter->tx_head) {
        return E1000E_TX_DESC_COUNT - (adapter->tx_tail - adapter->tx_head) - 1;
    }
    return adapter->tx_head - adapter->tx_tail - 1;
}

/* ============ RX/TX 硬件初始化 ============ */
int e1k_rxtx_init(struct E1000eAdapter *adapter,
    struct E1000eTxDesc *tx_desc, struct E1000eRxDesc *rx_desc,
    uint8_t (*rx_buf)[E1000E_RX_BUF_SIZE])
{
    uint64_t tx_desc_pa, rx_desc_pa;
    int i;

    if (adapter == NULL) return -1;

    /* 描述符物理地址：C6678 无 MMU，VA=PA */
    tx_desc_pa = (uint64_t)(uintptr_t)tx_desc;
    rx_desc_pa = (uint64_t)(uintptr_t)rx_desc;

    /* ===== TX 初始化 ===== */
    /* 清零 TX 描述符 */
    memset(tx_desc, 0, sizeof(struct E1000eTxDesc) * E1000E_TX_DESC_COUNT);

    /* 设置 TX 描述符环形队列 */
    e1k_reg_write(adapter, E1000E_REG_TDBAL, (uint32_t)(tx_desc_pa & 0xffffffff));
    e1k_reg_write(adapter, E1000E_REG_TDBAH, (uint32_t)(tx_desc_pa >> 32));
    e1k_reg_write(adapter, E1000E_REG_TDLEN,
        E1000E_TX_DESC_COUNT * sizeof(struct E1000eTxDesc));
    e1k_reg_write(adapter, E1000E_REG_TDH, 0);
    e1k_reg_write(adapter, E1000E_REG_TDT, 0);

    /* TX 控制：使能 + 填充 */
    e1k_reg_write(adapter, E1000E_REG_TCTL,
        E1000E_TCTL_EN | E1000E_TCTL_PSP |
        (0x0F << E1000E_TCTL_CT_SHIFT) |
        (0x40 << E1000E_TCTL_COLD_SHIFT));

    /* TX IPG = 常规以太网帧间隔 */
    e1k_reg_write(adapter, E1000E_REG_TIPG, 0x00600806);

    adapter->tx_head = 0;
    adapter->tx_tail = 0;

    /* ===== RX 初始化 ===== */
    memset(rx_desc, 0, sizeof(struct E1000eRxDesc) * E1000E_RX_DESC_COUNT);

    /* 预分配 RX 缓冲区 */
    for (i = 0; i < E1000E_RX_DESC_COUNT; i++) {
        rx_desc[i].buffer_addr = (uint64_t)(uintptr_t)rx_buf[i];
        rx_desc[i].length = 0;
        rx_desc[i].status = 0;
    }

    /* 设置 RX 描述符环形队列 */
    e1k_reg_write(adapter, E1000E_REG_RDBAL, (uint32_t)(rx_desc_pa & 0xffffffff));
    e1k_reg_write(adapter, E1000E_REG_RDBAH, (uint32_t)(rx_desc_pa >> 32));
    e1k_reg_write(adapter, E1000E_REG_RDLEN,
        E1000E_RX_DESC_COUNT * sizeof(struct E1000eRxDesc));
    e1k_reg_write(adapter, E1000E_REG_RDH, 0);
    e1k_reg_write(adapter, E1000E_REG_RDT, E1000E_RX_DESC_COUNT - 1);

    /* RX 控制：使能 + 广播 + 混杂单播 + 2KB 缓冲区 */
    {
        uint32_t rctl = E1000E_RCTL_EN | E1000E_RCTL_BAM | E1000E_RCTL_UPE |
                        E1000E_RCTL_MPE;
        rctl |= E1000E_RCTL_BSIZE_2048;  /* 2KB */
        rctl |= E1000E_RCTL_SECRC;       /* 剥离 CRC */
        e1k_reg_write(adapter, E1000E_REG_RCTL, rctl);
    }

    adapter->rx_head = 0;
    adapter->rx_tail = 0;

    return 0;
}

/* ============ 收发使能 ============ */
void e1k_rxtx_enable(struct E1000eAdapter *adapter)
{
    uint32_t rctl, tctl;

    rctl = e1k_reg_read(adapter, E1000E_REG_RCTL);
    rctl |= E1000E_RCTL_EN;
    e1k_reg_write(adapter, E1000E_REG_RCTL, rctl);

    tctl = e1k_reg_read(adapter, E1000E_REG_TCTL);
    tctl |= E1000E_TCTL_EN;
    e1k_reg_write(adapter, E1000E_REG_TCTL, tctl);
}

/* ============ 发送数据包 ============ */
int e1k_tx_send(struct E1000eAdapter *adapter,
    struct E1000eTxDesc *tx_desc, const uint8_t *data, uint16_t len)
{
    uint16_t tail;
    uint16_t desc_addr;

    if (adapter == NULL || tx_desc == NULL || data == NULL) return -1;
    if (len > E1000E_RX_BUF_SIZE) return -1;
    if (e1k_tx_avail(adapter) < 1) return -1;

    tail = adapter->tx_tail;

    /* 填充下一个 TX 描述符 */
    tx_desc[tail].buffer_addr = (uint64_t)(uintptr_t)data;
    tx_desc[tail].length = len;
    tx_desc[tail].cso = 0;
    tx_desc[tail].cmd = E1000E_TX_CMD_EOP | E1000E_TX_CMD_IFCS | E1000E_TX_CMD_RS;
    tx_desc[tail].status = 0;
    tx_desc[tail].css = 0;
    tx_desc[tail].special = 0;

    /* 更新 tail 指针 */
    tail = (tail + 1) % E1000E_TX_DESC_COUNT;
    adapter->tx_tail = tail;

    /* 内存屏障：C6678 强排序 */
    __asm__ volatile("" ::: "memory");

    /* 通知硬件 TDT 更新 */
    e1k_reg_write(adapter, E1000E_REG_TDT, tail);

    /* 清理已完成的 TX 描述符 */
    while (adapter->tx_head != adapter->tx_tail) {
        if (!(tx_desc[adapter->tx_head].status & E1000E_TX_STAT_DD)) {
            break; /* 仍有未完成的 */
        }
        tx_desc[adapter->tx_head].status = 0;
        adapter->tx_head = (adapter->tx_head + 1) % E1000E_TX_DESC_COUNT;
    }

    return len;
}

/* ============ 接收数据包 ============ */
int e1k_rx_recv(struct E1000eAdapter *adapter,
    struct E1000eRxDesc *rx_desc,
    uint8_t (*rx_buf)[E1000E_RX_BUF_SIZE],
    uint8_t *buf, uint16_t buf_len, uint16_t *recv_len)
{
    uint16_t head;
    struct E1000eRxDesc *desc;

    if (adapter == NULL || rx_desc == NULL || buf == NULL) return -1;

    head = adapter->rx_head;

    /* 检查下一个 RX 描述符是否就绪 */
    desc = &rx_desc[head];
    if (!(desc->status & E1000E_RX_STAT_DD)) {
        if (recv_len) *recv_len = 0;
        return 0; /* 无数据 */
    }

    /* 数据长度 */
    uint16_t pkt_len = desc->length;

    if (pkt_len > 0 && pkt_len <= buf_len) {
        /* 复制到用户缓冲区 */
        memcpy(buf, rx_buf[head], pkt_len);
        if (recv_len) *recv_len = pkt_len;
    } else if (pkt_len > buf_len) {
        /* 缓冲区不够，仅截断 */
        memcpy(buf, rx_buf[head], buf_len);
        if (recv_len) *recv_len = buf_len;
    } else {
        if (recv_len) *recv_len = 0;
    }

    /* 清理描述符，还给硬件 */
    desc->status = 0;
    desc->length = 0;

    /* 更新 head */
    adapter->rx_head = (head + 1) % E1000E_RX_DESC_COUNT;

    /* 更新 RDT，通知硬件可继续使用 */
    e1k_reg_write(adapter, E1000E_REG_RDT, head);

    return (int)pkt_len;
}