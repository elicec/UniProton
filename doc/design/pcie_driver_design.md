# UniProton RTOS PCIe 子系统详细设计文档

## 版本历史

| 版本 | 日期 | 作者 | 说明 |
|------|------|------|------|
| V1.0 | 2026-06-04 | - | 初版 |

---

## 1 概述

### 1.1 目标

为 UniProton RTOS 设计一套**完整的、自包含的** PCIe 子系统，摆脱对 Linux 侧预配置的依赖，同时针对 **4MB 内存约束**进行深度优化，使驱动框架自身内存占用控制在 **64KB 以内**。

### 1.2 设计原则

| 原则 | 说明 |
|------|------|
| **零拷贝优先** | 所有数据通路避免不必要的内存拷贝 |
| **静态分配为主** | 编译期确定资源上限，运行时零动态分配 |
| **按需实例化** | 只为实际存在的设备分配管理结构 |
| **层次可裁剪** | 各子模块通过编译宏独立裁剪 |
| **RTOS 风格** | 无阻塞式 API、中断上下文安全、确定性延迟 |

### 1.3 与现有实现的关系

本设计**替代**现有 `src/drivers/pcie/` 目录下的实现，主要变更：

- 移除对 `proxybash_exec_lock` 和 Linux 文件节点的依赖
- 移除对 `list_head` 链表内核风格的依赖，改用 RTOS 静态数组管理
- 补齐独立中断管理、DMA 池化管理、Capability 解析、桥设备枚举等缺失能力
- 全面引入低内存优化机制

---

## 2 总体架构

### 2.1 分层架构

```
┌─────────────────────────────────────────────────────────┐
│                   应用层 (App / Demo)                     │
├─────────────────────────────────────────────────────────┤
│              PCIe 驱动接口层 (API Layer)                  │
│  pci_register_driver / pci_enable_device / dma_alloc... │
├──────────┬──────────┬──────────┬──────────┬─────────────┤
│  设备核心 │  中断管理  │  DMA管理   │  资源管理  │  Capability │
│  (Core)  │  (IRQ)   │  (DMA)   │ (Res)    │   (CAP)     │
├──────────┴──────────┴──────────┴──────────┴─────────────┤
│              配置空间访问层 (Config Space)                 │
│          ECAM MMIO / IO Port (可切换)                     │
├─────────────────────────────────────────────────────────┤
│              平台适配层 (Platform HAL)                     │
│    MMU映射 / 中断控制器 / 时钟 / 电源 / DMA地址映射       │
└─────────────────────────────────────────────────────────┘
```

### 2.2 模块依赖关系

```
Platform HAL ◄── Config Space ◄── Core ◄── API Layer
                                 ◄── IRQ Manager
                                 ◄── DMA Manager
                                 ◄── Resource Manager
                                 ◄── Capability Parser
```

### 2.3 编译配置宏

| 宏名 | 默认值 | 说明 |
|------|--------|------|
| `CONFIG_OS_OPTION_PCIE` | n | PCIe 子系统总开关 |
| `CONFIG_PCIE_MAX_DEVICES` | 4 | 最大同时管理的 PCIe 设备数 |
| `CONFIG_PCIE_MAX_BUSES` | 8 | 最大扫描 Bus 数 |
| `CONFIG_PCIE_MAX_IRQ_VECTORS` | 8 | 每设备最大中断向量数 |
| `CONFIG_PCIE_DMA_POOL_SIZE` | 0x20000 | DMA 池总大小（128KB） |
| `CONFIG_PCIE_DMA_POOL_COUNT` | 8 | DMA 池最大块数 |
| `CONFIG_PCIE_SUPPORT_BRIDGE` | n | 是否支持桥设备枚举 |
| `CONFIG_PCIE_SUPPORT_IO_PORT` | n | 是否支持 IO 端口配置空间访问 |
| `CONFIG_PCIE_SUPPORT_AER` | n | 是否支持高级错误报告 |
| `CONFIG_PCIE_SUPPORT_ATS` | n | 是否支持地址翻译服务 |
| `CONFIG_PCIE_SUPPORT_SRIOV` | n | 是否支持 SR-IOV 虚拟化 |
| `CONFIG_PCIE_DEBUG` | n | 调试日志开关 |

---

## 3 低内存优化专项设计

> **核心约束：系统总可用内存约 4MB，PCIe 子系统自身预算 ≤ 64KB，DMA 数据缓冲区另计。**

### 3.1 内存预算分配

| 区域 | 大小 | 说明 |
|------|------|------|
| 设备管理结构 | 4 × 128B = 512B | `PciDevice` 静态数组 |
| 驱动管理结构 | 4 × 32B = 128B | `PciDriver` 静态数组 |
| 中断映射表 | 4 × 8 × 4B = 128B | 设备-中断向量映射 |
| DMA 池管理 | 8 × 16B = 128B | DMA 块描述符 |
| BAR 映射表 | 4 × 6 × 16B = 384B | 设备 BAR 信息 |
| Capability 缓存 | 4 × 48B = 192B | 每设备 Cap 缓存 |
| 扫描临时数据 | 256B | 枚举期间临时使用 |
| 配置空间访问 | 8B | 基地址指针 |
| **框架合计** | **~1.8KB** | **不含 DMA 数据缓冲区** |
| DMA 数据池 | 128KB（可配） | 设备实际 DMA 缓冲区 |

### 3.2 关键优化策略

#### 3.2.1 静态池化替代动态分配

**问题**：原实现使用 `PRT_MemAlloc` 动态分配 `pci_dev` 结构，4MB 系统下内存碎片化风险极高。

**方案**：所有管理结构使用编译期静态数组，运行时从池中获取，零碎片。

```c
/* 编译期确定，运行时零分配 */
static struct PciDevice g_pcie_dev_pool[CONFIG_PCIE_MAX_DEVICES];
static struct PciDriver g_pcie_drv_pool[CONFIG_PCIE_MAX_DEVICES];
static struct PciDmaBlock g_dma_block_pool[CONFIG_PCIE_DMA_POOL_COUNT];
```

#### 3.2.2 位图索引替代链表

**问题**：原实现使用 `list_head` 双向链表管理设备和驱动，每个节点额外消耗 16 字节指针，且遍历缓存不友好。

**方案**：使用位图 + 静态数组，O(1) 分配/释放，缓存行友好。

```c
static uint32_t g_dev_bitmap;  /* bit[i]=1 表示 g_pcie_dev_pool[i] 已占用 */
static uint32_t g_drv_bitmap;

static inline int pool_alloc(uint32_t *bitmap, int max)
{
    int idx = __builtin_ffs(~(*bitmap)) - 1;
    if (idx < 0 || idx >= max) return -1;
    *bitmap |= (1U << idx);
    return idx;
}

static inline void pool_free(uint32_t *bitmap, int idx)
{
    *bitmap &= ~(1U << idx);
}
```

