/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: PCIe 资源管理接口
 */

#ifndef _PCIE_RESOURCE_H_
#define _PCIE_RESOURCE_H_

#include "prt_typedef.h"
#include "pcie_core.h"

int  PciRequestRegions(struct PciDevice *dev, uint8_t bar_mask);
void PciReleaseRegions(struct PciDevice *dev);
bool PciBarIsOwned(struct PciDevice *dev, uint8_t bar);

#endif /* _PCIE_RESOURCE_H_ */