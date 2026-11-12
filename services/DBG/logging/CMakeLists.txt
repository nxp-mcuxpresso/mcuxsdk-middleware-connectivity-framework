# Copyright 2026 NXP
# SPDX-License-Identifier: BSD-3-Clause

if(CONFIG_MCUX_COMPONENT_middleware.wireless.framework.dbg.dynlog.producer)
    mcux_add_source(
        SOURCES common/fwk_dbg_log_ring.h
                producer/fwk_dbg_log.c
                producer/fwk_dbg_log.h
                producer/fwk_dbg_log_port.h
    )
    mcux_add_include(
        INCLUDES common
                 producer
    )
endif()

# Producer build settings (see producer/fwk_dbg_log.h): each macro is only
# defined when its option is set, otherwise the header default applies.
if(CONFIG_MCUX_COMPONENT_middleware.wireless.framework.dbg.dynlog.producer.trackbuf)
    mcux_add_macro(FWK_DBG_LOG_SECTION=\\\".trackbuf\\\")
endif()

if(CONFIG_MCUX_COMPONENT_middleware.wireless.framework.dbg.dynlog.producer.site_str)
    mcux_add_macro(FWK_DBG_LOG_SITE_STR=1)
endif()

if(NOT "${CONFIG_MCUX_COMPONENT_middleware.wireless.framework.dbg.dynlog.producer.fmt_section}" STREQUAL "")
    mcux_add_macro(
        FWK_DBG_LOG_FMT_SECTION=\\\"${CONFIG_MCUX_COMPONENT_middleware.wireless.framework.dbg.dynlog.producer.fmt_section}\\\"
    )
endif()

if(CONFIG_MCUX_COMPONENT_middleware.wireless.framework.dbg.dynlog.extractor)
    mcux_add_source(
        SOURCES common/fwk_dbg_log_ring.h
                extractor/fwk_dbg_log_extract.c
                extractor/fwk_dbg_log_extract.h
                extractor/fwk_dbg_log_extract_internal.h
    )
    mcux_add_include(
        INCLUDES common
                 extractor
    )
endif()
