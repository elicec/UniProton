/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: Intel 82574L (e1000e) PCIe 千兆网卡驱动
 *
 * 参考：Intel 82574 GbE Controller Datasheet (Rev 3.4+)
 *
 * 特性：
 *   - PCIe Gen1 x1
 *   - 单队列 TX/RX
 *   - MSI 中断 + 链路状态检测
 *   - 使用新 PCIe 驱动框架 (PciDevice / PciRegisterDriver)
 *
 * 硬件 ID：
 *   - Vendor: 0x8086 (Intel)
 *   - Device: 0x10D3 (82574L Gigabit Network Connection)
 *   - Subsystem: 任意
 */

#ifndef _E1000E_H_
#define _E1000E_H_

#include "prt_typedef.h"
#include "pcie/pcie.h"

/* ============ 编译参数 ============ */
#define E1000E_RX_DESC_COUNT       64   /* 接收描述符数量 */
#define E1000E_TX_DESC_COUNT       64   /* 发送描述符数量 */
#define E1000E_RX_BUF_SIZE         2048 /* 接收缓冲区大小 */
#define E1000E_MTU                 1500 /* 默认 MTU */
#define E1000E_PHY_RESET_TIMEOUT   50   /* PHY 复位超时 (ms) */
#define E1000E_LINK_TIMEOUT        500  /* 链路建立超时 (ms) */
#define E1000E_MAC_ADDR_LEN        6

/* ============ 设备控制/状态寄存器 ============ */
#define E1000E_REG_CTRL        0x0000  /* Device Control */
#define E1000E_REG_STATUS      0x0008  /* Device Status */
#define E1000E_REG_EEC         0x0010  /* EEPROM Control */
#define E1000E_REG_MDIC        0x0020  /* MDI Control (PHY 访问) */
#define E1000E_REG_CTRL_EXT    0x0018  /* Extended Control */

#define E1000E_CTRL_ASDE       0x00000020
#define E1000E_CTRL_LRST       0x00000008
#define E1000E_CTRL_SLU        0x00000040
#define E1000E_CTRL_FRCSPD     0x00000800
#define E1000E_CTRL_FRCDPX     0x00001000
#define E1000E_CTRL_SPEED_MASK 0x00000300
#define E1000E_CTRL_SPEED_10   0x00000000
#define E1000E_CTRL_SPEED_100  0x00000100
#define E1000E_CTRL_SPEED_1000 0x00000200

#define E1000E_STATUS_FD       0x00000001
#define E1000E_STATUS_LU       0x00000002
#define E1000E_STATUS_SPEED_MASK 0x000000C0
#define E1000E_STATUS_SPEED_10   0x00000000
#define E1000E_STATUS_SPEED_100  0x00000040
#define E1000E_STATUS_SPEED_1000 0x00000080
#define E1000E_STATUS_IOEN     0x00000010
#define E1000E_STATUS_PCIE_MASK  0x00000F00
#define E1000E_STATUS_TXOFF    0x00000010
#define E1000E_STATUS_FUNC_ID  0x00000080

/* ============ 中断寄存器 ============ */
#define E1000E_REG_ICR         0x00C0  /* Interrupt Cause Read */
#define E1000E_REG_ICS         0x00C8  /* Interrupt Cause Set */
#define E1000E_REG_IMS         0x00D0  /* Interrupt Mask Set/Read */
#define E1000E_REG_IMC         0x00D8  /* Interrupt Mask Clear */
#define E1000E_REG_IAM         0x00E0  /* Interrupt Ack Auto Mask */

