/* -------------------------------------------------------------------------- */
/*                           Copyright 2026 NXP                               */
/*                    SPDX-License-Identifier: BSD-3-Clause                   */
/* -------------------------------------------------------------------------- */

/*
 * PRIVATE header of the dynamic log extractor. Not part of the public API:
 * only fwk_dbg_log_extract.c and the extractor unit test include it.
 * Applications use fwk_dbg_log_extract.h.
 *
 * FwkDbgLogExtract_Plan() is the pure decision function of one poll. It has
 * external linkage only so that the unit test can call it on every
 * placement of the counter reads.
 */

#ifndef FWK_DBG_LOG_EXTRACT_INTERNAL_H
#define FWK_DBG_LOG_EXTRACT_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>

#if defined(__cplusplus)
extern "C" {
#endif

/* Counters read by one poll, in this order: cmt, inc1, wpos, inc2. */
typedef struct
{
    uint8_t  cmt;
    uint8_t  inc1;
    uint32_t wpos;
    uint8_t  inc2;
} FwkDbgLogSnap_t;

/* What one poll copies and where the next poll starts. */
typedef struct
{
    uint32_t start;     /* first absolute position copied */
    uint32_t len;       /* words copied */
    uint32_t lost;      /* words skipped before start (extractor was lapped) */
    uint32_t next_safe; /* first position not proven complete */
} FwkDbgLogPlan_t;

/*!
 * \brief Pure decision function (no memory access), host / unit testable.
 *
 * \param[in]  safe          first position not yet proven complete
 * \param[in]  snap          counters read by this poll
 * \param[in]  ring_words    ring size in words (power of two)
 * \param[in]  staging_words maximum words per frame
 * \param[out] plan          copy range, lost count and next safe point
 * \return true if there is something to copy, false if wpos == safe
 */
bool FwkDbgLogExtract_Plan(
    uint32_t safe, const FwkDbgLogSnap_t *snap, uint32_t ring_words, uint32_t staging_words, FwkDbgLogPlan_t *plan);

#if defined(__cplusplus)
}
#endif

#endif /* FWK_DBG_LOG_EXTRACT_INTERNAL_H */
