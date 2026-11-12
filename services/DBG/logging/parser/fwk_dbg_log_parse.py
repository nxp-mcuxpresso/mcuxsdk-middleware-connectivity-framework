# Copyright 2026 NXP
# SPDX-License-Identifier: BSD-3-Clause
"""connFWK dynamic logger: parser of the log records (16-bit record checksum).

The extractor copies raw ring words into frames without looking at them; the
record layout is only known by the producer and here (see
../common/fwk_dbg_log_ring.h and ../producer/fwk_dbg_log.c):

    w0   header = MAGIC(4b) | cs16(16b) | n(4b) | inc(8b)   written LAST = commit
    w1   timestamp
    w2   format pointer
    w3.. n argument words (n <= 6)
    record length = 3 + n words

    cs16, over the content words c[k] = w[k+1] and the absolute position of w0:
        x  = sum(ROR(c[k], 3 * k))  (32-bit)
        x ^= position
        cs16 = low16(x ^ (x >> 16))
    The writer clears the end-of-ring padding, so a stale slot is exactly one
    lap old and its position differs: it fails the check.

Words are kept by ABSOLUTE ring position, so:
  - a resent frame is idempotent (no duplicates),
  - a record split over two frames is completed by the second one,
  - the same code decodes an offline crash dump (parse_dump).

Producer and extractor positions are 32-bit and wrap at 2^32. The parser
maps every frame position to the stream position that is congruent modulo
2^32 and nearest to its cursor, so decoding continues across the wrap.
"""

from __future__ import annotations

import struct
from dataclasses import dataclass, field

MAGIC = 0xA
MAX_ARGS = 6
RLEN_MIN = 3
RLEN_MAX = 3 + MAX_ARGS
MAX_OPEN = 8          # records that can be in flight at once (thread + ISR nesting)
FRAME_VER = 1
ROT_STEP = 3          # word k of the content is rotated right by ROT_STEP * k
M32 = 0xFFFFFFFF
HALF32 = 1 << 31


def rlen(n: int) -> int:
    return 3 + n


def unwrap32(ref: int, value: int) -> int:
    """Stream position congruent to `value` modulo 2^32 and nearest to `ref`."""
    return ref + (((value - ref + HALF32) & M32) - HALF32)


def _ror(x: int, r: int) -> int:
    r %= 32
    return x if r == 0 else ((x >> r) | (x << (32 - r))) & M32


def checksum16(start: int, ts: int, fmt_ptr: int, args) -> int:
    """16-bit record checksum, same arithmetic as the producer."""
    x = 0
    for k, w in enumerate([ts, fmt_ptr] + list(args)):
        x = (x + _ror(w & M32, ROT_STEP * k)) & M32
    x ^= start & M32
    return (x ^ (x >> 16)) & 0xFFFF


def encode_record(start: int, inc: int, ts: int, fmt_ptr: int, args) -> list:
    """Words of one record at absolute position `start`, as the producer writes them."""
    n = len(args)
    if n > MAX_ARGS:
        raise ValueError("at most %u data args" % MAX_ARGS)
    hdr = ((MAGIC << 28) | (checksum16(start, ts, fmt_ptr, args) << 12)
           | (n << 8) | (inc & 0xFF))
    return [hdr, ts, fmt_ptr] + list(args)


@dataclass(frozen=True)
class Record:
    inc: int
    ts: int
    fmt_ptr: int
    args: tuple
    start: int            # absolute position of the header
    end: int              # absolute position just past the record

    def key(self):
        return (self.inc, self.ts, self.fmt_ptr, self.args)


@dataclass(frozen=True)
class Lost:
    words: int            # words between the last record output and the next one
    barrier: int          # position below which data was no longer available