#define E1000E_ICR_TXDW        0x00000001 /* TX Descriptor Written Back */
#define E1000E_ICR_TXQE        0x00000002 /* TX Queue Empty */
#define E1000E_ICR_LSC         0x00000004 /* Link Status Change */
#define E1000E_ICR_RXSEQ       0x00000008 /* RX Sequence Error */
#define E1000E_ICR_RXDMT0      0x00000010 /* RX Descriptor Minimum Threshold */
#define E1000E_ICR_RXO         0x00000040 /* RX Overrun */
#define E1000E_ICR_RXT0        0x00000080 /* RX Timer Interrupt */
#define E1000E_ICR_MDAC        0x00000200 /* MDIO Access Complete */
#define E1000E_ICR_SRPD        0x00010000 /* Small Rx Packet Detect */
#define E1000E_ICR_ACK         0x00020000 /* Receive ACK frame */
#define E1000E_ICR_RX_MASK     (E1000E_ICR_RXT0 | E1000E_ICR_RXO | E1000E_ICR_RXDMT0 | E1000E_ICR_SRPD)
#define E1000E_ICR_TX_MASK     (E1000E_ICR_TXDW | E1000E_ICR_TXQE)
#define E1000E_ICR_OTHER_MASK  (E1000E_ICR_LSC)

/* ============ 收发寄存器 ============ */
#define E1000E_REG_RDBAL       0x2800  /* RX Descriptor Base Low */
#define E1000E_REG_RDBAH       0x2804  /* RX Descriptor Base High */
#define E1000E_REG_RDLEN       0x2808  /* RX Descriptor Length */
#define E1000E_REG_RDH         0x2810  /* RX Descriptor Head */
#define E1000E_REG_RDT         0x2818  /* RX Descriptor Tail */
#define E1000E_REG_RDTR        0x2820  /* RX Delay Timer */

#define E1000E_REG_TDBAL       0x3800  /* TX Descriptor Base Low */
#define E1000E_REG_TDBAH       0x3804  /* TX Descriptor Base High */
#define E1000E_REG_TDLEN       0x3808  /* TX Descriptor Length */
#define E1000E_REG_TDH         0x3810  /* TX Descriptor Head */
#define E1000E_REG_TDT         0x3818  /* TX Descriptor Tail */

#define E1000E_REG_TCTL        0x0400  /* Transmit Control */
#define E1000E_REG_TIPG        0x0410  /* Transmit IPG */
#define E1000E_REG_RCTL        0x0100  /* Receive Control */

#define E1000E_TCTL_EN         0x00000002
#define E1000E_TCTL_PSP        0x00000008
#define E1000E_TCTL_CT_MASK    0x00000FF0
#define E1000E_TCTL_CT_SHIFT   4
#define E1000E_TCTL_COLD_MASK  0x003FF000
#define E1000E_TCTL_COLD_SHIFT 12

#define E1000E_RCTL_EN         0x00000002
#define E1000E_RCTL_SBP        0x00000004
#define E1000E_RCTL_UPE        0x00000008
#define E1000E_RCTL_BAM        0x00008000
#define E1000E_RCTL_MPE        0x00000100
#define E1000E_RCTL_DPF        0x00400000
#define E1000E_RCTL_SECRC      0x04000000
#define E1000E_RCTL_LBM_MASK   0x00000C00
#define E1000E_RCTL_BSIZE_MASK 0x00030000
#define E1000E_RCTL_BSIZE_2048 0x00000000

/* ============ MAC 地址寄存器 ============ */
#define E1000E_REG_RAH         0x5404  /* Receive Address High */
#define E1000E_REG_RAL         0x5400  /* Receive Address Low */
#define E1000E_RAH_AV          0x80000000

/* ============ MTA (Multicast Table Array) ============ */
#define E1000E_REG_MTA(n)      (0x5200 + ((n) * 4))

/* ============ 统计信息 ============ */
#define E1000E_REG_GPRC        0x4074  /* Good Packets Received Count */
#define E1000E_REG_GPTC        0x4080  /* Good Packets Transmitted Count */

/* ============ 外设寄存器（BAR1 区域） ============ */
#define E1000E_REG_FFLT_DBG    0x05F50 /* 闪存调试寄存器 */

