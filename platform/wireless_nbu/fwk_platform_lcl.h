/* -------------------------------------------------------------------------- */
/*                      Copyright 2026 NXP                                    */
/*                    SPDX-License-Identifier: BSD-3-Clause                   */
/* -------------------------------------------------------------------------- */

#ifndef _FWK_PLATFORM_LCL_H_
#define _FWK_PLATFORM_LCL_H_

/* -------------------------------------------------------------------------- */
/*                                  Includes                                  */
/* -------------------------------------------------------------------------- */
#include <stdint.h>

#if defined(__cplusplus)
extern "C" {
#endif /* __cplusplus */

/*!
 * \brief Trigger the HADM attack detection algorithm on the application core.
 *
 * \details Sends an inter-core event to the application core (Core0) to request
 *          execution of the attack detection algorithm. This abstracts the
 *          underlying inter-core mechanism (MCMGR) from the controller layer.
 *
 * \param[in] eventData  16-bit payload forwarded with the inter-core event.
 */
void PLATFORM_TriggerAttackDetectionEvent(uint16_t eventData);

#if defined(__cplusplus)
}
#endif /* __cplusplus */

#endif /* _FWK_PLATFORM_LCL_H_ */