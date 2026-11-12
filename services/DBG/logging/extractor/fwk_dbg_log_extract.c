/* -------------------------------------------------------------------------- */
/*                           Copyright 2026 NXP                               */
/*                    SPDX-License-Identifier: BSD-3-Clause                   */
/* -------------------------------------------------------------------------- */

/*
 * Dynamic log extractor (see fwk_dbg_log_extract.h).
 *
 * Poll (IDLE hook, never logs):
 *   1. read cmt, inc, wpos, inc (this order)
 *   2. copy raw words [safe .. wpos) (bounded by the staging size) to a frame
 *   3. read wpos again (w_after): the host drops words < w_after - N, which
 *      the producer may have overwritten while they were copied
 *   4. hand the frame to the send callback registered at init
 *
 * safe only moves past a record when the poll was quiescent (cmt == inc,
 * read twice around wpos): then every record below wpos is committed. The
 * producer stores inc before wpos, so a wpos that covers a new record always
 * comes with an inc that differs from cmt. When not quiescent the frame is
 * still sent and the next one restarts from the same safe point; the host
 * drops the duplicate words by absolute position.
 *
 * The same logic holds when the producer runs on this core: a producer that
 * preempts the poll, or a producer thread preempted between reserve and
 * commit, only makes the poll non-quiescent.
 *
 * Producer and extractor start together from position 0 (same core, or both
 * cores restarted together). A producer that restarts alone is not supported
 * (see extractor/README.md, Limits).
 *
 * Buffer ownership: one frame buffer. s_pending is set before the callback
 * is called and cleared when the callback returns Done or Rejected, or by
 * FwkDbgLogExtract_SendDone() after Pending (which may run before the
 * callback has even returned, for example from a DMA interrupt). While
 * s_pending is set, Idle returns at once and never touches the buffer, and
 * Init does not clear it.
 */

#include <stdbool.h>
#include <stddef.h>

#include "fwk_dbg_log_extract.h"
#include "fwk_dbg_log_extract_internal.h"

/* -------------------------------------------------------------------------- */
/*                               Private memory                               */
/* -------------------------------------------------------------------------- */

static const volatile FwkDbgLog_t *s_log;
static FwkDbgLogExtract_SendCb_t   s_send;
static uint32_t                    s_safe;
static volatile bool               s_pending;
static uint32_t                    s_frame_bytes;

/* header (5 words) + staging words. No integrity trailer: the transport port
 * owns link integrity, records carry their own checksum. */
static uint32_t s_frame[FWK_DBG_LOG_EXTRACT_HDR_WORDS + FWK_DBG_LOG_EXTRACT_STAGING_WORDS];

/* -------------------------------------------------------------------------- */
/*                         Internal (unit-tested) functions                   */
/* -------------------------------------------------------------------------- */

bool FwkDbgLogExtract_Plan(
    uint32_t safe, const FwkDbgLogSnap_t *snap, uint32_t ring_words, uint32_t staging_words, FwkDbgLogPlan_t *plan)
{
    uint32_t w     = snap->wpos;
    uint32_t start = safe;
    uint32_t lost  = 0u;
    uint32_t len;

    if (w == safe)
    {
        return false;
    }
    if ((w - start) > ring_words)
    {
        /* Lapped: words older than w - N are already overwritten. */
        lost  = w - ring_words - start;
        start = w - ring_words;
    }
    len = w - start;
    if (len > staging_words)
    {
        len = staging_words;
    }

    plan->start = start;
    plan->len   = len;
    plan->lost  = lost;
    if ((snap->cmt == snap->inc1) && (snap->inc1 == snap->inc2))
    {
        plan->next_safe = start + len; /* quiescent: all below w committed */
    }
    else if (lost != 0u)
    {
        plan->next_safe = start; /* restart from the oldest word still kept */
    }
    else
    {
        plan->next_safe = safe; /* keep the last proven point */
    }
    return true;
}

/* -------------------------------------------------------------------------- */
/*                              Public functions                              */
/* -------------------------------------------------------------------------- */

void FwkDbgLogExtract_Init(const volatile FwkDbgLog_t *log, FwkDbgLogExtract_SendCb_t send)
{
    /* s_pending is not touched: a frame still owned by the port keeps the
     * buffer until FwkDbgLogExtract_SendDone(). */
    s_log  = log;
    s_send = send;
    s_safe = 0u;
}

void FwkDbgLogExtract_Idle(void)
{
    FwkDbgLogSnap_t               snap;
    FwkDbgLogPlan_t               plan;
    FwkDbgLogExtract_SendStatus_t st;
    uint32_t                      mask;
    uint32_t                      k;

    if ((s_log == NULL) || (s_send == NULL) || s_pending)
    {
        return;
    }

    /* Ring geometry must match this build (also rejects an object that the
     * producer has not initialised yet). */
    if ((s_log->buf_words != (uint16_t)FWK_DBG_LOG_BUF_WORDS) ||
        (s_log->mask != (uint16_t)(FWK_DBG_LOG_BUF_WORDS - 1u)))
    {
        return;
    }

    /* Volatile reads, kept in this order by the compiler. */
    snap.cmt  = s_log->cmt;
    snap.inc1 = s_log->inc;
    snap.wpos = s_log->wpos;
    snap.inc2 = s_log->inc;

    if (!FwkDbgLogExtract_Plan(s_safe, &snap, FWK_DBG_LOG_BUF_WORDS, FWK_DBG_LOG_EXTRACT_STAGING_WORDS, &plan))
    {
        return;
    }

    mask = FWK_DBG_LOG_BUF_WORDS - 1u;
    for (k = 0u; k < plan.len; k++)
    {
        s_frame[FWK_DBG_LOG_EXTRACT_HDR_WORDS + k] = s_log->buf[(plan.start + k) & mask];
    }

    /* Little-endian header: ver, flags, rsvd(16), start, end, w_after, lost. */
    s_frame[0] = FWK_DBG_LOG_EXTRACT_FRAME_VER;
    s_frame[1] = plan.start;
    s_frame[2] = plan.start + plan.len;
    s_frame[3] = s_log->wpos; /* w_after, read after the copy */
    s_frame[4] = plan.lost;

    s_frame_bytes = 4u * (FWK_DBG_LOG_EXTRACT_HDR_WORDS + plan.len);

    /* Set before the call: SendDone() may run before the callback returns. */
    s_pending = true;
    st        = s_send((const uint8_t *)s_frame, s_frame_bytes);

    if (st == kFwkDbgLogExtract_SendRejected)
    {
        /* Not taken: keep safe, the same words are copied on the next Idle. */
        s_pending = false;
    }
    else
    {
        s_safe = plan.next_safe;
        if (st == kFwkDbgLogExtract_SendDone)
        {
            s_pending = false;
        }
        /* Pending: released by FwkDbgLogExtract_SendDone(). */
    }
}

void FwkDbgLogExtract_SendDone(void)
{
    s_pending = false;
}
