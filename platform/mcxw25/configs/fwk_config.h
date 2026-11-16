/*
 * Copyright 2026 NXP
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef FWK_CONFIG_H_
#define FWK_CONFIG_H_

#include "fwk_platform_definitions.h"

/* On Zephyr, include the Zephyr-specific configuration overrides first so that
 * they take precedence over the default values defined below (each flag is
 * #ifndef-protected). This avoids duplicating the overrides in the Zephyr
 * repository. */
#ifdef __ZEPHYR__
#include "fwk_config_zephyr.h"
#endif /* __ZEPHYR__ */

/*********************************************************************
 *        General
 *********************************************************************/

/*
 * MCXW25 CM33 core has the DSP extension (__DSP_PRESENT), which allows the use of the NXP UltraFast EC P256
 * library. The flags may be set to 0 if this library is not required. It mainly makes sense for BLE point validation.
 */
#ifndef gSecLibUseDspExtension_d
#define gSecLibUseDspExtension_d 1
#endif /* gSecLibUseDspExtension_d */

/*********************************************************************
 *        SecLib / RNG
 *********************************************************************/

/*
 * Give the TRNG interrupt the default (non-LL) NVIC priority. The device system header defines
 * NVIC_DEFAULT_PRIORITY only when SUPPORT_MASTER_CONNECTION or SUPPORT_SLAVE_CONNECTION is defined (BLE builds).
 * Other builds keep the RNG_Interface.h default.
 */
#if !defined(gRngIsrPrio_c) && defined(NVIC_DEFAULT_PRIORITY)
#define gRngIsrPrio_c ((uint32_t)(NVIC_DEFAULT_PRIORITY) << (8U - (uint32_t)__NVIC_PRIO_BITS))
#endif /* gRngIsrPrio_c */

/*********************************************************************
 *        PLATFORM
 *********************************************************************/
/* Enable TimerManager support */
#ifndef gPlatformUseTimerManager_d
#define gPlatformUseTimerManager_d 1
#endif /* gPlatformUseTimerManager_d */

/* Route manufacturing data (BD address) accesses through the DevMgr service */
#if !defined(gPlatformUseDevMgr_d)
#define gPlatformUseDevMgr_d 1
#endif /* gPlatformUseDevMgr_d */

/*********************************************************************
 *        HW Parameters
 *********************************************************************/

#define gHwParamsProdDataMainFlashMode_c     0
#define gHwParamsProdDataMainFlash2IfrMode_c 1
#define gHwParamsProdDataIfrMode_c           2

/* MCXW25 does not colocate application factory data with the production data */
#ifndef gHwParamsAppFactoryDataExtension_d
#define gHwParamsAppFactoryDataExtension_d 0
#endif

#if (gHwParamsAppFactoryDataExtension_d != 0)
#error "MCXW25 does not support the application factory data extension (gHwParamsAppFactoryDataExtension_d)"
#endif

#ifndef gHwParamsAppFactoryDataPreserveOnHwParamUpdate_d
#define gHwParamsAppFactoryDataPreserveOnHwParamUpdate_d 0
#endif

/*
 * MCXW25 has no IFR area reserved for the production data, so the HW parameters are always stored in a
 * dedicated sector of the main flash. The linker script provides its address (PROD_DATA_BASE_ADDR).
 */
#ifndef gHwParamsProdDataPlacement_c
#define gHwParamsProdDataPlacement_c gHwParamsProdDataMainFlashMode_c
#endif

#if (gHwParamsProdDataPlacement_c != gHwParamsProdDataMainFlashMode_c)
#error "MCXW25 only supports the main flash placement of the HW parameters"
#endif

#define PROD_DATA_FLASH_ADDR (MAIN_FLASH_PROD_DATA_ADDR + PROD_DATA_OFFSET)
#define USER_DATA_SECTOR     PROD_DATA_FLASH_ADDR

#endif /* FWK_CONFIG_H_ */
