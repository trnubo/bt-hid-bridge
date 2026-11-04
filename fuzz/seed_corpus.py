#!/usr/bin/env python3
"""Seed the fuzz_config corpus from the protocol test vectors.

Usage: seed_corpus.py <test_vectors.json> <corpus_dir>
The harness's first byte selects the path: even = config frame, odd = LED report.
"""
import json
import sys
from pathlib import Path


def main():
    vectors = json.loads(Path(sys.argv[1]).read_text())
    out = Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    seeds = [bytes.fromhex(f["bytes"]) for f in vectors["frames"] + vectors["decode_errors"]]
    seeds += [bytes([1, 7, 2]) + bytes.fromhex(s["request"]) for s in vectors["set_setting"]]
    for i, seed in enumerate(seeds):
        (out / f"seed-frame-{i:02d}").write_bytes(b"\x00" + seed)
    # INJECT scripts: connect, then each vector's request.
    connect = bytes([1, 1])
    for i, inj in enumerate(vectors["inject"]):
        req = bytes.fromhex(inj["request"])
        (out / f"seed-inject-{i:02d}").write_bytes(b"\x02" + connect + bytes([len(req)]) + req)
    for i, led in enumerate([bytes([0, 0, 0x02]), bytes([1, 1, 0x1F]), bytes([1, 3])]):
        (out / f"seed-led-{i:02d}").write_bytes(b"\x01" + led)


if __name__ == "__main__":
    main()
