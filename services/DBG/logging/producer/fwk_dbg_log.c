/* -------------------------------------------------------------------------- */
/*                           Copyright 2026 NXP                               */
/*                    SPDX-License-Identifier: BSD-3-Clause                   */
/* -------------------------------------------------------------------------- */

/*
 * Dynamic log producer. See fwk_dbg_log_ring.h for the record layout.
 *
 * A log call has two steps:
 *   1. reserve: a short critical section takes the slot and the sequence
 *      number (inc) and advances the cursor (wpos);
 *   2. fill and commit: the payload is written outside the lock, then the
 *      header (which holds the checksum) is written LAST, then cmt is
 *      incremented with interrupts masked (FWK_DBG_LOG_COMMIT_INC).
 * A reader that sees cmt == inc around a read of wpos knows that every record
 * below wpos is complete. A record torn by an overwrite or an interruption
 * fails its checksum and is skipped by the host parser.
 *
 * The same code serves a producer and an extractor on one core or on two
 * cores sharing the log memory.
 */

#include <stdint.h>

#include "fwk_dbg_log.h"
#include "fwk_dbg_log_port.h"

/* -------------------------------------------------------------------------- */
/*                               Private macros                               */
/* -------------------------------------------------------------------------- */

#define FWK_DBG_LOG_MASK (FWK_DBG_LOG_BUF_WORDS - 1u)

/* Rotate right by a constant. With a constant count the compiler folds it into
 * the operand of the next ADD (ADD Rd, Rn, Rm, ROR #r): no extra instruction. */
#define FWK_DBG_LOG_ROR(x, r) (((x) >> ((r)&31u)) | ((x) << ((32u - (r)) & 31u)))

/* -------------------------------------------------------------------------- */
/*                              Private memory                                */
/* -------------------------------------------------------------------------- */

#ifndef FWK_DBG_LOG_PTR_INIT
/* Header and ring in one object: in section FWK_DBG_LOG_SECTION when it is
 * defined (for example ".trackbuf"), else a plain .bss object. */
#if defined(FWK_DBG_LOG_SECTION)
static FwkDbgLog_t s_log FWK_DBG_LOG_SECTION_ATTR_(FWK_DBG_LOG_SECTION);
#else
static FwkDbgLog_t s_log;
#endif /* FWK_DBG_LOG_SECTION */
#define FWK_DBG_LOG_PTR_INIT (&s_log)
#endif /* FWK_DBG_LOG_PTR_INIT */

/* The writers load this pointer before the critical section: going through it
 * keeps the interrupts-masked part as short as with a separate descriptor
 * (iccarm -Oh listing estimate: 18 cycles, 20 with a direct object access).
 * volatile: the pointer is never written after its initializer, so without it
 * the compiler could replace the load by the object address (the 20 cycle
 * form). With it every writer does exactly one load, as before. */
static FwkDbgLog_t *volatile s_log_p = FWK_DBG_LOG_PTR_INIT;

/* -------------------------------------------------------------------------- */
/*                              Private functions                             */
/* -------------------------------------------------------------------------- */

/*
 * Take a slot of reclen words and the next sequence number.
 *
 * inc is allocated here, inside the lock: a read-modify-write outside it would
 * let a thread and an ISR commit the same inc, which breaks record ordering.
 *
 * inc is stored BEFORE wpos. The extractor treats the ring below wpos as complete
 * only when cmt == inc, so it must never see a new wpos with the old inc. The
 * two fields are plain members, so the compiler is told to keep the order
 * (IAR at -Oh swaps them otherwise). FWK_DBG_LOG_COMPILER_BARRIER() is an empty
 * asm with a memory clobber, not a DMB, so it costs no instruction.
 *
 * Returns the ring offset of the slot; *start is its absolute position, which
 * goes into the checksum.
 */
FWK_DBG_LOG_INLINE uint32_t FwkDbgLog_Reserve(FwkDbgLog_t *log, uint32_t reclen, uint8_t *inc, uint32_t *start)
{
    uint32_t state;
    uint32_t wpos;
    uint32_t off;
    uint8_t  i;

    FWK_DBG_LOG_ENTER_CRITICAL(state);

    wpos = log->wpos;
    off  = wpos & FWK_DBG_LOG_MASK;
    if (FWK_DBG_LOG_UNLIKELY((off + reclen) > FWK_DBG_LOG_BUF_WORDS))
    {
        /* The record would straddle the end: pad to the next ring boundary.
         * For a power of two N, ((wpos / N) + 1) * N == (wpos | (N - 1)) + 1.
         * The padding words (fewer than one record, at most once per lap) are
         * cleared so that every slot is rewritten on every lap: a stale header
         * found by the host is then exactly one lap old and fails the checksum.
         * Clearing here, on the rare path, keeps the common path shorter than
         * deferring it after the lock (iccarm -Oh listing estimate for Add2:
         * 66 vs 69 cycles). */
        while (off < FWK_DBG_LOG_BUF_WORDS)
        {
            log->buf[off] = 0u;
            off++;
        }
        wpos = (wpos | FWK_DBG_LOG_MASK) + 1u;
        off  = 0u;
    }
    i        = log->inc;
    log->inc = (uint8_t)(i + 1u);
    FWK_DBG_LOG_COMPILER_BARRIER();
    log->wpos = wpos + reclen;

    FWK_DBG_LOG_EXIT_CRITICAL(state);

    *inc   = i;
    *start = wpos;
    return off;
}

