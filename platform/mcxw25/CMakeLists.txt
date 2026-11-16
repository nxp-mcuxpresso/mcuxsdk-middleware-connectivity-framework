# Copyright 2026 NXP
# SPDX-License-Identifier: BSD-3-Clause

if(CONFIG_MCUX_COMPONENT_middleware.wireless.framework.platform.mcxw25)

    mcux_set_list(MCXW25_FAMILY "MCXW257 MCXW256")

    mcux_add_source(
        SOURCES
        configs/fwk_config.h
        fwk_platform_definitions.h
        fwk_platform.c
        ../include/fwk_platform_rng.h
        ../include/fwk_platform_crypto.h
        ../wireless_mcu/fwk_platform.h
        ../wireless_mcu/fwk_platform_ics.h
        DEVICE_IDS ${MCXW25_FAMILY}
        CORE_IDS "cm33_core0"
    )

    # fwk_config_zephyr.h is only relevant to the Zephyr build (hal_nxp). Zephyr
    # emits CONFIG_ZEPHYR_HAL_NXP_MODULE=y when building the hal_nxp module, so
    # this file is not recorded in the MCUXSDK package.
    if(CONFIG_ZEPHYR_HAL_NXP_MODULE)
        mcux_add_source(SOURCES
            configs/fwk_config_zephyr.h
            DEVICE_IDS ${MCXW25_FAMILY}
            CORE_IDS "cm33_core0"
        )
    endif()

    mcux_add_include(INCLUDES
        .
        ../include
        ../wireless_mcu
        configs
        DEVICE_IDS ${MCXW25_FAMILY}
        CORE_IDS "cm33_core0"
    )

    if(CONFIG_MCUX_COMPONENT_middleware.wireless.framework.platform.ble)
        mcux_add_source(
            SOURCES
            ../wireless_mcu/fwk_platform_ble.h
            fwk_platform_ble.c
            DEVICE_IDS ${MCXW25_FAMILY}
            CORE_IDS "cm33_core0"
        )
    endif()

    if(CONFIG_MCUX_COMPONENT_middleware.wireless.framework.devmgr)
        mcux_add_source(
            SOURCES
            fwk_platform_devmgr.c
            ../include/fwk_platform_devmgr.h
            DEVICE_IDS ${MCXW25_FAMILY}
            CORE_IDS "cm33_core0"
        )
    endif()

    if(CONFIG_MCUX_COMPONENT_middleware.wireless.framework.platform.sensors)
        mcux_add_source(SOURCES
            fwk_platform_sensors.c
            ../wireless_mcu/fwk_platform_sensors.h
            DEVICE_IDS ${MCXW25_FAMILY}
            CORE_IDS "cm33_core0"
        )
    endif()
endif()
