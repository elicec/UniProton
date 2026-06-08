# src/drivers/pcie/CMakeLists.txt
# PCIe 子系统构建脚本

if (NOT ${CONFIG_OS_OPTION_PCIE})
    return()
endif()

# 子模块
add_library_ex(pcie_config.c)
add_library_ex(pcie_core.c)
add_library_ex(pcie_irq.c)
add_library_ex(pcie_dma.c)
add_library_ex(pcie_cap.c)
add_library_ex(pcie_resource.c)

# 旧 API 兼容层
add_library_ex(pcie.c)

# C6678 平台适配层
if (${CONFIG_PCIE_PLAT_C6678})
    add_library_ex(pcie_plat_c6678.c)
endif()

if (${CONFIG_PCIE_SUPPORT_BRIDGE})
    add_library_ex(pcie_bridge.c)
endif()