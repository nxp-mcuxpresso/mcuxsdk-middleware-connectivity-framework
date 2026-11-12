/*
 * Copyright 2026 NXP
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef FWK_PLAT_DEFS_H_
#define FWK_PLAT_DEFS_H_

#include "fsl_device_registers.h"

#define FWK_MCXW25_FAMILIES 1

/*
 * Internal Flash geometry characteristics.
 */
#define PLATFORM_INTFLASH_SECTOR_SIZE FSL_FEATURE_FLASH_PFLASH_SECTOR_SIZE
#define PLATFORM_INTFLASH_TOTAL_SIZE  FSL_FEATURE_FLASH_PFLASH_BLOCK_SIZE

#define gPlatformRamStartAddress_c   (0x20000000U)
#define gPlatformRamEndAddress_c     (0x2001FFFFU)
#define gPlatformFlashStartAddress_c (0x0U)
#define gPlatformFlashEndAddress_c   (FSL_FEATURE_FLASH_PFLASH_BLOCK_SIZE - 1U)

/*********************************************************************
 *        Service definitions
 *********************************************************************/

/* Map the RNG TRNG IRQ handler to the TRNG0 IRQ handler */
#define RNG_TrngIrqHandler TRNG0_IRQHandler

#endif /* FWK_PLAT_DEFS_H_ */