/*
 * Fold the checksum sum with the record position, write the header last, then
 * count the record as committed. The header holds the checksum, so a record is
 * valid only once its last word is stored.
 * The increment is a short read-modify-write with interrupts masked, so a log
 * call from an ISR cannot make it lose an update. An exclusive load/store loop
 * (SDK_ATOMIC_LOCAL_ADD) is not used: on memory shared between two cores
 * (KW47 NBU) STREXB always reports failure and the loop never ends. The masked
 * increment is also correct, at the same cost, on a single core.
 */
FWK_DBG_LOG_INLINE void FwkDbgLog_Commit(
    FwkDbgLog_t *log, uint32_t *p, uint32_t n, uint8_t inc, uint32_t sum, uint32_t start)
{
    uint32_t x  = sum ^ start;
    uint32_t cs = (x ^ (x >> 16)) & 0xFFFFu;

    p[0] = ((uint32_t)FWK_DBG_LOG_MAGIC << 28) | (cs << 12) | ((n & 0xFu) << 8) | (uint32_t)inc;
    FWK_DBG_LOG_COMMIT_INC(log->cmt);
}

/* -------------------------------------------------------------------------- */
/*                              Public functions                              */
/* -------------------------------------------------------------------------- */

void FwkDbgLog_Init(void)
{
    FwkDbgLog_t *log = s_log_p;
    uint32_t     i;

    /* Every field is written: the result does not depend on how the startup
     * code handles the section (for example .trackbuf, not zeroed at boot). */
    for (i = 0u; i < FWK_DBG_LOG_BUF_WORDS; i++)
    {
        log->buf[i] = 0u;
    }
    log->wpos      = 0u;
    log->buf_words = (uint16_t)FWK_DBG_LOG_BUF_WORDS;
    log->mask      = (uint16_t)FWK_DBG_LOG_MASK;
    log->inc       = 0u;
    log->cmt       = 0u;
    log->reserved  = 0u;
}

FwkDbgLog_t *FwkDbgLog_GetLog(void)
{
    return s_log_p;
}

/*
 * One writer per argument count, each with its checksum sum fully unrolled:
 * word k is rotated by 3 * k (a compile time constant), so every term costs a
 * single ADD with a shifted operand. A new writer with one more argument adds
 * one more term, ROR(a<k>, 3 * (k + 2)); the existing writers do not change.
 */
void FwkDbgLog_Add0(const char *fmt)
{
    FwkDbgLog_t *log = s_log_p;
    uint8_t      inc;
    uint32_t     start;
    uint32_t    *p = &log->buf[FwkDbgLog_Reserve(log, 3u, &inc, &start)];
    uint32_t     t = FWK_DBG_LOG_GET_TIMESTAMP();
    uint32_t     f = (uint32_t)(uintptr_t)fmt;

    p[1] = t;
    p[2] = f;
    FwkDbgLog_Commit(log, p, 0u, inc, t + FWK_DBG_LOG_ROR(f, 3u), start);
}

void FwkDbgLog_Add1(const char *fmt, uint32_t a0)
{
    FwkDbgLog_t *log = s_log_p;
    uint8_t      inc;
    uint32_t     start;
    uint32_t    *p = &log->buf[FwkDbgLog_Reserve(log, 4u, &inc, &start)];
    uint32_t     t = FWK_DBG_LOG_GET_TIMESTAMP();
    uint32_t     f = (uint32_t)(uintptr_t)fmt;

    p[1] = t;
    p[2] = f;
    p[3] = a0;
    FwkDbgLog_Commit(log, p, 1u, inc, t + FWK_DBG_LOG_ROR(f, 3u) + FWK_DBG_LOG_ROR(a0, 6u), start);
}

