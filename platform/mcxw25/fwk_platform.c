/*
 * Copyright 2026 NXP
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

/* -------------------------------------------------------------------------- */
/*                                  Includes                                  */
/* -------------------------------------------------------------------------- */
#include "fsl_common.h"
#include "fwk_config.h"
#include "fwk_platform.h"
#include "fwk_platform_ics.h"
#include "fwk_platform_rng.h"
#include "fwk_platform_crypto.h"

#ifdef TIMER_PORT_TYPE_CTIMER
#include "fsl_ctimer.h"
#endif /* TIMER_PORT_TYPE_CTIMER */

#if defined(gPlatformUseTimerManager_d) && (gPlatformUseTimerManager_d > 0)
#include "fsl_component_timer_manager.h"
#endif /* gPlatformUseTimerManager_d */

/* -------------------------------------------------------------------------- */
/*                                 Definitions                                */
/* -------------------------------------------------------------------------- */
#ifdef TIMER_PORT_TYPE_CTIMER
#ifndef SOC_CTIMER_INSTANCE
#define SOC_CTIMER_INSTANCE 0U
#define SOC_CTIMER_BASE     CTIMER0
#define SOC_CTIMER_CLOCK    kCLOCK_Ctimer0
#endif /* SOC_CTIMER_INSTANCE */

/* CTIMER timer counter is 32-bit wide */
#define PLATFORM_CTIMER_MAX_COUNT (0xFFFFFFFFU)
#endif /* TIMER_PORT_TYPE_CTIMER */

/* -------------------------------------------------------------------------- */
/*                              Public variables                              */
/* -------------------------------------------------------------------------- */

/* Application callback used to report errors returned by platform functions. */
PLATFORM_ErrorCallback_t pfPlatformErrorCallback = NULL;

/* -------------------------------------------------------------------------- */
/*                              Public functions                              */
/* -------------------------------------------------------------------------- */

int PLATFORM_InitTimerManager(void)
{
#if defined(gPlatformUseTimerManager_d) && (gPlatformUseTimerManager_d > 0)
#ifndef TIMER_PORT_TYPE_CTIMER
#error "MCXW25 platform only supports the CTIMER timer manager adapter"
#endif /* TIMER_PORT_TYPE_CTIMER */
    static bool    timer_manager_initialized = false;
    timer_config_t timerConfig               = {0};
    timer_status_t status                    = kStatus_TimerSuccess;

    if (!timer_manager_initialized)
    {
        /* The CTIMER functional clock source is selected by the board (MRCC CTIMERx_CLKSEL) */
        timerConfig.instance              = SOC_CTIMER_INSTANCE;
        timerConfig.srcClock_Hz           = CLOCK_GetIpFreq(SOC_CTIMER_CLOCK);
        timerConfig.clockSrcSelect        = 0U;
        timerConfig.hardwareTimerAlwaysOn = true;

        status = TM_Init(&timerConfig);
        assert(status == kStatus_TimerSuccess);
        (void)status;
        timer_manager_initialized = true;
    }
#endif /* gPlatformUseTimerManager_d */
    return 0;
}

uint64_t PLATFORM_GetTimeStamp(void)
{
#ifdef TIMER_PORT_TYPE_CTIMER
    return COUNT_TO_USEC(CTIMER_GetTimerCountValue(SOC_CTIMER_BASE), CLOCK_GetIpFreq(SOC_CTIMER_CLOCK));
#else
    /* No timestamp source available without the CTIMER adapter */
    return 0U;
#endif /* TIMER_PORT_TYPE_CTIMER */
}

uint64_t PLATFORM_GetMaxTimeStamp(void)
{
#ifdef TIMER_PORT_TYPE_CTIMER
    return COUNT_TO_USEC(PLATFORM_CTIMER_MAX_COUNT, CLOCK_GetIpFreq(SOC_CTIMER_CLOCK));
#else
    return 0U;
#endif /* TIMER_PORT_TYPE_CTIMER */
}

uint64_t PLATFORM_GetTimeStampDeltaUs(uint64_t timestamp0, uint64_t timestamp1)
{
    uint64_t duration_us;

    if (timestamp1 >= timestamp0)
    {
        duration_us = timestamp1 - timestamp0;
    }
    else
    {
        /* Counter wrapped: PLATFORM_GetMaxTimeStamp() is the last valid counter value */
        duration_us = PLATFORM_GetMaxTimeStamp() - timestamp0 + timestamp1 + 1U;
    }

    return duration_us;
}

void PLATFORM_Delay(uint64_t delayUs)
{
    SDK_DelayAtLeastUs((uint32_t)delayUs, SystemCoreClock);
}

void PLATFORM_GetMCUUid(uint8_t *aOutUid16B, uint8_t *pOutLen)
{
    assert(aOutUid16B != NULL);
    assert(pOutLen != NULL);

    /* TODO MCSE-2008: read the device UUID from the IFR once the K4 flash API for it is identified.
     * Report an empty UID meanwhile so callers do not consume uninitialized data. */
    (void)aOutUid16B;
    *pOutLen = 0U;
}

void PLATFORM_ResetCpu(void)
{
    NVIC_SystemReset();
}

int PLATFORM_SendRngSeed(uint8_t *seed, uint16_t seed_size)
{
    /* Single core platform: no remote core to send the seed to */
    (void)seed;
    (void)seed_size;
    return 1;
}

int PLATFORM_RequestRngSeed(void)
{
    /* Single core platform: no remote core to request the seed from */
    return 1;
}

void PLATFORM_RemoteActiveReq(void)
{
    /* Single core platform: nothing to do */
}

void PLATFORM_RemoteActiveRel(void)
{
    /* Single core platform: nothing to do */
}

void PLATFORM_RegisterNbuTemperatureRequestEventCb(nbu_temp_req_event_callback_t cb)
{
    /* Single core platform: no NBU temperature request */
    (void)cb;
}

int PLATFORM_InitCrypto(void)
{
    /* Software crypto only: no hardware accelerator to initialize */
    return 0;
}

int PLATFORM_TerminateCrypto(void)
{
    /* Software crypto only: no hardware accelerator to terminate */
    return 0;
}

int PLATFORM_ReinitCrypto(void)
{
    /* Software crypto only: no hardware accelerator to reinitialize */
    return 0;
}

int PLATFORM_ResetCrypto(void)
{
    return PLATFORM_ReinitCrypto();
}

void PLATFORM_RegisterErrorCallback(PLATFORM_ErrorCallback_t cb)
{
    pfPlatformErrorCallback = cb;
}

void PLATFORM_GetResetCause(PLATFORM_ResetStatus_t *reset_status)
{
    if (reset_status != NULL)
    {
        /* Low power wakeup detection is not supported yet on this platform,
         * so every reset is reported as a regular device reset. */
        *reset_status = PLATFORM_DeviceReset;
    }
}
