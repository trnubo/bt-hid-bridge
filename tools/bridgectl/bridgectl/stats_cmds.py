"""bridgectl stats / bench: main-loop timing and per-device report counts (M4)."""
from __future__ import annotations

import json
import time

from . import proto


def _format(st: proto.Stats, status: proto.Status, dropped: int | None = None) -> str:
    secs = st.window_ms / 1000.0
    lines = [f"window        {secs:.1f} s",
             f"main loop     busy {st.busy_pct}%, longest pass {st.loop_max_us} us "
             f"({st.loops} passes, one per {st.loop_period_us:.0f} us)",
             f"kb queue max  {st.kbq_max} (states waiting for a USB poll; 8 = overflow)",
             f"ignored       {st.reports_ignored} reports (unused report IDs; expected)",
             f"dropped       {status.counters['reports_dropped'] if dropped is None else dropped}"
             " (input lost: must stay 0)",
             f"rate limited  {st.rate_limited} reports since boot (over 1000/s from one device)"]
    for i, (kind, reports) in enumerate(st.slots):
        if kind == 0:
            continue
        rate = f", {reports / secs:.1f}/s over the window" if dropped is not None and secs else ""
        lines.append(f"slot {i}        {proto.DEVICE_KINDS.get(kind, kind):<8} {reports} reports{rate}")
    return "\n".join(lines)


def _data(st: proto.Stats, status: proto.Status) -> dict:
    return {"window_ms": st.window_ms, "loops": st.loops, "busy_pct": st.busy_pct,
            "loop_period_us": round(st.loop_period_us, 1),
            "loop_max_us": st.loop_max_us, "kbq_max": st.kbq_max,
            "reports_ignored": st.reports_ignored, "rate_limited": st.rate_limited,
            "reports_dropped": status.counters["reports_dropped"],
            "slots": [{"kind": proto.DEVICE_KINDS.get(k, k), "reports": r} for k, r in st.slots]}


def cmd_stats(c, args) -> int:
    st = c.get_stats(reset=args.reset)
    status = c.get_status()
    print(json.dumps(_data(st, status), indent=2) if args.json else _format(st, status))
    return 0


def cmd_bench(c, args) -> int:
    """Measure while the user types on every connected device."""
    before = c.get_status().counters
    c.get_stats(reset=True)
    st0 = c.get_stats()
    base = {i: r for i, (_, r) in enumerate(st0.slots)}
    devices = sum(1 for k, _ in st0.slots if k in (2, 3))
    print(f"{devices} Bluetooth device(s) connected. Type fast on all of them for "
          f"{args.seconds} s...", flush=True)
    try:
        time.sleep(args.seconds)
    except KeyboardInterrupt:
        print("(stopped early)")
    st = c.get_stats()
    status = c.get_status()
    # A device that reconnected during the window restarted its count.
    st.slots = [(k, r - base.get(i, 0) if r >= base.get(i, 0) else r)
                for i, (k, r) in enumerate(st.slots)]
    dropped = status.counters["reports_dropped"] - before["reports_dropped"]
    st.reports_ignored -= st0.reports_ignored
    if args.json:
        data = _data(st, status)
        data["reports_dropped"] = dropped
        print(json.dumps(data, indent=2))
    else:
        print(_format(st, status, dropped))
    return 0 if dropped == 0 else 1


def add_parsers(sub) -> None:
    ps = sub.add_parser("stats", help="main-loop timing and per-device report counts")
    ps.add_argument("--reset", action="store_true", help="start a new measurement window")
    ps.set_defaults(fn=cmd_stats)
    pb = sub.add_parser("bench", help="measure while you type on all devices (M4 benchmark)")
    pb.add_argument("--seconds", type=int, default=30)
    pb.set_defaults(fn=cmd_bench)