#### 3.2.3 惰性 BAR 解析

**问题**：原实现在设备创建时一次性解析全部 6 个 BAR，但多数设备仅使用 1~2 个 BAR。

**方案**：BAR 信息按需解析，首次访问时才读取配置空间，减少启动时间和临时内存。

```c
struct PciBarInfo {
    uint64_t start;
    uint64_t len;
    uint32_t flags;
    uint8_t  parsed : 1;   /* 是否已解析 */
    uint8_t  mapped : 1;   /* 是否已映射 */
    uint8_t  reserved : 6;
};
```

#### 3.2.4 DMA 池化分配器

**问题**：原实现 `dma_alloc_coherent` 是简单线性偏移分配，`dma_free_coherent` 为空实现，无法回收。

**方案**：固定大小块池 + 可选的变长伙伴分配器（编译期选择）。

```
DMA 池布局（128KB 示例）：
┌──────────────────────────────────────────────┐
│ Block0 │ Block1 │ Block2 │ ... │ Block7      │  每块 16KB
└──────────────────────────────────────────────┘

块描述符（16B/块）：
struct PciDmaBlock {
    uint32_t size;        /* 块大小 */
    uint8_t  in_use;      /* 是否占用 */
    uint8_t  owner_dev;   /* 所属设备索引 */
    uint16_t reserved;
    uint32_t pad;
};
```

#### 3.2.5 Capability 按需缓存

**问题**：PCIe 设备可能有多个 Capability（MSI、MSI-X、Power Management、AER 等），全部缓存消耗大量内存。

**方案**：仅缓存 Capability 偏移位置（每项 1 字节），需要时再读配置空间获取详细内容。

```c
#define PCIE_CAP_ID_MAX  16  /* 最多缓存16个Cap偏移 */

struct PciCapCache {
    uint8_t cap_id[PCIE_CAP_ID_MAX];     /* Capability ID */
    uint8_t cap_offset[PCIE_CAP_ID_MAX]; /* 配置空间偏移 */
    uint8_t count;                        /* 实际数量 */
};
```

#### 3.2.6 枚举范围受限扫描

**问题**：原实现扫描全部 256 个 Bus（256×32×8 = 65536 次 BDF 探测），在 ECAM 方式下每次探测都是内存访问，开销大。

**方案**：平台适配层提供 Bus 范围表，仅扫描有效 Bus；且支持提前终止。

```c
struct PciBusRange {
    uint8_t  bus_start;
    uint8_t  bus_end;
};

/* 平台适配层实现，通常只有2~4个范围 */
extern const struct PciBusRange *PciePlatGetBusRanges(int *count);
```

#### 3.2.7 结构体紧凑排列

```c
/* 原实现 pci_dev：约 200 字节（含6个resource + list_head + DMA字段） */
/* 优化后 PciDevice：128 字节 */

struct PciDevice {
    uint16_t vendor;           /* +0  */
    uint16_t device;           /* +2  */
    uint16_t sub_vendor;       /* +4  */
    uint16_t sub_device;       /* +6  */
    uint32_t class_rev;        /* +8  : class + revision 打包 */
    uint16_t bdf;              /* +12 : Bus/Dev/Func 压缩为16位 */
    uint8_t  irq_count;        /* +14 */
    uint8_t  flags;            /* +15 : bit0=msi, bit1=msix, bit2=master, bit3=enabled */
    int8_t   drv_idx;          /* +16 : 绑定的驱动索引（-1=未绑定） */
    int8_t   pool_idx;         /* +17 : 池中索引 */
    uint8_t  pad[2];           /* +18 */
    struct PciBarInfo bars[6]; /* +20 : 6×16=96 字节 */
    struct PciCapCache caps;   /* +116: 33 字节 */
    /* 总计: 128 字节（含对齐填充） */
};
```

---

## 4 模块详细设计

### 4.1 配置空间访问层（Config Space）

#### 4.1.1 架构

支持两种访问机制，编译期选择：

| 机制 | 适用场景 | 内存开销 |
|------|----------|----------|
| ECAM MMIO | ARMv8 / 现代 SoC | 8B（基地址指针） |
| IO Port | x86 传统方式 | 0B（使用固定端口地址） |

#### 4.1.2 接口设计

```c
/* pcie_config.h */

/* 配置空间访问操作集 */
struct PciConfigOps {
    uint32_t (*read)(uint16_t bdf, uint8_t offset, uint8_t width);
    void     (*write)(uint16_t bdf, uint8_t offset, uint8_t width, uint32_t val);
};

/* ECAM 实现 */
uint32_t PciConfigEcamRead(uint16_t bdf, uint8_t offset, uint8_t width);
void     PciConfigEcamWrite(uint16_t bdf, uint8_t offset, uint8_t width, uint32_t val);

/* IO Port 实现（x86） */
uint32_t PciConfigIoRead(uint16_t bdf, uint8_t offset, uint8_t width);
void     PciConfigIoWrite(uint16_t bdf, uint8_t offset, uint8_t width, uint32_t val);

/* 初始化：注册操作集 */
int PciConfigInit(const struct PciConfigOps *ops);

/* 便捷读写内联函数 */
static inline uint8_t  PciCfgRead8(uint16_t bdf, uint8_t offset);
static inline uint16_t PciCfgRead16(uint16_t bdf, uint8_t offset);
static inline uint32_t PciCfgRead32(uint16_t bdf, uint8_t offset);
static inline void PciCfgWrite8(uint16_t bdf, uint8_t offset, uint8_t val);
static inline void PciCfgWrite16(uint16_t bdf, uint8_t offset, uint16_t val);
static inline void PciCfgWrite32(uint16_t bdf, uint8_t offset, uint32_t val);
```

#### 4.1.3 BDF 编码

```c
/* 16位 BDF 编码（节省存储空间） */
#define PCI_BDF(bus, dev, func)  ((uint16_t)(((bus) & 0xff) << 8) | \
                                  (((dev) & 0x1f) << 3) | ((func) & 0x07))
#define PCI_BDF_BUS(bdf)         ((uint8_t)(((bdf) >> 8) & 0xff))
#define PCI_BDF_DEV(bdf)         ((uint8_t)(((bdf) >> 3) & 0x1f))
#define PCI_BDF_FUNC(bdf)        ((uint8_t)((bdf) & 0x07))

/* ECAM 地址计算 */
#define PCI_ECAM_ADDR(bdf, offset) \
    (((uint64_t)(bdf) << 12) | ((offset) & 0xfff))
```

#### 4.1.4 配置空间寄存器定义

保留原 `pcie_config.h` 中的标准 PCI 配置空间寄存器定义，新增 PCIe 扩展配置空间：

