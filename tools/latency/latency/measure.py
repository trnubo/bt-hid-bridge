"""One run: press and release the test key through the rig, timing each edge
against the input event's kernel timestamp (LATENCY.md §1, §6)."""
from __future__ import annotations

import csv
import json
import random
import time
from dataclasses import asdict, dataclass

MISS_TIMEOUT_NS = 500_000_000
COLUMNS = ["path", "run_id", "sample", "edge", "t_send", "t_ack", "t_event",
           "latency_min", "latency_max", "latency_mid", "miss"]


@dataclass
class Sample:
    path: str
    run_id: str
    sample: int
    edge: str        # "press" or "release"
    t_send: int      # ns, CLOCK_MONOTONIC
    t_ack: int
    t_event: int | None
    miss: bool

    def latency(self, relay_ns: float = 0.0) -> tuple:
        """(min, max, mid) in ns with the relay's switching time taken off,
        or (None, None, None) for a miss."""
        if self.t_event is None:
            return None, None, None
        lo = self.t_event - self.t_ack - relay_ns
        hi = self.t_event - self.t_send - relay_ns
        return lo, hi, (lo + hi) / 2

    def row(self) -> list:
        lo, hi, mid = self.latency()
        return [self.path, self.run_id, self.sample, self.edge, self.t_send, self.t_ack,
                "" if self.t_event is None else self.t_event,
                "" if lo is None else lo, "" if hi is None else hi,
                "" if mid is None else mid, int(self.miss)]


@dataclass
class Timing:
    gap_ms: tuple = (150, 400)   # random gap before each press (LATENCY.md §7.2)
    hold_ms: tuple = (40, 100)   # random hold before the release
    miss_ns: int = MISS_TIMEOUT_NS


ACTIVE = Timing()
IDLE = Timing(gap_ms=(5000, 30000))


def one_edge(rig, watch, press: bool) -> tuple:
    watch.drain()
    t_send, t_ack = rig.press() if press else rig.release()
    t_event = watch.wait(1 if press else 0, t_ack + MISS_TIMEOUT_NS)
    return t_send, t_ack, t_event


def run_block(rig, watch, path: str, run_id: str, first: int, count: int, timing: Timing,
              rng: random.Random, sleep=time.sleep, on_sample=None) -> list:
    """`count` press/release pairs; misses are recorded, not raised."""
    out = []
    for i in range(first, first + count):
        sleep(rng.uniform(*timing.gap_ms) / 1000)
        for press in (True, False):
            t_send, t_ack, t_event = one_edge(rig, watch, press)
            s = Sample(path, run_id, i, "press" if press else "release", t_send, t_ack, t_event,
                       t_event is None)
            out.append(s)
            if on_sample:
                on_sample(s)
            if press:
                sleep(rng.uniform(*timing.hold_ms) / 1000)
    return out


def write_csv(path, samples: list) -> None:
    with open(path, "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(COLUMNS)
        for s in samples:
            w.writerow(s.row())


def read_csv(path) -> list:
    out = []
    with open(path, newline="") as f:
        for r in csv.DictReader(f):
            out.append(Sample(r["path"], r["run_id"], int(r["sample"]), r["edge"],
                              int(r["t_send"]), int(r["t_ack"]),
                              int(r["t_event"]) if r["t_event"] else None, r["miss"] == "1"))
    return out


def write_header(path, conditions: dict) -> None:
    with open(path, "w") as f:
        json.dump(conditions, f, indent=2)
        f.write("\n")


def read_header(path) -> dict:
    with open(path) as f:
        return json.load(f)


def timing_dict(t: Timing) -> dict:
    return asdict(t)
