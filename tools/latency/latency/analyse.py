"""Run analysis (LATENCY.md §6 "Analysis"): per path and edge, latency
statistics after relay correction, B - D and B - W with bootstrap 95%
confidence intervals, and optional CDF / histogram plots."""
from __future__ import annotations

from collections import defaultdict
from pathlib import Path

from . import cal, measure, stats

PATH_ORDER = "WDB"


def load_runs(csv_paths: list) -> list:
    """[(header, samples)]; the header is the run's JSON next to its CSV."""
    runs = []
    for p in map(Path, csv_paths):
        header = p.with_suffix(".json")
        runs.append((measure.read_header(header) if header.exists() else {}, measure.read_csv(p)))
    return runs


def latencies(runs: list, correct: bool = True) -> dict:
    """{(path, edge): {"ms": [latency_mid ms], "misses": n, "rtt_ms": [t_ack - t_send]}}."""
    out = defaultdict(lambda: {"ms": [], "misses": 0, "rtt_ms": []})
    for header, samples in runs:
        calib = header.get("calibration") if correct else None
        for s in samples:
            g = out[(s.path, s.edge)]
            g["rtt_ms"].append((s.t_ack - s.t_send) / 1e6)
            if s.miss:
                g["misses"] += 1
                continue
            g["ms"].append(s.latency(cal.relay_ns(calib, s.edge))[2] / 1e6)
    return out


def table(groups: dict) -> str:
    head = f"{'path':<5}{'edge':<9}{'n':>6}{'miss':>6}{'median':>9}{'p95':>8}{'p99':>8}{'max':>8}" \
           f"{'mean':>8}{'sd':>7}{'±rtt/2':>8}"
    lines = [head, "-" * len(head)]
    for path in sorted({k[0] for k in groups}, key=lambda c: PATH_ORDER.find(c) if c in PATH_ORDER else 99):
        for edge in ("press", "release"):
            g = groups.get((path, edge))
            if not g:
                continue
            half_rtt = stats.percentile(g["rtt_ms"], 50) / 2 if g["rtt_ms"] else 0
            if not g["ms"]:
                lines.append(f"{path:<5}{edge:<9}{0:>6}{g['misses']:>6}  (all missed)")
                continue
            s = stats.summary(g["ms"])
            lines.append(f"{path:<5}{edge:<9}{s['n']:>6}{g['misses']:>6}{s['median']:>9.2f}"
                         f"{s['p95']:>8.2f}{s['p99']:>8.2f}{s['max']:>8.2f}{s['mean']:>8.2f}"
                         f"{s['sd']:>7.2f}{half_rtt:>8.2f}")
    return "\n".join(lines) + "\n(ms; latency_mid after relay correction)"


def differences(groups: dict) -> str:
    lines = []
    for other in ("D", "W"):
        for edge in ("press", "release"):
            b, o = groups.get(("B", edge)), groups.get((other, edge))
            if not b or not o or not b["ms"] or not o["ms"]:
                continue
            d, lo, hi = stats.bootstrap_median_diff(b["ms"], o["ms"])
            lines.append(f"B - {other} {edge:<8} median {d:+.2f} ms  (95% CI {lo:+.2f} .. {hi:+.2f})")
    return "\n".join(lines)


def plots(groups: dict, out_dir: Path) -> list:
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError:
        return []
    out_dir.mkdir(parents=True, exist_ok=True)
    written = []
    for edge in ("press", "release"):
        series = [(p, sorted(groups[(p, edge)]["ms"])) for p in PATH_ORDER
                  if (p, edge) in groups and groups[(p, edge)]["ms"]]
        if not series:
            continue
        fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(11, 4))
        for p, xs in series:
            ax1.plot(xs, [(i + 1) / len(xs) for i in range(len(xs))], label=p)
            ax2.hist(xs, bins=60, alpha=0.5, label=p)
        ax1.set(title=f"{edge}: CDF", xlabel="latency (ms)", ylabel="fraction")
        ax2.set(title=f"{edge}: histogram", xlabel="latency (ms)", ylabel="samples")
        ax1.legend()
        ax2.legend()
        fig.tight_layout()
        f = out_dir / f"latency-{edge}.png"
        fig.savefig(f, dpi=120)
        plt.close(fig)
        written.append(f)
    return written