```c
/* PCIe 扩展配置空间 (0x100 ~ 0xFFF) */
#define PCI_EXT_CAP_OFFSET     0x100
#define PCI_EXT_CAP_ID_SHIFT   0
#define PCI_EXT_CAP_NEXT_SHIFT 12
#define PCI_EXT_CAP_ID_MASK    0xffff

/* 扩展 Capability ID */
#define PCI_EXT_CAP_ID_AER     0x0001
#define PCI_EXT_CAP_ID_VC      0x0002
#define PCI_EXT_CAP_ID_DSN     0x0003
#define PCI_EXT_CAP_ID_PWR     0x0004
#define PCI_EXT_CAP_ID_ATS     0x000f
#define PCI_EXT_CAP_ID_SRIOV   0x0010
```

### 4.2 设备核心模块（Core）

#### 4.2.1 数据结构

```c
/* pcie_core.h */

/* 设备标志位定义 */
#define PCI_DEV_F_MSI_ENABLED   0x01
#define PCI_DEV_F_MSIX_ENABLED  0x02
#define PCI_DEV_F_MASTER        0x04
#define PCI_DEV_F_ENABLED       0x08
#define PCI_DEV_F_BRIDGE        0x10
#define PCI_DEV_F_DEAD          0x20

/* BAR 信息 */
struct PciBarInfo {
    uint64_t start;
    uint64_t len;
    uint32_t flags;          /* IORESOURCE_IO / IORESOURCE_MEM / IORESOURCE_MEM_64 */
    uint8_t  parsed : 1;
    uint8_t  mapped : 1;
    uint8_t  reserved : 6;
};

/* Capability 缓存 */
#define PCIE_CAP_CACHE_MAX  16
struct PciCapCache {
    uint8_t cap_id[PCIE_CAP_CACHE_MAX];
    uint8_t cap_offset[PCIE_CAP_CACHE_MAX];
    uint8_t count;
};

/* PCIe 设备（128 字节） */
struct PciDevice {
    uint16_t vendor;
    uint16_t device;
    uint16_t sub_vendor;
    uint16_t sub_device;
    uint32_t class_rev;       /* 高24位class，低8位revision */
    uint16_t bdf;
    uint8_t  irq_count;
    uint8_t  flags;
    int8_t   drv_idx;
    int8_t   pool_idx;
    uint8_t  pad[2];
    struct PciBarInfo bars[6];
    struct PciCapCache caps;
};

/* PCIe 驱动（32 字节） */
struct PciDriver {
    const char *name;
    const struct PciDeviceId *id_table;
    int  (*probe)(struct PciDevice *dev, const struct PciDeviceId *id);
    void (*remove)(struct PciDevice *dev);
    int8_t  pool_idx;
    int8_t  dev_count;       /* 已绑定设备数 */
    uint8_t pad[2];
};

/* 设备 ID 匹配表 */
struct PciDeviceId {
    uint16_t vendor;
    uint16_t device;
    uint16_t sub_vendor;
    uint16_t sub_device;
    uint32_t class_mask;
    uint32_t class;
    uintptr_t driver_data;
};

#define PCI_ANY_ID  0xffff
#define PCI_DEVICE_ID(v, d) { .vendor = (v), .device = (d), \
    .sub_vendor = PCI_ANY_ID, .sub_device = PCI_ANY_ID }
```

#### 4.2.2 初始化流程

```
PciSubsystemInit()
  │
  ├─ PciConfigInit()           注册配置空间访问操作集
  │
  ├─ PciePlatEarlyInit()       平台早期初始化（时钟/电源/ECAM映射）
  │
  ├─ PciBusEnumerate()         总线枚举
  │    ├─ 遍历有效 Bus 范围
  │    ├─ 对每个 BDF 读取 Vendor/Device ID
  │    ├─ 过滤无效槽位和桥设备（除非开启 CONFIG_PCIE_SUPPORT_BRIDGE）
  │    ├─ 创建 PciDevice 并解析 Capabilities
  │    └─ 超过 CONFIG_PCIE_MAX_DEVICES 则停止
  │
  └─ PciDriverBindAll()        驱动绑定
       ├─ 遍历已注册驱动
       ├─ 用 id_table 匹配设备
       └─ 调用 probe()
```

#### 4.2.3 核心接口

```c
/* pcie_core.h */

/*
 * PCIe 子系统初始化（系统启动时调用一次）
 * @param cfg_ops  配置空间访问操作集
 * @return OS_OK 成功, 其它失败
 */
int PciSubsystemInit(const struct PciConfigOps *cfg_ops);

/*
 * 注册 PCIe 设备驱动
 * @param drv  驱动结构体指针（需由调用方持久化，如 static 变量）
 * @return OS_OK 成功, 其它失败
 */
int PciRegisterDriver(struct PciDriver *drv);

/*
 * 注销 PCIe 设备驱动
 * @param drv  驱动结构体指针
 * @return OS_OK 成功, 其它失败
 */
int PciUnregisterDriver(struct PciDriver *drv);

/*
 * 获取设备当前绑定的驱动
 * @param dev  设备指针
 * @return 驱动指针, NULL 表示未绑定
 */
struct PciDriver *PciGetDriver(struct PciDevice *dev);

/*
 * 遍历所有已发现的设备
 * @param callback  遍历回调，返回非0停止遍历
 * @param arg       回调参数
 */
void PciForEachDevice(int (*callback)(struct PciDevice *dev, void *arg), void *arg);
```

#### 4.2.4 设备操作接口

```c
/*
 * 启用设备（设置 COMMAND 寄存器 IO/MEM 位）
 * @return OS_OK 成功
 */
int PciEnableDevice(struct PciDevice *dev);

/*
 * 禁用设备（清除 COMMAND 寄存器 MASTER 位）
 * @return OS_OK 成功
 */
int PciDisableDevice(struct PciDevice *dev);

/*
 * 设置设备为 Bus Master
 */
void PciSetMaster(struct PciDevice *dev);

/*
 * 清除设备 Bus Master 位
 */
void PciClearMaster(struct PciDevice *dev);

/*
 * 获取 BAR 资源信息（惰性解析，首次调用时读配置空间）
 * @param dev   设备指针
 * @param bar   BAR 编号 (0~5)
 * @param info  输出 BAR 信息
 * @return OS_OK 成功
 */
int PciBarGet(struct PciDevice *dev, uint8_t bar, struct PciBarInfo *info);

/*
 * 映射 BAR 到 CPU 地址空间（调用平台 HAL 的 MMU 映射）
 * @param dev   设备指针
 * @param bar   BAR 编号
 * @param va    输出映射后的虚拟地址
 * @return OS_OK 成功
 */
int PciBarMap(struct PciDevice *dev, uint8_t bar, uintptr_t *va);

/*
 * 解除 BAR 映射
 */
int PciBarUnmap(struct PciDevice *dev, uint8_t bar);

/* BAR 便捷宏（兼容旧接口风格） */
#define pci_resource_start(dev, bar)  ((dev)->bars[(bar)].start)
#define pci_resource_len(dev, bar)    ((dev)->bars[(bar)].len)
#define pci_resource_flags(dev, bar)  ((dev)->bars[(bar)].flags)
```

