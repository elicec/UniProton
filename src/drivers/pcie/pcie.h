/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: PCIe 子系统总头文件 - 包含所有子模块接口
 */

#ifndef _PCIE_H_
#define _PCIE_H_

#include "prt_typedef.h"
#include "pcie_config.h"
#include "pcie_core.h"
#include "pcie_irq.h"
#include "pcie_dma.h"
#include "pcie_cap.h"
#include "pcie_resource.h"
#include "pcie_plat.h"
#include "pcie_compat.h"

/* 调试日志 */
#ifdef CONFIG_PCIE_DEBUG
#define PCIE_DBG(fmt, ...)  printf("[PCIE] " fmt "\n", ##__VA_ARGS__)
#else
#define PCIE_DBG(fmt, ...)
#endif

#define PCIE_INFO(fmt, ...)  printf("[PCIE] " fmt "\n", ##__VA_ARGS__)
#define PCIE_ERR(fmt, ...)   printf("[PCIE] ERR: " fmt "\n", ##__VA_ARGS__)

#endif /* _PCIE_H_ */