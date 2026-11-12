/* -------------------------------------------------------------------------- */
/*                           Copyright 2026 NXP                               */
/*                    SPDX-License-Identifier: BSD-3-Clause                   */
/* -------------------------------------------------------------------------- */

/*
 * Dynamic log extractor (live streaming of records checked by a
 * position-seeded 16-bit checksum, see fwk_dbg_log_ring.h).
 *
 * The extractor does not parse records: it copies raw ring words into a frame
 * and hands it to the send callback registered at init; the host parser
 * (parser/fwk_dbg_log_parse.py) decodes them. It only decides how far the
 * ring is known to be complete ("safe"), from three counters of the log
 * object read in a fixed order (cmt, inc, wpos, inc).
 *
 * The producer may run on the same core or on another core that shares the
 * memory of the log object. On the same core the extract and send path
 * (Idle, the send callback, SendDone) must never log into the ring.
 *
 * Usage:
 *   FwkDbgLogExtract_Init(log, send_cb);  once
 *   FwkDbgLogExtract_Idle();              from the IDLE hook (or any poll loop)
 *   FwkDbgLogExtract_SendDone();          only when send_cb returned
 *                                         kFwkDbgLogExtract_SendPending
 * Init and Idle run in the same context.
 */

#ifndef FWK_DBG_LOG_EXTRACT_H
#define FWK_DBG_LOG_EXTRACT_H

#include <stdint.h>

/* FwkDbgLog_t (header + ring), shared with the producer: same type, same
 * FWK_DBG_LOG_BUF_WORDS on both sides. */
#include "fwk_dbg_log_ring.h"

#if defined(__cplusplus)
extern "C" {
#endif

/* -------------------------------------------------------------------------- */
/*                         Public macros and types                            */
/* -------------------------------------------------------------------------- */

/* Words copied per frame (bounds the staging RAM and the transport burst). */
#ifndef FWK_DBG_LOG_EXTRACT_STAGING_WORDS
#define FWK_DBG_LOG_EXTRACT_STAGING_WORDS 128u
#endif

#define FWK_DBG_LOG_EXTRACT_FRAME_VER   1u
#define FWK_DBG_LOG_EXTRACT_HDR_WORDS   5u /* ver/flags/rsvd, start, end, w_after, lost */
#define FWK_DBG_LOG_EXTRACT_FRAME_BYTES (4u * (FWK_DBG_LOG_EXTRACT_HDR_WORDS + FWK_DBG_LOG_EXTRACT_STAGING_WORDS))

/*! Result of the send callback. */
typedef enum
{
    kFwkDbgLogExtract_SendDone = 0, /*!< Frame sent or copied: the buffer is free on return. */
    kFwkDbgLogExtract_SendPending,  /*!< The port keeps the buffer and calls
                                         FwkDbgLogExtract_SendDone() when it is free. */
    kFwkDbgLogExtract_SendRejected  /*!< Frame not taken: nothing is lost, the same words
                                         are copied again on the next Idle. */
} FwkDbgLogExtract_SendStatus_t;

/*!
 * \brief Send callback (transport port).
 *
 * Called from FwkDbgLogExtract_Idle() with one frame (little-endian 32-bit
 * words, header then raw ring words). It must not log into the ring. It may
 * send at once (blocking UART), copy the frame into a queue, or start an
 * asynchronous transfer that keeps the buffer until FwkDbgLogExtract_SendDone().
 * Framing and link integrity on the wire (SLIP / COBS, transport CRC) belong
 * to the port.
 *
 * \param[in] frame frame bytes, valid until the buffer is released
 * \param[in] len   frame length in bytes (at most FWK_DBG_LOG_EXTRACT_FRAME_BYTES)
 * \return how the frame was taken, see FwkDbgLogExtract_SendStatus_t
 */
typedef FwkDbgLogExtract_SendStatus_t (*FwkDbgLogExtract_SendCb_t)(const uint8_t *frame, uint32_t len);

/* -------------------------------------------------------------------------- */
/*                              Public functions                              */
/* -------------------------------------------------------------------------- */

/*!
 * \brief Attach the extractor to the log object and register the send callback.
 *
 * The log object is given at the address this core sees it:
 * FwkDbgLog_GetLog() on the producer core, or for example the
 * dbg_ext_logging_start linker symbol of the application core when the
 * producer runs on the NBU. The ring size is FWK_DBG_LOG_BUF_WORDS; Idle does
 * nothing while the object header does not match it (buf_words, mask), for
 * example before the producer has initialised it. Restarts from position 0:
 * producer and extractor start together (a producer that restarts alone is
 * not supported, see extractor/README.md). A frame still pending is not
 * dropped: Idle waits for FwkDbgLogExtract_SendDone() as before, then uses
 * the new configuration. A port that drops a pending frame calls
 * FwkDbgLogExtract_SendDone(). With a NULL log or a NULL callback, Idle does
 * nothing.
 *
 * \param[in] log  log object (header + ring)
 * \param[in] send send callback
 */
void FwkDbgLogExtract_Init(const volatile FwkDbgLog_t *log, FwkDbgLogExtract_SendCb_t send);

/*!
 * \brief IDLE hook. Never blocks (unless the send callback does) and never
 *        logs. Copies the new ring words into a frame and calls the send
 *        callback. Does nothing while a pending frame is not released.
 */
void FwkDbgLogExtract_Idle(void);

/*!
 * \brief Release the frame buffer after the send callback returned
 *        kFwkDbgLogExtract_SendPending. May be called from an interrupt (for
 *        example a DMA completion) or a work item. A call while no frame is
 *        pending has no effect.
 */
void FwkDbgLogExtract_SendDone(void);

#if defined(__cplusplus)
}
#endif

#endif /* FWK_DBG_LOG_EXTRACT_H */