### 4.3 中断管理模块（IRQ）

#### 4.3.1 设计思路

**独立于 Linux**：不再依赖 Linux 侧文件节点获取中断号，而是直接与中断控制器（GIC）交互。

**两种中断模式**：

| 模式 | 适用场景 | 实现方式 |
|------|----------|----------|
| MSI | 少量中断（1~32） | 写 MSI Capability 的 Message Address/Data |
| MSI-X | 大量中断（1~2048） | 写 MSI-X Table（BAR 空间内） |

> Legacy INTx 不作为主要支持目标，仅提供兼容接口。

#### 4.3.2 数据结构

```c
/* pcie_irq.h */

#define PCI_IRQ_LEGACY  0x01
#define PCI_IRQ_MSI     0x02
#define PCI_IRQ_MSIX    0x04

/* 中断向量信息（8 字节/条） */
struct PciIrqVector {
    uint32_t hw_irq;       /* 硬件中断号（GIC SPI 编号） */
    uint16_t msi_index;    /* MSI/MSI-X 表索引 */
    uint16_t flags;        /* 0=未使用, 1=MSI, 2=MSI-X */
};

/* 每设备中断管理上下文 */
struct PciIrqCtx {
    struct PciIrqVector vectors[CONFIG_PCIE_MAX_IRQ_VECTORS];
    uint8_t  count;        /* 已分配向量数 */
    uint8_t  mode;         /* PCI_IRQ_MSI / PCI_IRQ_MSIX */
    uint8_t  cap_offset;   /* MSI/MSI-X Capability 偏移 */
    uint8_t  pad;
};
```

#### 4.3.3 接口设计

```c
/*
 * 申请中断向量
 * @param dev      设备指针
 * @param min_vec  最少向量数
 * @param max_vec  最多向量数
 * @param flags    中断类型（PCI_IRQ_MSI | PCI_IRQ_MSIX）
 * @return 实际分配的向量数, <=0 失败
 */
int PciAllocIrqVectors(struct PciDevice *dev, unsigned int min_vecs,
    unsigned int max_vecs, unsigned int flags);

/*
 * 获取指定索引的中断向量号
 * @param dev  设备指针
 * @param idx  向量索引
 * @return 硬件中断号, <=0 无效
 */
int PciIrqVector(struct PciDevice *dev, int idx);

/*
 * 释放已分配的中断向量
 */
void PciFreeIrqVectors(struct PciDevice *dev);

/*
 * 注册中断处理函数
 * @param dev     设备指针
 * @param idx     向量索引
 * @param handler 中断处理函数
 * @param arg     处理函数参数
 * @param prio    中断优先级
 * @return OS_OK 成功
 */
int PciRequestIrq(struct PciDevice *dev, int idx,
    HwiProcFunc handler, HwiArg arg, HwiPrior prio);

/*
 * 注销中断处理函数
 */
int PciFreeIrq(struct PciDevice *dev, int idx);
```

#### 4.3.4 MSI/MSI-X 使能流程

```
PciAllocIrqVectors(dev, 2, 4, PCI_IRQ_MSIX)
  │
  ├─ PciCapFind(dev, PCI_CAP_MSIX)
  │    └─ 从 caps 缓存查找，未命中则遍历 Capability 链
  │
  ├─ 读取 MSI-X Capability: Message Control, Table Offset/BIR, PBA Offset/BIR
  │
  ├─ PciePlatIrqAlloc(count)    ← 平台 HAL 分配硬件中断号
  │    └─ 调用 GIC 分配器，获取连续或离散的 SPI 编号
  │
  ├─ 写入 MSI-X Table 条目
  │    ├─ Message Address = 平台配置的 MSI 地址（GIC ITS / Distributor 基地址）
  │    ├─ Message Data   = hw_irq 编号
  │    └─ Vector Control = 0（未屏蔽）
  │
  ├─ 使能 MSI-X（写 Message Control 的 Enable 位）
  │
  └─ 记录 vectors[] 到设备中断上下文
```

#### 4.3.5 低内存优化：中断亲和性

在 SMP 场景下，通过 `PRT_HwiSetAffinity` 将 PCIe 中断绑定到指定核心，避免跨核中断开销：

```c
int PciIrqSetAffinity(struct PciDevice *dev, int idx, uint32_t core_mask)
{
    int hw_irq = PciIrqVector(dev, idx);
    if (hw_irq <= 0) return OS_FAIL;
    return PRT_HwiSetAffinity((HwiHandle)hw_irq, core_mask);
}
```

### 4.4 DMA 管理模块

#### 4.4.1 架构选择

提供两种 DMA 分配器，编译期选择：

| 分配器 | 适用场景 | 内存开销 | 碎片 |
|--------|----------|----------|------|
| **固定块池** | 设备 DMA 大小固定（如网卡 MTU） | 8×16B = 128B | 无 |
| **简易伙伴** | DMA 大小变化较大 | 8×16B + 128B 位图 | 少量 |

默认使用固定块池，适合低内存场景。

#### 4.4.2 固定块池设计

```c
/* pcie_dma.h */

struct PciDmaBlock {
    uint32_t size;           /* 块大小 */
    uint8_t  in_use;         /* 0=空闲, 1=占用 */
    uint8_t  owner_dev;      /* 所属设备池索引 */
    uint16_t reserved;
    uint32_t pad;
};

struct PciDmaPool {
    uintptr_t   base_pa;     /* 物理基地址 */
    uintptr_t   base_va;     /* 虚拟基地址（MMU 映射后） */
    uintptr_t   base_iova;   /* IOVA 地址（IOMMU/SMMU 映射后） */
    size_t      total_size;  /* 池总大小 */
    size_t      block_size;  /* 单块大小 */
    uint32_t    alloc_bitmap;/* 分配位图 */
    struct PciDmaBlock blocks[CONFIG_PCIE_DMA_POOL_COUNT];
};

/* DMA 地址三元组 */
struct PciDmaAddr {
    uintptr_t pa;    /* 物理地址（CPU 访问） */
    uintptr_t va;    /* 虚拟地址（CPU 访问，MMU 映射后） */
    uintptr_t iova;  /* IOVA 地址（设备 DMA 访问） */
};
```

#### 4.4.3 接口设计

