/* -------------------------------------------------------------------------- */
/*                           Copyright 2026 NXP                               */
/*                    SPDX-License-Identifier: BSD-3-Clause                   */
/* -------------------------------------------------------------------------- */

/*
 * Inline primitives used on the logging hot path.
 *
 * The OSA critical section and PLATFORM_GetTimeStamp() are real function calls
 * (the latter divides a 64-bit value), which would multiply the cost of a log
 * call. The defaults below compile to a few instructions. Each one can be
 * overridden by defining the macro before including fwk_dbg_log.h, for example
 * from the platform pre-include file.
 *
 *   FWK_DBG_LOG_ENTER_CRITICAL(state) / FWK_DBG_LOG_EXIT_CRITICAL(state)
 *       Mask / restore interrupts around the slot reservation. Must be
 *       nestable (the state keeps the previous mask) and very short.
 *   FWK_DBG_LOG_GET_TIMESTAMP()
 *       Cheap counter read. The unit is up to the platform; the host tool only
 *       prints it. The default (SysTick->VAL) is a 24-bit down counter that
 *       reloads at every tick and reads 0 while SysTick is stopped: it is not
 *       monotonic and only gives the time inside one tick. The record order
 *       comes from the sequence number. Override it with a free-running
 *       counter when an absolute time is needed.
 *   FWK_DBG_LOG_COMMIT_INC(cnt)
 *       Increment the 8-bit commit counter without losing an update when a
 *       log call from an ISR preempts it. Default: plain increment with
 *       interrupts masked. An exclusive load/store loop (LDREXB/STREXB) must
 *       not be used: when the log object is in memory shared between two
 *       cores (KW47 NBU), STREXB always reports failure, so the loop never
 *       ends. The masked increment is also correct on a single core.
 *   FWK_DBG_LOG_COMPILER_BARRIER()
 *       Compiler-only memory barrier (no instruction emitted).
 *
 * The device header is included only when at least one default is used, so a
 * port that overrides all of them (for example a library built outside the
 * SDK) does not need any SDK header.
 */

#ifndef FWK_DBG_LOG_PORT_H
#define FWK_DBG_LOG_PORT_H

#include <stdbool.h>
#include <stdint.h>

#if !defined(FWK_DBG_LOG_ENTER_CRITICAL) || !defined(FWK_DBG_LOG_EXIT_CRITICAL) || \
    !defined(FWK_DBG_LOG_GET_TIMESTAMP) || !defined(FWK_DBG_LOG_COMPILER_BARRIER)
#include "fsl_device_registers.h"
#endif

#ifndef FWK_DBG_LOG_COMPILER_BARRIER
#define FWK_DBG_LOG_COMPILER_BARRIER() __COMPILER_BARRIER()
#endif

#ifndef FWK_DBG_LOG_ENTER_CRITICAL
#define FWK_DBG_LOG_ENTER_CRITICAL(state) \
    do                                    \
    {                                     \
        (state) = __get_PRIMASK();        \
        __disable_irq();                  \
    } while (false)
#endif

#ifndef FWK_DBG_LOG_EXIT_CRITICAL
#define FWK_DBG_LOG_EXIT_CRITICAL(state) __set_PRIMASK(state)
#endif

#ifndef FWK_DBG_LOG_GET_TIMESTAMP
/* Raw SysTick down counter: one load, no divide. Not monotonic (see above). */
#define FWK_DBG_LOG_GET_TIMESTAMP() ((uint32_t)SysTick->VAL)
#endif

#ifndef FWK_DBG_LOG_COMMIT_INC
/* Read-modify-write of cnt with interrupts masked (6 instructions, no loop).
 * The compiler barrier keeps the header store, written just before, ahead of
 * the counter store. */
#define FWK_DBG_LOG_COMMIT_INC(cnt)                 \
    do                                              \
    {                                               \
        uint32_t fwk_dbg_log_s_;                    \
        FWK_DBG_LOG_COMPILER_BARRIER();             \
        FWK_DBG_LOG_ENTER_CRITICAL(fwk_dbg_log_s_); \
        (cnt) = (uint8_t)((cnt) + 1u);              \
        FWK_DBG_LOG_EXIT_CRITICAL(fwk_dbg_log_s_);  \
    } while (false)
#endif

/* Forced inlining of the reserve / commit helpers. With several writers sharing
 * them, a size-optimized build (iccarm -Ohz) turns "static inline" into a real
 * call, which adds a call and a stack frame to every log call and to the
 * critical section. */
#if defined(__ICCARM__)
#define FWK_DBG_LOG_INLINE _Pragma("inline=forced") static inline
#elif defined(__GNUC__) || defined(__clang__)
#define FWK_DBG_LOG_INLINE static inline __attribute__((always_inline))
#else
#define FWK_DBG_LOG_INLINE static inline
#endif

/* Branch hint. iccarm has no __builtin_expect: left undeclared it becomes an
 * implicit function call and a real BL would be emitted inside the critical
 * section. */
#if defined(__GNUC__) || defined(__clang__)
#define FWK_DBG_LOG_UNLIKELY(x) __builtin_expect(!!(x), 0)
#else
#define FWK_DBG_LOG_UNLIKELY(x) (x)
#endif

#endif /* FWK_DBG_LOG_PORT_H */