void FwkDbgLog_Add2(const char *fmt, uint32_t a0, uint32_t a1)
{
    FwkDbgLog_t *log = s_log_p;
    uint8_t      inc;
    uint32_t     start;
    uint32_t    *p = &log->buf[FwkDbgLog_Reserve(log, 5u, &inc, &start)];
    uint32_t     t = FWK_DBG_LOG_GET_TIMESTAMP();
    uint32_t     f = (uint32_t)(uintptr_t)fmt;

    p[1] = t;
    p[2] = f;
    p[3] = a0;
    p[4] = a1;
    FwkDbgLog_Commit(log, p, 2u, inc, t + FWK_DBG_LOG_ROR(f, 3u) + FWK_DBG_LOG_ROR(a0, 6u) + FWK_DBG_LOG_ROR(a1, 9u),
                     start);
}

void FwkDbgLog_Add3(const char *fmt, uint32_t a0, uint32_t a1, uint32_t a2)
{
    FwkDbgLog_t *log = s_log_p;
    uint8_t      inc;
    uint32_t     start;
    uint32_t    *p = &log->buf[FwkDbgLog_Reserve(log, 6u, &inc, &start)];
    uint32_t     t = FWK_DBG_LOG_GET_TIMESTAMP();
    uint32_t     f = (uint32_t)(uintptr_t)fmt;

    p[1] = t;
    p[2] = f;
    p[3] = a0;
    p[4] = a1;
    p[5] = a2;
    FwkDbgLog_Commit(
        log, p, 3u, inc,
        t + FWK_DBG_LOG_ROR(f, 3u) + FWK_DBG_LOG_ROR(a0, 6u) + FWK_DBG_LOG_ROR(a1, 9u) + FWK_DBG_LOG_ROR(a2, 12u),
        start);
}

void FwkDbgLog_Add4(const char *fmt, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)
{
    FwkDbgLog_t *log = s_log_p;
    uint8_t      inc;
    uint32_t     start;
    uint32_t    *p = &log->buf[FwkDbgLog_Reserve(log, 7u, &inc, &start)];
    uint32_t     t = FWK_DBG_LOG_GET_TIMESTAMP();
    uint32_t     f = (uint32_t)(uintptr_t)fmt;

    p[1] = t;
    p[2] = f;
    p[3] = a0;
    p[4] = a1;
    p[5] = a2;
    p[6] = a3;
    FwkDbgLog_Commit(log, p, 4u, inc,
                     t + FWK_DBG_LOG_ROR(f, 3u) + FWK_DBG_LOG_ROR(a0, 6u) + FWK_DBG_LOG_ROR(a1, 9u) +
                         FWK_DBG_LOG_ROR(a2, 12u) + FWK_DBG_LOG_ROR(a3, 15u),
                     start);
}

void FwkDbgLog_Add5(const char *fmt, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    FwkDbgLog_t *log = s_log_p;
    uint8_t      inc;
    uint32_t     start;
    uint32_t    *p = &log->buf[FwkDbgLog_Reserve(log, 8u, &inc, &start)];
    uint32_t     t = FWK_DBG_LOG_GET_TIMESTAMP();
    uint32_t     f = (uint32_t)(uintptr_t)fmt;

    p[1] = t;
    p[2] = f;
    p[3] = a0;
    p[4] = a1;
    p[5] = a2;
    p[6] = a3;
    p[7] = a4;
    FwkDbgLog_Commit(log, p, 5u, inc,
                     t + FWK_DBG_LOG_ROR(f, 3u) + FWK_DBG_LOG_ROR(a0, 6u) + FWK_DBG_LOG_ROR(a1, 9u) +
                         FWK_DBG_LOG_ROR(a2, 12u) + FWK_DBG_LOG_ROR(a3, 15u) + FWK_DBG_LOG_ROR(a4, 18u),
                     start);
}

void FwkDbgLog_Add6(const char *fmt, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5)
{
    FwkDbgLog_t *log = s_log_p;
    uint8_t      inc;
    uint32_t     start;
    uint32_t    *p = &log->buf[FwkDbgLog_Reserve(log, 9u, &inc, &start)];
    uint32_t     t = FWK_DBG_LOG_GET_TIMESTAMP();
    uint32_t     f = (uint32_t)(uintptr_t)fmt;

    p[1] = t;
    p[2] = f;
    p[3] = a0;
    p[4] = a1;
    p[5] = a2;
    p[6] = a3;
    p[7] = a4;
    p[8] = a5;
    FwkDbgLog_Commit(log, p, 6u, inc,
                     t + FWK_DBG_LOG_ROR(f, 3u) + FWK_DBG_LOG_ROR(a0, 6u) + FWK_DBG_LOG_ROR(a1, 9u) +
                         FWK_DBG_LOG_ROR(a2, 12u) + FWK_DBG_LOG_ROR(a3, 15u) + FWK_DBG_LOG_ROR(a4, 18u) +
                         FWK_DBG_LOG_ROR(a5, 21u),
                     start);
}