```c
/*
 * 初始化 DMA 池
 * @param base_pa   物理基地址（需平台预留的连续物理内存）
 * @param size      池总大小
 * @param block_sz  单块大小（0 表示使用 size / CONFIG_PCIE_DMA_POOL_COUNT）
 * @return OS_OK 成功
 */
int PciDmaPoolInit(uintptr_t base_pa, size_t size, size_t block_sz);

/*
 * 分配 DMA 一致性内存
 * @param dev        设备指针
 * @param size       请求大小
 * @param addr       输出地址三元组
 * @return OS_OK 成功
 */
int PciDmaAlloc(struct PciDevice *dev, size_t size, struct PciDmaAddr *addr);

/*
 * 释放 DMA 内存
 * @param dev  设备指针
 * @param addr 地址三元组
 */
void PciDmaFree(struct PciDevice *dev, struct PciDmaAddr *addr);

/*
 * 获取 DMA 池使用统计
 */
void PciDmaPoolStat(size_t *total, size_t *used, size_t *max_block);
```

#### 4.4.4 低内存优化：DMA 地址映射

在 4MB 系统中，DMA 缓冲区必须使用**预留的物理内存**，不能与系统堆共享。初始化流程：

```
PciDmaPoolInit(pa, size, 0)
  │
  ├─ 记录 base_pa
  │
  ├─ PciePlatMmuMap(base_pa, size, VA_DMA_BASE)
  │    └─ 映射到固定的虚拟地址窗口，建立页表项
  │    └─ 属性：Device-nGnRE 或 Normal-NC（根据设备需求）
  │
  ├─ PciePlatIommuMap(base_pa, size, IOVA_DMA_BASE)  [可选]
  │    └─ 如果平台有 IOMMU/SMMU，建立 IOVA 映射
  │
  └─ 初始化 block 描述符和分配位图
```

#### 4.4.5 低内存优化：流式 DMA 映射

对于不需要一致性内存的场景（如网络报文发送），提供流式映射接口，避免预分配大块内存：

```c
/*
 * 流式 DMA 映射：将已有缓冲区映射给设备
 * @param dev     设备指针
 * @param cpu_addr CPU 侧虚拟地址
 * @param size    大小
 * @param dir     方向：PCI_DMA_TO_DEVICE / PCI_DMA_FROM_DEVICE / PCI_DMA_BIDIR
 * @param addr    输出 DMA 地址
 * @return OS_OK 成功
 */
int PciDmaMapSingle(struct PciDevice *dev, void *cpu_addr, size_t size,
    int dir, uintptr_t *dma_addr);

/*
 * 流式 DMA 解映射
 */
void PciDmaUnmapSingle(struct PciDevice *dev, uintptr_t dma_addr,
    size_t size, int dir);

#define PCI_DMA_TO_DEVICE   0
#define PCI_DMA_FROM_DEVICE 1
#define PCI_DMA_BIDIR       2
```

### 4.5 Capability 解析模块

#### 4.5.1 设计

PCI Capability 链表从配置空间偏移 0x34（CAP_PTR）开始遍历。为减少运行时内存，仅在设备发现时一次性遍历链表，缓存 ID 和偏移到 `PciCapCache` 中。

#### 4.5.2 接口

```c
/* pcie_cap.h */

/*
 * 解析设备 Capability 链表，结果缓存到 dev->caps
 * @param dev  设备指针
 * @return OS_OK 成功
 */
int PciCapParse(struct PciDevice *dev);

/*
 * 查找指定 Capability
 * @param dev    设备指针
 * @param cap_id Capability ID
 * @return 配置空间偏移, 0 表示未找到
 */
uint8_t PciCapFind(struct PciDevice *dev, uint8_t cap_id);

/*
 * 读取 Capability 寄存器
 * @param dev     设备指针
 * @param cap_id  Capability ID
 * @param offset  Capability 内偏移
 * @param width   读取宽度 (1/2/4)
 * @return 寄存器值
 */
uint32_t PciCapRead(struct PciDevice *dev, uint8_t cap_id,
    uint8_t offset, uint8_t width);

/*
 * 写入 Capability 寄存器
 */
void PciCapWrite(struct PciDevice *dev, uint8_t cap_id,
    uint8_t offset, uint8_t width, uint32_t val);

/*
 * 解析 PCIe 扩展 Capability 链表（偏移 0x100 起）
 * @return OS_OK 成功
 */
int PciExtCapParse(struct PciDevice *dev);
```

#### 4.5.3 常用 Capability ID

```c
#define PCI_CAP_ID_PM       0x01  /* Power Management */
#define PCI_CAP_ID_AGP      0x02
#define PCI_CAP_ID_VPD      0x03
#define PCI_CAP_ID_SLOTID   0x04
#define PCI_CAP_ID_MSI      0x05  /* MSI */
#define PCI_CAP_ID_CHSWP    0x06
#define PCI_CAP_ID_PCIX     0x07
#define PCI_CAP_ID_HT       0x08
#define PCI_CAP_ID_VNDR     0x09  /* Vendor Specific */
#define PCI_CAP_ID_DBG      0x0a
#define PCI_CAP_ID_CCRC     0x0b
#define PCI_CAP_ID_SHPC     0x0c
#define PCI_CAP_ID_SSVID    0x0d
#define PCI_CAP_ID_AGP3     0x0e
#define PCI_CAP_ID_SECDEV   0x0f
#define PCI_CAP_ID_EXP      0x10  /* PCIe Capability */
#define PCI_CAP_ID_MSIX     0x11  /* MSI-X */
#define PCI_CAP_ID_SATA     0x12
#define PCI_CAP_ID_AF       0x13
```

### 4.6 资源管理模块

#### 4.6.1 设计

管理 PCI 设备的 I/O 端口和内存区域资源，防止多个驱动对同一 BAR 的冲突访问。

在低内存场景下，使用**位图 + 引用计数**替代 Linux 的 resource tree：

```c
/* pcie_resource.h */

/* BAR 资源占用记录（每设备 6 个 BAR，每 BAR 1 bit） */
struct PciResMap {
    uint8_t bar_owned;     /* bit[i]=1 表示 BAR i 已被某驱动占用 */
    uint8_t bar_mapped;    /* bit[i]=1 表示 BAR i 已映射 */
};

static struct PciResMap g_res_map[CONFIG_PCIE_MAX_DEVICES];
```

#### 4.6.2 接口

```c
/*
 * 请求设备资源（标记 BAR 为占用状态）
 * @param dev      设备指针
 * @param bar_mask 需要占用的 BAR 位掩码（bit0=BAR0, bit1=BAR1...）
 * @return OS_OK 成功, OS_FAIL 已被占用
 */
int PciRequestRegions(struct PciDevice *dev, uint8_t bar_mask);

/*
 * 释放设备资源
 */
void PciReleaseRegions(struct PciDevice *dev);

/*
 * 检查 BAR 是否已被占用
 */
bool PciBarIsOwned(struct PciDevice *dev, uint8_t bar);
```

