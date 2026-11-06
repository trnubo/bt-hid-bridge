"""Summary statistics and bootstrap confidence intervals (no numpy)."""
from __future__ import annotations

import math
import random
import statistics


def percentile(xs: list, p: float) -> float:
    """Linear interpolation between closest ranks (numpy's default)."""
    if not xs:
        raise ValueError("no data")
    s = sorted(xs)
    k = (len(s) - 1) * p / 100
    lo, hi = math.floor(k), math.ceil(k)
    return s[lo] + (s[hi] - s[lo]) * (k - lo)


def summary(xs: list) -> dict:
    return {"n": len(xs), "median": percentile(xs, 50), "p95": percentile(xs, 95),
            "p99": percentile(xs, 99), "max": max(xs), "min": min(xs),
            "mean": statistics.fmean(xs), "sd": statistics.stdev(xs) if len(xs) > 1 else 0.0}


def bootstrap_median_diff(a: list, b: list, n: int = 2000, seed: int = 1) -> tuple:
    """median(a) - median(b) with a 95% percentile bootstrap interval."""
    rng = random.Random(seed)
    diffs = []
    for _ in range(n):
        ra = [a[rng.randrange(len(a))] for _ in a]
        rb = [b[rng.randrange(len(b))] for _ in b]
        diffs.append(percentile(ra, 50) - percentile(rb, 50))
    return percentile(a, 50) - percentile(b, 50), percentile(diffs, 2.5), percentile(diffs, 97.5)
