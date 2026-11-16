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
 *        HW parameters (production data) settings
 *********************************************************************/

/*
 * The production data sector is placed by the linker script in the last sector
 * of flash bank 0, which exports its start address as PROD_DATA_BASE_ADDR.
 */
#define APP_FACTORY_DATA_MAX_LEN 0x800U
#define PROD_DATA_LEN            0x80U

#define PROD_DATA_OFFSET        0U
#define APP_FACTORY_DATA_OFFSET (PROD_DATA_OFFSET + PROD_DATA_LEN)

#if defined(__CC_ARM) || defined(__ARMCC_VERSION)
extern uint32_t Image$$PROD_DATA_REGION$$Base;
#define PROD_DATA_BASE_ADDR &Image$$PROD_DATA_REGION$$Base
#else
extern uint32_t PROD_DATA_BASE_ADDR[];
#endif /* defined(__CC_ARM) */

#define MAIN_FLASH_PROD_DATA_ADDR ((uint32_t)PROD_DATA_BASE_ADDR)

/*********************************************************************
 *        Service definitions
 *********************************************************************/

/* Map the RNG TRNG IRQ handler to the TRNG0 IRQ handler */
#define RNG_TrngIrqHandler TRNG0_IRQHandler

#endif /* FWK_PLAT_DEFS_H_ */