### 4.7 桥设备枚举（可选模块）

> 仅在 `CONFIG_PCIE_SUPPORT_BRIDGE=y` 时编译。

#### 4.7.1 设计

桥设备枚举采用**深度优先递归扫描**，但限制最大递归深度以控制栈使用：

```c
#define PCIE_MAX_BRIDGE_DEPTH  4   /* 最大桥级联深度 */
#define PCIE_MAX_BRIDGES       8   /* 最大桥设备数 */

struct PciBridgeInfo {
    uint16_t bdf;
    uint8_t  primary_bus;    /* 主总线号 */
    uint8_t  secondary_bus;  /* 次级总线号 */
    uint8_t  subordinate_bus;/* 下级总线号 */
    uint8_t  pad;
};

static struct PciBridgeInfo g_bridges[PCIE_MAX_BRIDGES];
static uint8_t g_bridge_count;
```

#### 4.7.2 枚举算法

```
PciBusEnumerate():
  for bus in bus_ranges:
    for dev in 0..31:
      for func in 0..7:
        bdf = PCI_BDF(bus, dev, func)
        if vendor_id == 0xffff: continue

        header_type = PciCfgRead8(bdf, PCI_HEADER_TYPE)
        if header_type == PCI_HEADER_TYPE_BRIDGE:
          if CONFIG_PCIE_SUPPORT_BRIDGE:
            PciBridgeScan(bdf, depth=0)
        elif header_type == PCI_HEADER_TYPE_NORMAL:
          PciDeviceCreate(bdf)
```

```
PciBridgeScan(bdf, depth):
  if depth >= PCIE_MAX_BRIDGE_DEPTH: return
  if g_bridge_count >= PCIE_MAX_BRIDGES: return

  读取 primary/secondary/subordinate bus 号
  记录到 g_bridges[]
  g_bridge_count++

  递归扫描 secondary_bus ~ subordinate_bus 范围
```

### 4.8 平台适配层（Platform HAL）

#### 4.8.1 设计

平台适配层将所有硬件相关操作抽象为函数指针表，不同 SoC 平台提供各自的实现：

```c
/* pcie_plat.h */

struct PciPlatOps {
    /* 早期初始化（时钟、电源、ECAM 映射） */
    int (*early_init)(void);

    /* 获取有效 Bus 范围 */
    const struct PciBusRange *(*get_bus_ranges)(int *count);

    /* MMU 地址映射 */
    int (*mmu_map)(uintptr_t pa, size_t size, uintptr_t *va);

    /* MMU 地址解映射 */
    void (*mmu_unmap)(uintptr_t va, size_t size);

    /* 硬件中断分配（从 GIC 分配 SPI） */
    int (*irq_alloc)(int count, uint32_t *hw_irqs);

    /* 硬件中断释放 */
    void (*irq_free)(const uint32_t *hw_irqs, int count);

    /* 获取 MSI 地址（GIC ITS 或 Distributor 基地址） */
    uintptr_t (*msi_get_addr)(void);

    /* IOMMU/SMMU 映射（可选，NULL 表示直通） */
    int (*iommu_map)(uintptr_t pa, size_t size, uintptr_t *iova);

    /* IOMMU/SMMU 解映射 */
    void (*iommu_unmap)(uintptr_t iova, size_t size);

    /* DMA 缓冲区物理内存信息 */
    int (*dma_mem_info)(uintptr_t *pa, size_t *size);
};

/*
 * 注册平台操作集（各 SoC 平台在初始化时调用）
 */
int PciPlatRegister(const struct PciPlatOps *ops);
```

#### 4.8.2 平台适配示例（kp920）

```c
/* kp920_pcie_plat.c */

static int kp920_early_init(void)
{
    /* 映射 ECAM 配置空间 */
    return mmu_request(ECAM_BASE, ECAM_SIZE);
}

static const struct PciBusRange *kp920_get_bus_ranges(int *count)
{
    static const struct PciBusRange ranges[] = {
        { 0x00, 0x3f }, { 0x74, 0x75 }, { 0x78, 0x79 },
        { 0x7c, 0x7d }, { 0x80, 0x9f },
    };
    *count = sizeof(ranges) / sizeof(ranges[0]);
    return ranges;
}

static int kp920_irq_alloc(int count, uint32_t *hw_irqs)
{
    /* 从 GIC 分配 SPI 中断号 */
    for (int i = 0; i < count; i++) {
        hw_irqs[i] = g_next_spi++;
    }
    return count;
}

static uintptr_t kp920_msi_get_addr(void)
{
    /* GICv3 ITS 基地址或 GICD SETSPI 寄存器地址 */
    return GICD_BASE + 0x40;
}

const struct PciPlatOps g_kp920_pcie_ops = {
    .early_init     = kp920_early_init,
    .get_bus_ranges = kp920_get_bus_ranges,
    .mmu_map        = kp920_mmu_map,
    .mmu_unmap      = kp920_mmu_unmap,
    .irq_alloc      = kp920_irq_alloc,
    .irq_free       = kp920_irq_free,
    .msi_get_addr   = kp920_msi_get_addr,
    .iommu_map      = NULL,   /* 无 IOMMU，直通 */
    .iommu_unmap    = NULL,
    .dma_mem_info   = kp920_dma_mem_info,
};
```

---

## 5 兼容性接口

为兼容现有驱动代码，提供兼容层宏和内联函数：

```c
/* pcie_compat.h - 兼容旧 API */

/* 旧类型名映射 */
#define pci_dev      PciDevice
#define pci_driver   PciDriver
#define pci_device_id PciDeviceId

/* 旧 API 映射 */
#define pci_frame_init(base)        PciSubsystemInit(&g_ecam_ops)
#define pci_register_driver(drv)    PciRegisterDriver(drv)
#define pci_enable_device(dev)      PciEnableDevice(dev)
#define pci_disable_device(dev)     PciDisableDevice(dev)
#define pci_set_master(dev)         PciSetMaster(dev)
#define pci_alloc_irq_vectors(d,mn,mx,f) PciAllocIrqVectors(d,mn,mx,f)
#define pci_irq_vector(dev, i)      PciIrqVector(dev, i)
#define pci_request_regions(dev, n) PciRequestRegions(dev, 0x3F)
#define pci_release_regions(dev)    PciReleaseRegions(dev)

/* DMA 兼容（旧接口返回 pa 作为 va，新接口需调整） */
static inline void *dma_alloc_coherent(struct PciDevice *dev, size_t size,
    uintptr_t *dma_handle, uint32_t gfp)
{
    struct PciDmaAddr addr;
    int ret = PciDmaAlloc(dev, size, &addr);
    if (ret != OS_OK) return NULL;
    *dma_handle = addr.iova;
    return (void *)addr.va;
}

static inline void dma_free_coherent(struct PciDevice *dev, size_t size,
    void *cpu_addr, uintptr_t dma_handle)
{
    struct PciDmaAddr addr = { .va = (uintptr_t)cpu_addr, .iova = dma_handle };
    PciDmaFree(dev, &addr);
}
```

