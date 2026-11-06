"""Relay calibration results (LATENCY.md §4): saved per relay, applied to runs."""
from __future__ import annotations

import csv
import json

from . import stats


def summarise(cal, label: str, rig_version: str) -> dict:
    on = [v for v in cal.on_us if v >= 0]
    off = [v for v in cal.off_us if v >= 0]
    return {"relay": label, "rig": rig_version, "cycles": cal.cycles, "timeouts": cal.timeouts,
            "t_on_us": stats.summary(on) if on else None,
            "t_off_us": stats.summary(off) if off else None}


def save(base: str, cal, summary: dict) -> None:
    with open(base + ".json", "w") as f:
        json.dump(summary, f, indent=2)
        f.write("\n")
    with open(base + ".csv", "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["cycle", "t_on_us", "t_off_us"])
        for i, (a, b) in enumerate(zip(cal.on_us, cal.off_us)):
            w.writerow([i, a, b])


def load(path: str) -> dict:
    with open(path) as f:
        return json.load(f)


def relay_ns(summary: dict | None, edge: str) -> float:
    """Mean switching time to take off a press (turn-on) or release (turn-off)."""
    if not summary:
        return 0.0
    part = summary.get("t_on_us" if edge == "press" else "t_off_us")
    return part["mean"] * 1000 if part else 0.0


def text(s: dict) -> str:
    lines = [f"relay {s['relay']}: {s['cycles']} cycles, {s['timeouts']} timed out"]
    for key, what in (("t_on_us", "turn-on "), ("t_off_us", "turn-off")):
        v = s[key]
        if v:
            lines.append(f"  {what} mean {v['mean']:.1f} us, sd {v['sd']:.1f}, "
                         f"min {v['min']}, median {v['median']:.0f}, max {v['max']}")
    return "\n".join(lines)