# -----------------------------------------------------------------------------
#  Frame (extractor -> parser)
# -----------------------------------------------------------------------------
@dataclass
class Frame:
    """One extractor frame: raw words for absolute positions [start, end).

    No integrity trailer: link integrity belongs to the transport, and every
    record is checked by its own 16-bit checksum.
    """

    start: int
    end: int
    w_after: int          # producer wpos read after the copy
    lost: int             # words the extractor skipped before `start` (it was lapped)
    words: list = field(default_factory=list)
    ver: int = FRAME_VER
    flags: int = 0

    _HDR = "<BBHIIII"

    def pack(self) -> bytes:
        body = struct.pack(self._HDR, self.ver, self.flags, 0, self.start,
                           self.end, self.w_after, self.lost)
        return body + struct.pack("<%uI" % len(self.words), *self.words)

    @classmethod
    def unpack(cls, blob: bytes) -> "Frame":
        """Frame from its bytes; ValueError if the version is not FRAME_VER."""
        ver, flags, _rsvd, start, end, w_after, lost = struct.unpack_from(cls._HDR, blob)
        if ver != FRAME_VER:
            raise ValueError("frame version %u not supported" % ver)
        off = struct.calcsize(cls._HDR)
        count = (len(blob) - off) // 4
        words = list(struct.unpack_from("<%uI" % count, blob, off))
        return cls(start, end, w_after, lost, words, ver, flags)


# -----------------------------------------------------------------------------
#  Parser
# -----------------------------------------------------------------------------
class DynlogParser:
    """Turns frames into an ordered stream of Record / Lost events."""

    def __init__(self, ring_words: int = 1024):
        if ring_words & (ring_words - 1):
            raise ValueError("ring_words must be a power of two")
        self.ring_words = ring_words
        self._mask = ring_words - 1
        self._store = {}          # absolute position -> word
        self._cursor = None       # first position not consumed yet
        self._end = 0             # end of the data received so far
        self._expect = None       # inc of the next record, None when unknown
        self._resync = False      # cursor is not on a known record boundary
        self._lost_from = None    # where the current gap started
        self._barrier = 0

    # ------------------------------------------------------------------ API
    def feed(self, frame: Frame, final: bool = False) -> list:
        """Consume one frame; `final` (crash dump) skips unfinished records."""
        # 32-bit frame positions -> stream positions (wrap at 2^32). A frame
        # is at most one ring plus one frame away from the cursor.
        ref = frame.start if self._cursor is None else self._cursor
        start = unwrap32(ref, frame.start)
        frame = Frame(start, start + ((frame.end - frame.start) & M32),
                      unwrap32(start, frame.w_after), frame.lost, frame.words,
                      frame.ver, frame.flags)
        if self._cursor is None:
            # Stream origin is where the extractor started, before any lap it skipped.
            self._cursor = frame.start - frame.lost
            self._end = self._cursor
            self._resync = self._cursor > 0       # joined mid-stream: no LOST
        floor = frame.w_after - self.ring_words   # older words may be overwritten
        eff = max(frame.start, floor)
        for pos in range(eff, frame.end):
            self._store[pos] = frame.words[pos - frame.start]
        barrier = eff if eff > self._end else floor
        self._end = max(self._end, frame.end)

        events = self._walk(final)
        if self._cursor < barrier:
            # The record at the cursor can no longer be completed: the
            # producer overwrote it before it was extracted.
            if not self._resync:
                self._lost_from = self._cursor
            self._resync = True
            self._expect = None
            self._barrier = barrier
            self._cursor = barrier
            events += self._walk(final)
        self._forget()
        return events

    def parse_dump(self, ring, wpos: int) -> list:
        """Decode a raw ring snapshot (index = pos & mask) taken at any time."""
        start = max(0, wpos - self.ring_words)
        words = [ring[pos & self._mask] for pos in range(start, wpos)]
        return self.feed(Frame(start, wpos, wpos, 0, words), final=True)

    # ------------------------------------------------------------- decoding
    def _decode(self, pos):
        hdr = self._store.get(pos)
        if hdr is None or (hdr >> 28) != MAGIC:
            return None
        n = (hdr >> 8) & 0xF
        if n > MAX_ARGS:
            return None
        length = rlen(n)
        if (pos & self._mask) + length > self.ring_words:
            return None                           # a record never wraps
        body = [self._store.get(p) for p in range(pos + 1, pos + length)]
        if None in body:
            return None                           # rest not received yet
        ts, fmt_ptr, args = body[0], body[1], tuple(body[2:])
        if ((hdr >> 12) & 0xFFFF) != checksum16(pos, ts, fmt_ptr, args):
            return None
        return Record(hdr & 0xFF, ts, fmt_ptr, args, pos, pos + length)

    def _next(self, end, expect):
        """Record `expect` at `end`, or after end-of-ring padding."""
        rec = self._decode(end)
        if rec is not None and rec.inc == expect:
            return rec
        boundary = (end | self._mask) + 1
        if boundary - end < RLEN_MAX:             # only a record that did not fit pads
            rec = self._decode(boundary)
            if rec is not None and rec.inc == expect:
                return rec
        return None

    def _chain_end(self, rec):
        cur = rec
        while True:
            nxt = self._next(cur.end, (cur.inc + 1) & 0xFF)
            if nxt is None:
                return cur.end
            cur = nxt

    def _walk(self, final):
        out = []
        while True:
            if self._resync:
                rec = self._scan(final)
                if rec is None:
                    break
                if self._lost_from is not None:
                    out.append(Lost(rec.start - self._lost_from, self._barrier))
                self._lost_from = None
                self._resync = False
            else:
                if self._expect is None:
                    rec = self._decode(self._cursor)      # start of stream
                else:
                    rec = self._next(self._cursor, self._expect)
                if rec is None:
                    if final and self._cursor + RLEN_MIN <= self._end:
                        # Crash dump: the record here was never committed.
                        self._lost_from = self._cursor
                        self._barrier = self._cursor
                        self._resync = True
                        continue
                    break                                 # wait for more data
            out.append(rec)
            self._cursor = rec.end
            self._expect = (rec.inc + 1) & 0xFF
        return out

    def _scan(self, final):
        """Find the next trustworthy record after a gap."""
        if self._expect is not None:
            # Dump only: skip an unfinished record. The records committed after
            # it (interrupt burst) carry inc just above the expected one; a
            # stale slot from an older lap is far behind it.
            hi = min(self._end, self._cursor + MAX_OPEN * RLEN_MAX)
            for cand in range(self._cursor, hi):
                rec = self._decode(cand)
                if rec is not None and ((rec.inc - self._expect) & 0xFF) < MAX_OPEN:
                    self._cursor = cand
                    return rec
            return None
        # Cursor is somewhere in a record (or in padding). The next real header
        # is within two records. Pick the candidate with the longest inc chain:
        # a stale slot (padding, old lap) or a false header in argument words
        # does not chain to the records that follow.
        best, best_end = None, -1
        for cand in range(self._cursor, min(self._end, self._cursor + 2 * RLEN_MAX)):
            rec = self._decode(cand)
            if rec is None:
                continue
            end = self._chain_end(rec)
            if end > best_end:
                best, best_end = rec, end
        if best is None:
            return None
        if (not final and best_end - best.start <= MAX_OPEN * RLEN_MAX
                and best_end + RLEN_MAX <= self._end):
            return None       # chain stops early (open record?): wait for more data
        self._cursor = best.start
        return best

    def _forget(self):
        for pos in [p for p in self._store if p < self._cursor]:
            del self._store[pos]