---

## 6 错误处理

### 6.1 错误码定义

遵循 UniProton 错误码规范，使用 `OS_MID_HARDDRV` (0x0e) 作为模块 ID：

```c
#define OS_ERRNO_PCIE_BASE          OS_ERRNO_BUILD_ERROR(OS_MID_HARDDRV, 0x20)

#define OS_ERRNO_PCIE_INIT_FAILED       (OS_ERRNO_PCIE_BASE + 0x01)
#define OS_ERRNO_PCIE_DEV_POOL_FULL     (OS_ERRNO_PCIE_BASE + 0x02)
#define OS_ERRNO_PCIE_DRV_POOL_FULL     (OS_ERRNO_PCIE_BASE + 0x03)
#define OS_ERRNO_PCIE_DEV_NOT_FOUND     (OS_ERRNO_PCIE_BASE + 0x04)
#define OS_ERRNO_PCIE_IRQ_ALLOC_FAILED  (OS_ERRNO_PCIE_BASE + 0x05)
#define OS_ERRNO_PCIE_DMA_ALLOC_FAILED  (OS_ERRNO_PCIE_BASE + 0x06)
#define OS_ERRNO_PCIE_DMA_POOL_FULL     (OS_ERRNO_PCIE_BASE + 0x07)
#define OS_ERRNO_PCIE_BAR_INVALID       (OS_ERRNO_PCIE_BASE + 0x08)
#define OS_ERRNO_PCIE_BAR_MAP_FAILED    (OS_ERRNO_PCIE_BASE + 0x09)
#define OS_ERRNO_PCIE_CAP_NOT_FOUND     (OS_ERRNO_PCIE_BASE + 0x0a)
#define OS_ERRNO_PCIE_RES_CONFLICT      (OS_ERRNO_PCIE_BASE + 0x0b)
#define OS_ERRNO_PCIE_NO_PLAT_OPS       (OS_ERRNO_PCIE_BASE + 0x0c)
#define OS_ERRNO_PCIE_BRIDGE_OVERFLOW   (OS_ERRNO_PCIE_BASE + 0x0d)
#define OS_ERRNO_PCIE_CFG_ACCESS_ERR    (OS_ERRNO_PCIE_BASE + 0x0e)
```

### 6.2 AER 错误处理（可选）

当 `CONFIG_PCIE_SUPPORT_AER=y` 时，注册 AER 中断处理函数：

```c
/*
 * AER 中断处理流程：
 * 1. 读取 AER Capability 中的 Correctable/Uncorrectable Error Status
 * 2. 根据错误类型执行回调
 * 3. 清除错误状态位
 */
struct PciAerHandler {
    void (*correctable)(struct PciDevice *dev, uint32_t status);
    void (*uncorrectable)(struct PciDevice *dev, uint32_t status);
    void (*fatal)(struct PciDevice *dev, uint32_t status);
};

int PciAerRegisterHandler(struct PciDevice *dev, const struct PciAerHandler *handler);
```

---

## 7 目录结构

```
src/drivers/pcie/
├── CMakeLists.txt           # 构建脚本
├── pcie.h                   # 总头文件（包含所有子模块头文件）
├── pcie_config.h            # 配置空间寄存器定义
├── pcie_config.c            # 配置空间访问实现（ECAM/IO Port）
├── pcie_core.h              # 核心数据结构定义
├── pcie_core.c              # 核心逻辑：初始化、枚举、驱动绑定
├── pcie_irq.h               # 中断管理接口
├── pcie_irq.c               # MSI/MSI-X 中断管理实现
├── pcie_dma.h               # DMA 管理接口
├── pcie_dma.c               # DMA 池化分配器实现
├── pcie_cap.h               # Capability 解析接口
├── pcie_cap.c               # Capability 链表遍历与缓存
├── pcie_resource.h          # 资源管理接口
├── pcie_resource.c          # BAR 资源占用管理
├── pcie_plat.h              # 平台适配层接口
├── pcie_compat.h            # 旧 API 兼容层（仅内联函数和宏）
└── pcie_bridge.c            # 桥设备枚举（条件编译）
```

---

## 8 构建集成

### 8.1 CMakeLists.txt

```cmake
# src/drivers/pcie/CMakeLists.txt

if (NOT ${CONFIG_OS_OPTION_PCIE})
    return()
endif()

add_library_ex(pcie_config.c)
add_library_ex(pcie_core.c)
add_library_ex(pcie_irq.c)
add_library_ex(pcie_dma.c)
add_library_ex(pcie_cap.c)
add_library_ex(pcie_resource.c)

if (${CONFIG_PCIE_SUPPORT_BRIDGE})
    add_library_ex(pcie_bridge.c)
endif()
```

### 8.2 defconfig 示例

```ini
# PCIe 子系统
CONFIG_OS_OPTION_PCIE=y
CONFIG_PCIE_MAX_DEVICES=4
CONFIG_PCIE_MAX_BUSES=8
CONFIG_PCIE_MAX_IRQ_VECTORS=8
CONFIG_PCIE_DMA_POOL_SIZE=0x20000
CONFIG_PCIE_DMA_POOL_COUNT=8
CONFIG_PCIE_SUPPORT_BRIDGE=n
CONFIG_PCIE_SUPPORT_IO_PORT=n
CONFIG_PCIE_SUPPORT_AER=n
CONFIG_PCIE_SUPPORT_ATS=n
CONFIG_PCIE_SUPPORT_SRIOV=n
CONFIG_PCIE_DEBUG=n
```

---

## 9 使用示例

### 9.1 平台初始化

```c
/* 平台适配层注册（BSP 初始化阶段） */
#include "pcie_plat.h"

extern const struct PciPlatOps g_kp920_pcie_ops;
extern const struct PciConfigOps g_ecam_config_ops;

void PciePlatInit(void)
{
    PciPlatRegister(&g_kp920_pcie_ops);

    /* 初始化 DMA 池（使用平台预留的物理内存） */
    uintptr_t dma_pa;
    size_t dma_size;
    g_kp920_pcie_ops.dma_mem_info(&dma_pa, &dma_size);
    PciDmaPoolInit(dma_pa, dma_size, 0);

    /* 初始化 PCIe 子系统 */
    PciSubsystemInit(&g_ecam_config_ops);
}
```

### 9.2 驱动编写