/* ============ TX Descriptor (Legacy) ============ */
struct E1000eTxDesc {
    volatile uint64_t buffer_addr;   /* +0  : 64-bit buffer address */
    volatile uint16_t length;        /* +8  : Data length */
    volatile uint8_t  cso;           /* +10 : Checksum offset */
    volatile uint8_t  cmd;           /* +11 : Command */
    volatile uint8_t  status;        /* +12 : Status */
    volatile uint8_t  css;           /* +13 : Checksum start */
    volatile uint16_t special;       /* +14 */
} __attribute__((packed));

/* TX Command */
#define E1000E_TX_CMD_EOP       0x01
#define E1000E_TX_CMD_IFCS      0x02
#define E1000E_TX_CMD_RS        0x08
#define E1000E_TX_CMD_RPS       0x10
#define E1000E_TX_CMD_IP        0x40
#define E1000E_TX_CMD_TCP       0x80

/* TX Status */
#define E1000E_TX_STAT_DD       0x01  /* Descriptor Done */

/* ============ RX Descriptor (Legacy) ============ */
struct E1000eRxDesc {
    volatile uint64_t buffer_addr;
    volatile uint16_t length;
    volatile uint16_t checksum;
    volatile uint8_t  status;
    volatile uint8_t  errors;
    volatile uint16_t special;
} __attribute__((packed));

/* RX Status */
#define E1000E_RX_STAT_DD       0x01  /* Descriptor Done */
#define E1000E_RX_STAT_EOP      0x02  /* End of Packet */

/* ============ PHY 寄存器 ============ */
#define E1000E_PHY_ADDR          1    /* 82574L PHY 地址 */
#define E1000E_MDIC_PHY_SHIFT   21
#define E1000E_MDIC_REG_SHIFT   16
#define E1000E_MDIC_OP_WRITE    0x04000000
#define E1000E_MDIC_OP_READ     0x08000000
#define E1000E_MDIC_READY       0x10000000
#define E1000E_MDIC_DATA_MASK   0x0000FFFF

#define PHY_CTRL                 0x00
#define PHY_STATUS               0x01
#define PHY_AUTONEG_ADV          0x04
#define PHY_LINK_STATUS          0x01
#define PHY_1000T_STATUS         0x0A

/* ============ 驱动私有数据（小于 256 字节，适合 4MB 约束） ============ */
struct E1000eAdapter {
    struct PciDevice *pci_dev;                      /* +0  PCIe 设备 */
    volatile uint8_t *hw_addr;                      /* +4  BAR0 MMIO 地址 */
    uint8_t  mac_addr[E1000E_MAC_ADDR_LEN];          /* +8   */
    uint8_t  link_up;                                /* +14  */
    uint8_t  speed;                                  /* +15  */
    uint8_t  duplex;                                 /* +16  */
    uint8_t  irq_idx;                                /* +17  */
    uint8_t  pad[2];
    uint16_t tx_head;                                /* +20  */
    uint16_t tx_tail;                                /* +22  */
    uint16_t rx_head;                                /* +24  */
    uint16_t rx_tail;                                /* +26  */
    uint32_t tx_stat;                                /* +28 发送统计 */
    uint32_t rx_stat;                                /* +32 接收统计 */
    uint32_t err_stat;                               /* +36 错误统计 */
    /* DMA 描述符暂不存于此结构，通过全局变量访问 */
};

/* ============ 驱动 API ============ */
int E1000eInit(void);
int E1000eSend(struct E1000eAdapter *adapter, const uint8_t *data, uint16_t len);
int E1000eRecv(struct E1000eAdapter *adapter, uint8_t *buf, uint16_t buf_len, uint16_t *recv_len);
void E1000eGetMac(struct E1000eAdapter *adapter, uint8_t *mac);
int E1000eIsLinkUp(struct E1000eAdapter *adapter);
void E1000eGetPciDevice(struct E1000eAdapter *adapter, struct PciDevice **dev);

#endif /* _E1000E_H_ */