def capture_frames(lines, stats=None):
    """Frames found in a console capture: one 'DLF <hex>' line per frame.

    Any other text on the console is ignored. A line cut or mixed with other
    output (length not matching its header), or a frame with an unsupported
    version, is skipped and counted in stats["bad"] when `stats` is a dict.
    """
    import re

    def bad():
        if stats is not None:
            stats["bad"] = stats.get("bad", 0) + 1

    dlf = re.compile(r"DLF ([0-9A-Fa-f]+)")
    for line in lines:
        m = dlf.search(line)
        if m is None:
            continue
        if len(m.group(1)) % 2:
            bad()
            continue
        blob = bytes.fromhex(m.group(1))
        if len(blob) < struct.calcsize(Frame._HDR):
            bad()
            continue
        try:
            frame = Frame.unpack(blob)
        except ValueError:
            bad()
            continue
        if ((frame.end - frame.start) & M32) != len(frame.words):
            bad()
            continue
        yield frame


# -----------------------------------------------------------------------------
#  Format strings from the producer image
# -----------------------------------------------------------------------------
SITE_SEP = "\x1f"     # FWK_DBG_LOG_SITE_STR strings: "<file>:<line>" SITE_SEP "<fmt>"


class ElfStrings:
    """Constant strings of the producer image (ELF), read by address.

    Only the file content of the loaded sections (or segments) is used, so the
    image needs no debug information. Sections with an address that are not
    loaded (for example a linker INFO section) are searched last. Standard
    library only.
    """

    _SHF_ALLOC = 0x2
    _SHT_PROGBITS = 1
    _SHT_NOBITS = 8
    _PT_LOAD = 1

    def __init__(self, path: str):
        with open(path, "rb") as handle:
            data = handle.read()
        if data[:4] != b"\x7fELF":
            raise ValueError("%s: not an ELF file" % path)
        is64 = data[4] == 2
        end = "<" if data[5] == 1 else ">"
        if is64:
            phoff, shoff = struct.unpack_from(end + "QQ", data, 0x20)
            phentsize, phnum, shentsize, shnum = struct.unpack_from(end + "HHHH", data, 0x36)
            sh_fmt, ph_fmt = end + "IIQQQQ", end + "IIQQQQ"
        else:
            phoff, shoff = struct.unpack_from(end + "II", data, 0x1C)
            phentsize, phnum, shentsize, shnum = struct.unpack_from(end + "HHHH", data, 0x2A)
            sh_fmt, ph_fmt = end + "IIIIII", end + "IIIII"
        self._data = data
        self._ranges = []         # (address, size, file offset), sections first
        unloaded = []             # PROGBITS with an address but no ALLOC flag
        for i in range(shnum if shoff else 0):
            _name, sh_type, flags, addr, offset, size = struct.unpack_from(
                sh_fmt, data, shoff + i * shentsize)
            if (flags & self._SHF_ALLOC) and sh_type != self._SHT_NOBITS and size:
                self._ranges.append((addr, size, offset))
            elif sh_type == self._SHT_PROGBITS and addr and size:
                unloaded.append((addr, size, offset))   # debug sections have address 0
        for i in range(phnum if phoff else 0):
            if is64:
                p_type, _flags, offset, vaddr, _paddr, filesz = struct.unpack_from(
                    ph_fmt, data, phoff + i * phentsize)
            else:
                p_type, offset, vaddr, _paddr, filesz = struct.unpack_from(
                    ph_fmt, data, phoff + i * phentsize)
            if p_type == self._PT_LOAD and filesz:
                self._ranges.append((vaddr, filesz, offset))
        self._ranges += unloaded

    def string(self, addr: int, limit: int = 512):
        """NUL-terminated text at `addr`, or None (not in the image, not text)."""
        for base, size, offset in self._ranges:
            if base <= addr < base + size:
                start = offset + (addr - base)
                stop = min(offset + size, start + limit)
                nul = self._data.find(b"\0", start, stop)
                if nul < 0:
                    return None
                text = self._data[start:nul].decode("utf-8", errors="replace")
                if any(ord(c) < 0x20 and c not in "\t\n\r" + SITE_SEP for c in text):
                    return None   # not a format string: wrong address or image
                return text
        return None


