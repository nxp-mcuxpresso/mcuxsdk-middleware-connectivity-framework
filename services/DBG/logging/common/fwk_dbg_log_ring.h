/* -------------------------------------------------------------------------- */
/*                           Copyright 2026 NXP                               */
/*                    SPDX-License-Identifier: BSD-3-Clause                   */
/* -------------------------------------------------------------------------- */

/*
 * Dynamic log ring: object layout and record format, shared by the producer
 * (producer/, writes records) and the extractor (extractor/, copies raw ring
 * words). The parser (parser/) decodes the same format on the host.
 *
 * Producer and extractor may run on the same core or on two cores that share
 * the memory holding the log object. In the second case both images must be
 * built with the same FWK_DBG_LOG_BUF_WORDS.
 *
 * Overwrite-oldest ring of variable length, self-describing records.
 *
 * Record layout (len = 3 + n words, n = 0..6 data arguments):
 *   word 0   : header = MAGIC(4) | checksum16(16) | n(4) | inc(8), written LAST
 *   word 1   : timestamp
 *   word 2   : format string pointer
 *   word 3.. : n arguments
 * A record never wraps the end of the ring: the producer pads to the boundary
 * and clears the padding words.
 *
 * Checksum, over the content words w[k] (w[0] = timestamp, w[1] = format,
 * w[2..] = arguments) and the absolute position "start" of the header:
 *   x  = sum of ROR(w[k], 3 * k)          (32-bit add, k = 0..n+1)
 *   x ^= start
 *   cs = low16(x ^ (x >> 16))
 * The rotation makes the sum depend on word order, the fold brings the upper
 * half-words into the 16-bit result, and the position rejects a record left
 * from an earlier lap of the ring.
 */

#ifndef FWK_DBG_LOG_RING_H
#define FWK_DBG_LOG_RING_H

#include <stdint.h>

#if defined(__cplusplus)
extern "C" {
#endif

/* -------------------------------------------------------------------------- */
/*                                Public macros                               */
/* -------------------------------------------------------------------------- */

/* Ring size in 32-bit words. Compile time constant, power of two. */
#ifndef FWK_DBG_LOG_BUF_WORDS
#define FWK_DBG_LOG_BUF_WORDS 1024u
#endif

#define FWK_DBG_LOG_MAGIC    0xAu
#define FWK_DBG_LOG_MAX_ARGS 6u

/* offset = cursor & mask is only valid for a power of two. */
#if (FWK_DBG_LOG_BUF_WORDS & (FWK_DBG_LOG_BUF_WORDS - 1u)) != 0u
#error "FWK_DBG_LOG_BUF_WORDS must be a power of two"
#endif
/* No limit on the record count: the 8-bit inc may wrap inside one lap. A slot
 * is rewritten (record or cleared padding) on every lap, so a stale slot is
 * exactly one lap old, and the position in the checksum rejects it for any
 * ring size up to 64K words. */
#if FWK_DBG_LOG_BUF_WORDS > 0x10000u
#error "FWK_DBG_LOG_BUF_WORDS must fit the 16-bit buf_words / mask fields"
#endif

/* -------------------------------------------------------------------------- */
/*                                Public types                                */
/* -------------------------------------------------------------------------- */

/*
 * Log object: 12-byte header, then the ring. No pointer inside, so a reader on
 * another core can use it at its own address of the same memory. The
 * extractor reads wpos, inc and cmt to know how much of the ring is complete,
 * then copies ring words.
 */
typedef struct
{
    uint32_t wpos;                       /* monotonic cursor, offset = wpos & mask */
    uint16_t buf_words;                  /* ring size in words */
    uint16_t mask;                       /* buf_words - 1 */
    uint8_t  inc;                        /* next sequence number, allocated in the critical section */
    uint8_t  cmt;                        /* committed record count, incremented with interrupts masked */
    uint16_t reserved;                   /* keeps buf at offset 12 */
    uint32_t buf[FWK_DBG_LOG_BUF_WORDS]; /* ring */
} FwkDbgLog_t;

#if defined(__cplusplus)
}
#endif

#endif /* FWK_DBG_LOG_RING_H */
