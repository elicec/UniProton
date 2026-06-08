# src/drivers/e1000e/CMakeLists.txt
# Intel 82574L PCIe 千兆网卡驱动

if (NOT ${CONFIG_OS_OPTION_E1000E})
    return()
endif()

add_library_ex(e1000e.c)
add_library_ex(e1000e_rxtx.c)