```c
#include "pcie.h"

#define MY_VENDOR_ID  0x19e5
#define MY_DEVICE_ID  0xa221

static struct PciDeviceId g_my_dev_tbl[] = {
    { PCI_DEVICE_ID(MY_VENDOR_ID, MY_DEVICE_ID) },
    { 0, }  /* 哨兵 */
};

static int my_probe(struct PciDevice *dev, const struct PciDeviceId *id)
{
    int ret, i;

    ret = PciEnableDevice(dev);
    if (ret != OS_OK) return ret;

    PciSetMaster(dev);

    /* 请求 BAR0 和 BAR2 */
    ret = PciRequestRegions(dev, 0x05);  /* bit0 + bit2 */
    if (ret != OS_OK) goto err_disable;

    /* 映射 BAR0 */
    uintptr_t bar0_va;
    ret = PciBarMap(dev, 0, &bar0_va);
    if (ret != OS_OK) goto err_release;

    /* 申请 MSI-X 中断 */
    int nvec = PciAllocIrqVectors(dev, 2, 4, PCI_IRQ_MSIX);
    if (nvec <= 0) goto err_unmap;

    /* 注册中断处理 */
    for (i = 0; i < nvec; i++) {
        int irq = PciIrqVector(dev, i);
        PRT_HwiSetAttr((HwiHandle)irq, 12, OS_HWI_MODE_ENGROSS);
        PRT_HwiCreate((HwiHandle)irq, my_irq_handler, (HwiArg)dev);
        PRT_HwiEnable((HwiHandle)irq);
    }

    /* 分配 DMA 缓冲区 */
    struct PciDmaAddr dma_addr;
    ret = PciDmaAlloc(dev, 4096, &dma_addr);
    if (ret != OS_OK) goto err_irq;

    /* 配置设备 DMA 引擎 */
    *(volatile uint32_t *)(bar0_va + DMA_ADDR_REG) = (uint32_t)dma_addr.iova;

    return OS_OK;

err_irq:
    PciFreeIrqVectors(dev);
err_unmap:
    PciBarUnmap(dev, 0);
err_release:
    PciReleaseRegions(dev);
err_disable:
    PciDisableDevice(dev);
    return ret;
}

static void my_remove(struct PciDevice *dev)
{
    PciFreeIrqVectors(dev);
    PciBarUnmap(dev, 0);
    PciReleaseRegions(dev);
    PciDisableDevice(dev);
}

static struct PciDriver my_driver = {
    .name     = "my_pcie_dev",
    .id_table = g_my_dev_tbl,
    .probe    = my_probe,
    .remove   = my_remove,
};

/* 驱动注册（可在模块初始化或应用初始化时调用） */
void MyDriverInit(void)
{
    PciRegisterDriver(&my_driver);
}
```

---

## 10 内存占用汇总

### 10.1 框架自身内存（不含代码段）

| 模块 | 数据段 (BSS/RO) | 说明 |
|------|-----------------|------|
| 设备池 | 512B | 4 × 128B |
| 驱动池 | 128B | 4 × 32B |
| 中断映射 | 128B | 4 × 8 × 4B |
| DMA 块描述 | 128B | 8 × 16B |
| BAR 信息 | 384B | 4 × 6 × 16B |
| Cap 缓存 | 192B | 4 × 48B |
| 资源映射 | 8B | 4 × 2B |
| 桥设备 | 40B | 8 × 5B（可选） |
| 全局状态 | 64B | 位图、计数器等 |
| **合计** | **~1.6KB** | **不含 DMA 数据池** |

### 10.2 DMA 数据池

| 配置 | 大小 | 说明 |
|------|------|------|
| `CONFIG_PCIE_DMA_POOL_SIZE` | 128KB（默认） | 可根据实际设备需求调整 |
| 最小配置 | 16KB | 仅 1 个设备，小块 DMA |
| 最大配置 | 512KB | 多设备，大块 DMA |

### 10.3 代码段估算

| 模块 | 估算大小 | 说明 |
|------|----------|------|
| pcie_config.c | ~2KB | 配置空间读写 |
| pcie_core.c | ~6KB | 枚举、匹配、设备管理 |
| pcie_irq.c | ~4KB | MSI/MSI-X 管理 |
| pcie_dma.c | ~3KB | DMA 池化分配 |
| pcie_cap.c | ~2KB | Capability 解析 |
| pcie_resource.c | ~1KB | 资源管理 |
| pcie_bridge.c | ~2KB | 桥枚举（可选） |
| **合计** | **~20KB** | **Thumb/AArch64 精简编码** |

### 10.4 总内存占用

| 类别 | 大小 |
|------|------|
| 代码段 | ~20KB |
| 数据段（框架） | ~1.6KB |
| DMA 数据池 | 128KB（可配） |
| **总计** | **~150KB**（默认配置） |
| **最小配置** | **~38KB**（1设备 + 16KB DMA） |

---

## 11 与原实现的对比

| 特性 | 原实现 | 新设计 |
|------|--------|--------|
| Linux 依赖 | 强依赖（文件节点、proxybash） | 完全独立 |
| 内存分配 | 动态 PRT_MemAlloc | 静态池化，零碎片 |
| DMA 管理 | 线性偏移，无法释放 | 池化分配器，支持释放 |
| 中断管理 | 从 Linux 文件解析 | 直接与 GIC 交互 |
| BAR 解析 | 全量立即解析 | 惰性按需解析 |
| Capability | 不支持 | 支持标准 + 扩展 Cap |
| 桥设备 | 不支持 | 可选支持 |
| 配置空间 | 仅 ECAM | ECAM + IO Port 可选 |
| 资源冲突 | 无检测（空实现） | 位图引用计数 |
| AER 错误处理 | 不支持 | 可选支持 |
| 框架内存 | ~200B/设备 + 链表开销 | 128B/设备，无链表开销 |
| 设备结构大小 | ~200B | 128B |
| BDF 存储 | 32-bit | 16-bit |
| 驱动管理 | list_head 链表 | 静态数组 + 位图 |

---

## 12 移植指南

### 12.1 新平台适配步骤

1. **实现 `struct PciPlatOps`**：提供 MMU 映射、中断分配、MSI 地址等平台特定功能
2. **实现 `struct PciConfigOps`**：ECAM 或 IO Port 方式的配置空间读写
3. **预留 DMA 物理内存**：在设备树或启动参数中预留连续物理内存
4. **调用初始化序列**：`PciPlatRegister()` → `PciDmaPoolInit()` → `PciSubsystemInit()`
5. **注册设备驱动**：`PciRegisterDriver()`

### 12.2 从旧 API 迁移

1. 包含 `pcie_compat.h` 获得旧 API 的宏映射
2. 将 `struct pci_dev *` 改为 `struct PciDevice *`
3. 将 `dma_alloc_coherent()` 返回值从 `void *` 调整为通过 `PciDmaAddr` 获取三元组地址
4. 移除对 `proxybash_exec_lock` 和 `/run/pci_uniproton/` 的依赖
5. 在平台适配层中实现中断分配和 DMA 内存信息接口
