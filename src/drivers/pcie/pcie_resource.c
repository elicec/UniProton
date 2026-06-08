/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd. All rights reserved.
 *
 * UniProton is licensed under Mulan PSL v2.
 * Description: PCIe 资源管理实现
 *
 * 低内存优化：使用位图替代 resource tree
 */

#include "pcie.h"
#include "pcie_core.h"
#include "pcie_resource.h"

/* BAR 资源占用记录（每设备 6 个 BAR，每 BAR 1 bit） */
struct PciResMap {
    uint8_t bar_owned;
    uint8_t bar_mapped;
};

static struct PciResMap g_res_map[CONFIG_PCIE_MAX_DEVICES];

int PciRequestRegions(struct PciDevice *dev, uint8_t bar_mask)
{
    int idx;

    if (dev == NULL) return -1;

    idx = dev->pool_idx;
    if (idx < 0 || idx >= CONFIG_PCIE_MAX_DEVICES) return -1;

    /* 检查冲突 */
    if (g_res_map[idx].bar_owned & bar_mask) {
        PCIE_ERR("BAR conflict: owned=0x%x, request=0x%x",
            g_res_map[idx].bar_owned, bar_mask);
        return -1;
    }

    g_res_map[idx].bar_owned |= bar_mask;
    return 0;
}

void PciReleaseRegions(struct PciDevice *dev)
{
    int idx;

    if (dev == NULL) return;

    idx = dev->pool_idx;
    if (idx < 0 || idx >= CONFIG_PCIE_MAX_DEVICES) return;

    g_res_map[idx].bar_owned = 0;
    g_res_map[idx].bar_mapped = 0;
}

bool PciBarIsOwned(struct PciDevice *dev, uint8_t bar)
{
    int idx;

    if (dev == NULL || bar >= 6) return false;

    idx = dev->pool_idx;
    if (idx < 0 || idx >= CONFIG_PCIE_MAX_DEVICES) return false;

    return (g_res_map[idx].bar_owned & (1 << bar)) != 0;
}