# Producer

## Usage

```c
#include "fwk_dbg_log.h"

FwkDbgLog_Init();                           /* once, before any log call */
FWK_DBG_LOG_ADD("boot");                    /* 0 data argument  */
FWK_DBG_LOG_ADD("rx %d", len);              /* 1 data argument  */
FWK_DBG_LOG_ADD("evt %d %d", a, b);         /* 2 data arguments */
FWK_DBG_LOG_ADD("x %d %d %d", a, b, c);     /* 3 data arguments */
FWK_DBG_LOG_ADD("y %d %d %d %d %d %d", a, b, c, d, e, f); /* 6, the maximum */
```

Each argument count has its own writer (`FwkDbgLog_Add0` to `FwkDbgLog_Add6`),
selected at compile time by `FWK_DBG_LOG_ADD()`: no loop and no variadic call
on the hot path. More than 6 data arguments fails to build
(`FwkDbgLog_AddN_TOO_MANY` is left undefined on purpose). Arguments are
stored as 32-bit words, the format string is stored as a pointer: the host
needs the image (ELF or map) to resolve it.

Prefer at most 3 data arguments: with the format string, they are all passed
in registers. From 4 data arguments on, the extra ones are passed on the
stack.

## Placement

One object (`FwkDbgLog_t`, defined in `../common/fwk_dbg_log_ring.h`: 12-byte
header, then the ring), local to `fwk_dbg_log.c`; `FwkDbgLog_GetLog()` returns
its address:

```c
static FwkDbgLog_t s_log; /* in section FWK_DBG_LOG_SECTION when defined */
```

By default `FWK_DBG_LOG_SECTION` is not defined: a plain `.bss` object, for an
extractor on the same core.

With `FWK_DBG_LOG_SECTION=".trackbuf"` (Kconfig
`...dbg.dynlog.producer.trackbuf`, default on the NBU platforms) the object is
placed in section `.trackbuf`. The NBU linker files
place `.trackbuf` at `dbg_ext_logging_start` (`dbg_ext_logging_size` bytes, up
to `dbg_ext_logging_end`), in memory that the application core can read. That
core sees the same memory at a different address: its own linker files define
`dbg_ext_logging_start` at its alias of that memory, and it attaches the
extractor there (see `../extractor/README.md`). The object holds no pointer,
so the address difference does not matter; `FwkDbgLog_GetLog()` is only
valid on the producer core.

`sizeof(FwkDbgLog_t)` is 12 + 4 * `FWK_DBG_LOG_BUF_WORDS` bytes: 4108 bytes
for the default 1024 words. It must fit in the region with any other object
placed in `.trackbuf` (KW47: 0x1500 bytes); the linker reports an overflow.
Reduce `FWK_DBG_LOG_BUF_WORDS` or move the object if it does not fit.

Each setting is either not defined (default) or defined to the value wanted.

| Macro | Kconfig (`...dbg.dynlog.producer.`) | Effect |
| ----- | ----------------------------------- | ------ |
| `FWK_DBG_LOG_BUF_WORDS` | - | Ring size in words, power of two. Default 1024. The extractor must use the same value. |
| `FWK_DBG_LOG_SECTION` | `trackbuf` (sets `".trackbuf"`) | Section name of the log object, a string. Default: plain `.bss`. |
| `FWK_DBG_LOG_PTR_INIT` | - | Address of the log object, to use memory provided elsewhere (for example a linker symbol). The default object is then not created. |
| `FWK_DBG_LOG_SITE_STR` | `site_str` | 1: each call logs its own string `<file>:<line>` 0x1F `<fmt>` instead of the format, so the parser shows the call site. Default 0. |
| `FWK_DBG_LOG_FMT_SECTION` | `fmt_section` | Section name of the logged strings (format or site strings), a string, for example `".logging"`. The strings take no flash only if the linker file does not load that section; the ELF still has them for the parser. One string per call site: identical formats are not merged. Default: with the other constants. |
| `FWK_DBG_LOG_FILE` | - | File name in the site strings. Default `__FILE_NAME__`, else `__FILE__`. |

