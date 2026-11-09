/* -------------------------------------------------------------------------- */
/*                      Copyright 2026 NXP                                    */
/*                    SPDX-License-Identifier: BSD-3-Clause                   */
/* -------------------------------------------------------------------------- */

/* -------------------------------------------------------------------------- */
/*                                  Includes                                  */
/* -------------------------------------------------------------------------- */
#include "fwk_platform_lcl.h"
#include "mcmgr.h"

/* -------------------------------------------------------------------------- */
/*                              Public functions                              */
/* -------------------------------------------------------------------------- */
void PLATFORM_TriggerAttackDetectionEvent(uint16_t eventData)
{
    mcmgr_status_t status = MCMGR_TriggerEvent(kMCMGR_Core0, kMCMGR_RemoteApplicationEvent1, eventData);
    (void)status;
}
