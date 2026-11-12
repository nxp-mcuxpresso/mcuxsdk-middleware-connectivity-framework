/*
 * Copyright 2026 NXP
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef FWK_CONFIG_ZEPHYR_H_
#define FWK_CONFIG_ZEPHYR_H_

/*
 * Zephyr-specific framework configuration overrides.
 *
 * This file is included at the top of fwk_config.h under an #ifdef __ZEPHYR__
 * guard, so it is compiled only for Zephyr builds. Because every flag in
 * fwk_config.h is #ifndef-protected, any value defined here takes precedence
 * over the default MCUXpresso SDK value.
 */

/* On Zephyr the Timer Manager is not used; Zephyr provides its own timer services */
#ifndef gPlatformUseTimerManager_d
#define gPlatformUseTimerManager_d 0
#endif /* gPlatformUseTimerManager_d */

#endif /* FWK_CONFIG_ZEPHYR_H_ */