With `FWK_DBG_LOG_SITE_STR` or `FWK_DBG_LOG_FMT_SECTION`, the format must be a
string literal. A section name with a compiler that has no section attribute
stops the build (`#error`).

## How a call works

1. Reserve (interrupts masked, a few instructions): take the slot, the
   sequence number `inc`, pad if the record would straddle the ring end (the
   padding words are cleared, once per lap), store `inc` then `wpos`.
2. Write timestamp, format pointer and arguments (interrupts enabled).
3. Write the header last (it holds the checksum), then increment `cmt` with
   interrupts masked (a load, an add and a store, no retry loop).

`cmt` is not incremented with an exclusive load/store loop
(`SDK_ATOMIC_LOCAL_ADD`, LDREXB/STREXB): when the log object is in memory
shared between two cores, STREXB may store the byte but always report
failure, so such a loop never ends (seen on KW47: the NBU stuck after its
first record). The masked increment works in every placement.

The extractor reads `cmt`, `inc`, `wpos`, `inc` to know which part of the ring
is complete. `inc` is stored before `wpos` on purpose, with a compiler
barrier, so a reader never sees a new `wpos` with an old `inc`.

Never call `FWK_DBG_LOG_ADD()` from the extract or send path (extractor, its
send callback and the transport behind it): on a single core it would feed
itself.

## Platform primitives (`fwk_dbg_log_port.h`)

The OSA critical section and `PLATFORM_GetTimeStamp()` are real function calls
(the second one divides a 64-bit value), so the hot path uses inline
primitives. Override any of them by defining the macro before the header is
included (for example in the platform pre-include file):

| Macro | Default |
| ----- | ------- |
| `FWK_DBG_LOG_ENTER_CRITICAL(state)` | save PRIMASK, `__disable_irq()` |
| `FWK_DBG_LOG_EXIT_CRITICAL(state)` | restore PRIMASK |
| `FWK_DBG_LOG_GET_TIMESTAMP()` | raw `SysTick->VAL` |
| `FWK_DBG_LOG_COMMIT_INC(cnt)` | `cnt++` with interrupts masked |

The default timestamp is not monotonic: `SysTick->VAL` is a 24-bit down
counter that reloads at every tick, and reads 0 while SysTick is stopped. It
gives the time inside one tick only; the record order comes from `inc`. Define
`FWK_DBG_LOG_GET_TIMESTAMP()` to a free-running counter (for example a timer
or DWT cycle counter) when the records need an absolute time.

## Checksum

16 bits in the header, computed over the content words `w[k]` (timestamp,
format pointer, arguments) and the absolute position `start` of the header:

```
x  = w[0] + ROR(w[1], 3) + ROR(w[2], 6) + ... + ROR(w[n+1], 3 * (n + 1))
x ^= start
cs = low16(x ^ (x >> 16))
```

- Each writer has its own fully unrolled expression with constant rotations.
  The compiler folds each rotation into the ADD (`ADD Rd, Rn, Rm, ROR #r`), so
  a term costs one instruction. There is no loop and no table.
- The rotation makes the result depend on word order (swapped words are
  detected), the fold brings the upper half-words into the result, and the
  position rejects a record left over from an earlier lap.
- A writer with one more argument adds one more term, `ROR(a<k>, 3 * (k + 2))`.
  The existing writers and the record layout do not change.

Static estimate from the iccarm listing (Cortex-M33, -Oh, common path without
end-of-ring padding), whole call / interrupts-masked part, in cycles:

| Writer | This checksum | Plain XOR of the words |
| ------ | ------------- | ---------------------- |
| Add0   | 58 / 18       | 56 / 18                |
| Add1   | 63 / 18       | 61 / 18                |
| Add2   | 65 / 18       | 63 / 18                |
| Add3   | 69 / 18       | 67 / 18                |

The rotation, the position and the fold cost 2 cycles per call and nothing
inside the interrupts-masked part. These are instruction counts with a
per-instruction cost model, not a DWT measurement on the target.

## Limits

- Ring size: power of two, at most 64K words. There is no limit on the number
  of records in the ring: every slot is rewritten (record or cleared padding)
  on every lap, so a stale slot is exactly one lap old, and its position does
  not match the checksum.