def format_record(rec: Record, strings: ElfStrings = None) -> str:
    """One output line. Without `strings`, the raw format pointer is printed."""
    args = " ".join("%#010x" % a for a in rec.args)
    if strings is None:
        return "inc=%3u t=%#010x fmt=%#010x %s" % (rec.inc, rec.ts, rec.fmt_ptr, args)
    text = strings.string(rec.fmt_ptr)
    if text is None:
        what = "<fmt %#010x?>" % rec.fmt_ptr
    elif SITE_SEP in text:
        site, fmt = text.split(SITE_SEP, 1)
        what = "%s %s" % (site, fmt)
    else:
        what = text
    return ("inc=%3u t=%#010x %s %s" % (rec.inc, rec.ts, what, args)).rstrip()


def _main(argv=None):
    import argparse

    ap = argparse.ArgumentParser(description="decode the connFWK dynlog frames of a console capture")
    ap.add_argument("capture", help="console capture (text) holding the 'DLF <hex>' frame lines")
    ap.add_argument("--ring", type=int, default=1024,
                    help="FWK_DBG_LOG_BUF_WORDS of the producer image (default 1024)")
    ap.add_argument("--elf", metavar="IMAGE",
                    help="producer image (ELF): print the format strings instead of their addresses")
    args = ap.parse_args(argv)
    strings = ElfStrings(args.elf) if args.elf else None
    parser = DynlogParser(args.ring)
    stats = {}
    with open(args.capture, "r", errors="replace") as handle:
        for frame in capture_frames(handle, stats):
            for ev in parser.feed(frame):
                if isinstance(ev, Lost):
                    print("LOST %u words" % ev.words)
                else:
                    print(format_record(ev, strings))
    if stats.get("bad", 0):
        print("BAD %u frames" % stats["bad"])
    return 0


if __name__ == "__main__":
    raise SystemExit(_main())
