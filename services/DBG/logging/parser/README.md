# Parser (host tool)

`fwk_dbg_log_parse.py` decodes the log ring. It needs only Python 3.

## What it does

- Keeps words by absolute ring position, so a resent frame adds no duplicate
  and a record split over two frames is completed by the second one.
- Accepts a record only if its magic, its checksum and its sequence number
  (`inc`) chain are valid. The checksum includes the absolute position of the
  record, so torn, overwritten and earlier-lap records are skipped.
- `checksum16()` and `encode_record()` reproduce the producer exactly; use
  them to build test vectors.
- Reports `Lost` gaps when the extractor was lapped by the producer.
- Keeps decoding when the 32-bit producer position wraps at 2^32: each frame
  position is mapped to the stream position nearest to the parser cursor.
- Rejects a frame whose version is not the one it knows
  (`Frame.unpack()` raises `ValueError`).

## Decode a console capture

Save the console output of the extracting core to a text file, then:

```
python fwk_dbg_log_parse.py console.log
```

The tool keeps the `DLF <hex>` frame lines (one extractor frame per line) and
ignores any other text. A frame line that is cut, mixed with other output or
of an unsupported version is skipped; the count is printed at the end as
`BAD <n> frames`. `--ring` sets the ring size when it is not 1024 words
(`FWK_DBG_LOG_BUF_WORDS` of the producer image).

Each record prints its sequence number, timestamp, the format string pointer
and the raw arguments (in hex).

With `--elf <image>` (the producer ELF that ran), the pointer is replaced by
the string it points to. When the producer is built with
`FWK_DBG_LOG_SITE_STR`, this string is `<file>:<line>` followed by the format,
so each record shows where it was logged:

```
python fwk_dbg_log_parse.py console.log --elf nbu_ble.elf
inc= 12 t=0x0001a2f4 ll_core_sched.c:1532 SCHED_START 0x00000003
```

Arguments stay in hex (no printf formatting). A pointer that is not in the
image prints `<fmt 0x...?>`: the ELF is not the one that produced the log.
Strings placed in a section that is not loaded (for example `.logging` with
`FWK_DBG_LOG_FMT_SECTION=".logging"` and a noload placement) are still in the
ELF, so they are resolved the same way.
The loaded sections of the ELF are read first, then the sections that have an
address but are not loaded (for example a linker INFO section). No debug
information is needed.

## Decode a live stream

Use the frame API from Python:

```python
from fwk_dbg_log_parse import DynlogParser, Frame

parser = DynlogParser(ring_words=1024)   # must match FWK_DBG_LOG_BUF_WORDS
for frame_bytes in frames:          # one frame as received from the transport port
    for event in parser.feed(Frame.unpack(frame_bytes)):
        print(event)
```

The frame layout is described in `../extractor/README.md`. Link framing and
integrity (SLIP / COBS, transport CRC) is removed by the transport reader
before the frame reaches the parser.
