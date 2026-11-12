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
 *        PLATFORM
 *********************************************************************/
/* Enable TimerManager support */
#ifndef gPlatformUseTimerManager_d
#define gPlatformUseTimerManager_d 1
#endif /* gPlatformUseTimerManager_d */

#endif /* FWK_CONFIG_H_ */
