#!/usr/bin/env python3
"""Seed the fuzz_hid corpus with the report descriptors from tests/hid_fixtures.h.

Usage: seed_hid.py <corpus_dir>
Harness input: [flags][desc_len u16 LE][descriptor][reports as [service][id][len][body]].
"""
import re
import sys
from pathlib import Path

FIXTURES = Path(__file__).resolve().parent.parent / "tests" / "hid_fixtures.h"

# A few reports per descriptor: keyboard keys, Fn + F8, consumer, mouse motion.
REPORTS = [
    bytes([0, 0, 8, 0x02, 0, 0x04, 0x05, 0, 0, 0, 0]),
    bytes([0, 1, 9, 0, 0, 0x41, 0, 0, 0, 0, 0, 1]),
    bytes([0, 2, 2, 0xCD, 0x00]),
    bytes([0, 3, 6, 0x01, 0xFF, 0x5F, 0x00, 0xFF, 0x02]),
    bytes([0, 4, 16, 0x02, 0x10] + [0] * 14),
    bytes([0, 5, 1, 0x02]),
]

# Magic Mouse 2 report 0x12 in multitouch mode: header, two touch records
# (start, then drag), as core/magic_mouse.h reads them.
MT_TOUCHES = [bytes([0x10, 0x00, 0x00, 40, 30, 0x54, 0x80, 0x30]),
              bytes([0x10, 0x00, 0x10, 40, 30, 0x94, 0x80, 0x40])]
REPORTS += [
    bytes([0, 0x12, 13 + 8]) + bytes([0x01, 0x05, 0x00, 0xFD, 0xFF]) + bytes(8) + MT_TOUCHES[0],
    bytes([0, 0x12, 13 + 16]) + bytes([0x00, 0, 0, 0, 0]) + bytes(8) + b"".join(MT_TOUCHES),
]


def main():
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    text = FIXTURES.read_text()
    for name, body in re.findall(r"static const uint8_t (\w+)\[\] = \{(.*?)\};", text, re.S):
        body = re.sub(r"//[^\n]*", "", body)
        desc = bytes(int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]+", body))
        for flags in (0, 2, 0x60):
            seed = bytes([flags]) + len(desc).to_bytes(2, "little") + desc + b"".join(REPORTS)
            (out / f"seed-{name}-{flags}").write_bytes(seed)


if __name__ == "__main__":
    main()
