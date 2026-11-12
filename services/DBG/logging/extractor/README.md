# Extractor

The extractor does not parse records. It copies raw ring words into a frame
and hands it to a send callback registered at init (the transport port). It
may run on another core than the producer (attached to the shared memory) or
on the same core. It has no dependency on another framework component.

## API (`fwk_dbg_log_extract.h`)

| Function / type | Role |
| --------------- | ---- |
| `FwkDbgLogExtract_Init(log, send)` | Attach to the log object (header + ring) at its address seen by this core and register the send callback. The ring size is `FWK_DBG_LOG_BUF_WORDS`, identical for producer and extractor. With a NULL `log` or `send`, `Idle` does nothing. |
| `FwkDbgLogExtract_Idle()` | Call from the IDLE hook (or any poll loop). Never logs. Reads the counters, copies the new words into the frame buffer and calls `send`. Returns at once while a frame is pending. |
| `FwkDbgLogExtract_SendDone()` | Releases the frame buffer after `send` returned `kFwkDbgLogExtract_SendPending`. May be called from an interrupt. No effect when no frame is pending. |
| `FwkDbgLogExtract_SendCb_t` | `FwkDbgLogExtract_SendStatus_t send(const uint8_t *frame, uint32_t len)` |

Return value of the send callback:

| Status | Meaning |
| ------ | ------- |
| `kFwkDbgLogExtract_SendDone` | Frame sent or copied: the buffer is free on return. |
| `kFwkDbgLogExtract_SendPending` | The port keeps the buffer (asynchronous transfer) and calls `FwkDbgLogExtract_SendDone()` when it is free. No new frame is built until then. |
| `kFwkDbgLogExtract_SendRejected` | Frame not taken (link busy, queue full). Nothing is lost: the same words are copied again on the next `Idle`. |

`fwk_dbg_log_extract_internal.h` holds the decision function
`FwkDbgLogExtract_Plan()` and its types. It is private: only the extractor and
its unit test include it.

## Attach

Same core: attach to the producer object directly.

```c
static FwkDbgLogExtract_SendStatus_t App_LogSend(const uint8_t *frame, uint32_t len)
{
    (void)LPUART_WriteBlocking(APP_LOG_UART, frame, len); /* framing left out */
    return kFwkDbgLogExtract_SendDone;
}

FwkDbgLog_Init();
FwkDbgLogExtract_Init(FwkDbgLog_GetLog(), App_LogSend);
```

Two cores: the producer places its log object in `.trackbuf`, at its
`dbg_ext_logging_start`. The extractor core sees the same memory at a
different address, given by its own linker symbol of the same name:

```c
extern uint32_t dbg_ext_logging_start[];   /* extractor core linker file */

FwkDbgLogExtract_Init((const volatile FwkDbgLog_t *)dbg_ext_logging_start, App_LogSend);
```

The object holds no pointer, so only its base address differs between the
cores. Do not use `FwkDbgLog_GetLog()` on the other core: it returns the
address seen by the producer core.

Then call `FwkDbgLogExtract_Idle()` from the IDLE hook.

## Port patterns

| Transport | Callback | `SendDone()` |
| --------- | -------- | ------------ |
| Blocking write (UART, console) | sends the frame, returns `SendDone` | not used |
| Copy into a queue or ring buffer | copies, returns `SendDone`, or `SendRejected` when full | not used |
| DMA / interrupt-driven transfer | starts the transfer, returns `SendPending` (or `SendRejected` if it cannot start) | from the completion interrupt |
| Deferred to a task or work item | queues the work, returns `SendPending` (or `SendRejected` if it cannot queue) | from the work item, after the send |

`SendDone()` may run before the callback has returned (for example a very
short DMA transfer): the extractor marks the buffer busy before it calls the
callback, so this is safe. The callback and everything it calls must not call
`FWK_DBG_LOG_ADD()`.

## Frame

```
word 0: ver | flags | reserved
word 1: start   (first absolute position copied)
word 2: end
word 3: w_after (wpos read after the copy)
word 4: lost    (words skipped because the extractor was lapped)
word 5..: raw ring words [start, end)
```

The frame has no checksum of its own: records carry their checksum, and link
integrity (SLIP / COBS, transport CRC) belongs to the transport port.

## Which words are safe

`safe` only moves past a record when the poll was quiescent (`cmt == inc`, read
twice around `wpos`). Otherwise the frame is still sent and the next poll
restarts from the same `safe`; the parser drops duplicate words by absolute
position. If the extractor falls more than one ring behind, only the last ring
is copied and `lost` reports what was skipped. `safe` moves when the frame is
handed over (`SendDone` or `SendPending`), not when a rejected frame is
dropped.

## Same core

On the same core the extractor runs at a lower priority than every producer
call site, so a poll can only see a record left open by a preempted thread.
This is the same case as two cores and is handled the same way. The extract
path and the send callback must not call `FWK_DBG_LOG_ADD()`.

## Limits

- Producer restart: not supported. If the producer restarts alone, the host
  parser stops decoding. Restart the host tool; the records logged during
  roughly the first ring after the restart are lost.
- `inc` and `cmt` are 8-bit. If a multiple of 256 records is reserved between
  the extractor reads of `cmt` and `inc` while a record stays open, the poll
  looks quiescent and that record is not resent (lost without a LOST event).
