# Dynamic log (live streaming)

Low-cost logging in three roles. The producer writes self-describing records
into a RAM ring, the extractor copies the raw words out and frames them, and
the parser (host tool) decodes them. Only the 16-bit checksum record format is
implemented here.

```
 producer (producer/)        extractor (extractor/)          parser (parser/)
 FWK_DBG_LOG_ADD() --ring--> FwkDbgLogExtract_*()  --port--> fwk_dbg_log_parse.py
 write + commit              copy raw words, frame           decode, order, print
```

The roles do not depend on a core layout:

- two cores: the producer runs on one core (for example the NBU of KW47 /
  MCXW72), the extractor on another core that can read the ring memory;
- one core: producer and extractor run on the same core, the extractor from
  the IDLE hook (or any other lowest-priority poll).

In both cases the extract and send path must never log through the producer
(it would feed itself).

| Folder | Content |
| ------ | ------- |
| `common/` | Ring object and record layout shared by both roles: `fwk_dbg_log_ring.h`. |
| `producer/` | Writer: `fwk_dbg_log.[ch]`, inline primitives in `fwk_dbg_log_port.h`. See `producer/README.md`. |
| `extractor/` | Copy and framing: `fwk_dbg_log_extract.[ch]` (public API), `fwk_dbg_log_extract_internal.h` (private, unit test only). The frame goes to a send callback registered at init. See `extractor/README.md`. |
| `parser/` | Python tool that decodes a ring dump or a stream of frames. See `parser/README.md`. |

## Record layout

`len = 3 + n` words, `n` = 0 to 6 data arguments.

| Word | Content |
| ---- | ------- |
| 0 | header: `MAGIC(4) \| checksum16(16) \| n(4) \| inc(8)`, written last |
| 1 | timestamp |
| 2 | format string pointer |
| 3.. | arguments |

A record never wraps the end of the ring (the producer pads to the boundary
and clears the padding). The header is written last, so a half-written or
overwritten record fails its checksum and is skipped by the parser. The
checksum covers the content words and the absolute position of the record, so
a record left over from an earlier lap is rejected too (see
`producer/README.md`).

## Configuration

Kconfig symbols (see `Kconfig`):

- `MCUX_COMPONENT_middleware.wireless.framework.dbg.dynlog.producer`
- `MCUX_COMPONENT_middleware.wireless.framework.dbg.dynlog.producer.trackbuf`
  (place the log object in `.trackbuf`, default on the NBU platforms)
- `MCUX_COMPONENT_middleware.wireless.framework.dbg.dynlog.producer.site_str`
  (log a `<file>:<line>` call-site string per call)
- `MCUX_COMPONENT_middleware.wireless.framework.dbg.dynlog.producer.fmt_section`
  (section of the logged strings, for example `.logging`; empty: default)
- `MCUX_COMPONENT_middleware.wireless.framework.dbg.dynlog.extractor`

Build-time macros: `FWK_DBG_LOG_BUF_WORDS` (ring size, power of two, default
1024, identical for producer and extractor), `FWK_DBG_LOG_EXTRACT_STAGING_WORDS`
(words per frame, default 128).

## Placement

By default the log object (header + ring) is a plain `.bss` object, which is
enough when producer and extractor run on the same core. With the `trackbuf`
option (macro `FWK_DBG_LOG_SECTION=".trackbuf"`) it is placed in section
`.trackbuf`, at `dbg_ext_logging_start`. Each core's
linker file defines that symbol at its own address of the same memory, so the
producer writes through its address and the extractor attaches at its own. See
`producer/README.md` and `extractor/README.md`.
