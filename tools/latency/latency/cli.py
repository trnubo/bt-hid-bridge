"""latency: drive the rig, run measurements, analyse them (LATENCY.md)."""
from __future__ import annotations

import argparse
import datetime
import platform
import random
import subprocess
import sys
from pathlib import Path

from . import analyse, cal, inputdev, measure, paths, stats
from .rig import Rig, RigError, find_port

BUS = {inputdev.BUS_USB: "usb", inputdev.BUS_BLUETOOTH: "bluetooth"}


def _rig(args) -> Rig:
    return Rig(args.port or find_port())


def cmd_devices(args) -> int:
    devs = inputdev.list_devices()
    for code in "WDB":
        nodes = paths.find_nodes(code, devs, args.kbd_name)
        print(f"path {code} ({paths.PATHS[code].title}): {', '.join(map(str, nodes)) or 'not present'}")
    if args.all:
        print()
        for d in devs:
            print(f"{d.node}  {BUS.get(d.bus, hex(d.bus)):<9} {d.vendor:04x}:{d.product:04x}  "
                  f"{d.name}  {d.phys}")
    return 0


def cmd_rig(args) -> int:
    with _rig(args) as rig:
        if args.action == "version":
            print(rig.version())
        elif args.action == "status":
            print(rig.status())
        elif args.action == "press":
            rig.press()
        elif args.action == "release":
            rig.release()
        elif args.action == "bootsel":
            rig.bootsel()
            print("rig restarting into its bootloader")
        elif args.action == "echo":
            rtt = []
            for _ in range(args.count):
                a, b = rig.echo()
                rtt.append((b - a) / 1e6)
            s = stats.summary(rtt)
            print(f"round trip over {s['n']}: median {s['median']:.3f} ms, p99 {s['p99']:.3f}, "
                  f"max {s['max']:.3f}")
    return 0


def cmd_calibrate(args) -> int:
    with _rig(args) as rig:
        version = rig.version()
        print("calibrating (about 20 s)...")
        c = rig.calibrate()
    summary = cal.summarise(c, args.relay, version)
    base = str(Path(args.out) / f"cal-{args.relay}-{datetime.date.today()}")
    Path(args.out).mkdir(parents=True, exist_ok=True)
    cal.save(base, c, summary)
    print(cal.text(summary))
    print(f"saved {base}.json and .csv")
    return 1 if c.timeouts else 0


def _conditions(args, rig_version: str, calib: dict | None, timing) -> dict:
    def run(cmd):
        try:
            return subprocess.run(cmd, capture_output=True, text=True, timeout=10).stdout.strip()
        except (OSError, subprocess.SubprocessError):
            return ""
    return {"date": datetime.datetime.now().isoformat(timespec="seconds"),
            "kernel": platform.release(), "bluez": run(["bluetoothctl", "--version"]),
            "bridge": run(["bridgectl", "--json", "info"]) if "B" in args.paths else "",
            "rig": rig_version, "calibration": calib, "mode": args.mode,
            "timing": measure.timing_dict(timing), "paths": args.paths, "kbd_name": args.kbd_name,
            "key": args.key, "note": args.note}


def cmd_run(args) -> int:
    timing = measure.IDLE if args.mode == "idle" else measure.ACTIVE
    samples = args.samples or (150 if args.mode == "idle" else 1000)
    calib = cal.load(args.cal) if args.cal else None
    run_id = datetime.datetime.now().strftime("%Y%m%d-%H%M%S") + f"-{args.mode}"
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    rng = random.Random()
    results = []
    with _rig(args) as rig:
        measure.write_header(out / f"{run_id}.json",
                             _conditions(args, rig.version(), calib, timing))
        done = {p: 0 for p in args.paths}
        while any(done[p] < samples for p in args.paths):
            for code in args.paths:
                n = min(args.block, samples - done[code])
                if n <= 0:
                    continue
                if len(args.paths) > 1 or done[code] == 0:
                    input(f"\n[{code}] {paths.PATHS[code].switch_to}\nPress Enter when ready... ")
                nodes = paths.find_nodes(code, inputdev.list_devices(), args.kbd_name)
                if not nodes:
                    print(f"path {code}: no input device found; check `latency devices`", file=sys.stderr)
                    return 1
                with inputdev.KeyWatch(nodes, args.key) as watch:
                    block = measure.run_block(rig, watch, code, run_id, done[code], n, timing, rng)
                misses = sum(s.miss for s in block)
                print(f"[{code}] samples {done[code]}..{done[code] + n - 1}: {misses} missed edge(s)")
                results += block
                done[code] += n
                measure.write_csv(out / f"{run_id}.csv", results)  # after every block
        rig.release()
    print(f"saved {out / run_id}.csv and .json")
    return 0


def cmd_analyse(args) -> int:
    groups = analyse.latencies(analyse.load_runs(args.csv), correct=not args.raw)
    print(analyse.table(groups))
    diffs = analyse.differences(groups)
    if diffs:
        print()
        print(diffs)
    if args.plots:
        files = analyse.plots(groups, Path(args.plots))
        print("\nplots: " + (", ".join(map(str, files)) if files
                             else "matplotlib not installed (pip install 'bhb-latency[plots]')"))
    return 0


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(prog="latency", description=__doc__)
    ap.add_argument("--port", help="rig serial port (default: found by USB product name)")
    sub = ap.add_subparsers(dest="command", required=True)
    pd = sub.add_parser("devices", help="input devices for each path (W, D, B)")
    pd.add_argument("--kbd-name", default="K10")
    pd.add_argument("--all", action="store_true", help="also list every input device")
    pd.set_defaults(fn=cmd_devices)
    pr = sub.add_parser("rig", help="talk to the rig directly")
    pr.add_argument("action", choices=["version", "status", "press", "release", "echo", "bootsel"])
    pr.add_argument("--count", type=int, default=200, help="echo: round trips to time")
    pr.set_defaults(fn=cmd_rig)
    pc = sub.add_parser("calibrate", help="time a relay in the jig (LATENCY.md §4)")
    pc.add_argument("--relay", required=True, help="label for the relay, e.g. key or jig")
    pc.add_argument("--out", default="latency-data")
    pc.set_defaults(fn=cmd_calibrate)
    pn = sub.add_parser("run", help="measure (LATENCY.md §7)")
    pn.add_argument("--paths", type=lambda s: [c for c in s.upper() if c in "WDB"], default=["B"],
                    help="paths to measure, interleaved in blocks, e.g. WDB (default B)")
    pn.add_argument("--mode", choices=["active", "idle"], default="active")
    pn.add_argument("--samples", type=int, help="per path (default 1000 active, 150 idle)")
    pn.add_argument("--block", type=int, default=200, help="samples per path before switching")
    pn.add_argument("--cal", help="relay calibration JSON for the key relay")
    pn.add_argument("--kbd-name", default="K10")
    pn.add_argument("--key", type=int, default=inputdev.KEY_F16, help="key code (default F16)")
    pn.add_argument("--note", default="", help="conditions: distance, battery, Wi-Fi, ...")
    pn.add_argument("--out", default="latency-data")
    pn.set_defaults(fn=cmd_run)
    pa = sub.add_parser("analyse", help="summarise runs")
    pa.add_argument("csv", nargs="+")
    pa.add_argument("--raw", action="store_true", help="no relay correction")
    pa.add_argument("--plots", help="directory for CDF / histogram PNGs")
    pa.set_defaults(fn=cmd_analyse)
    return ap


def main(argv=None) -> int:
    args = build_parser().parse_args(argv)
    try:
        return args.fn(args)
    except (RigError, OSError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        return 130
