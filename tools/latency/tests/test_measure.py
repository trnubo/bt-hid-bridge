import random

import pytest

from latency import analyse, cal, measure, stats
from latency.rig import Rig
from fakes import FakeKeyboard, FakeRig

FAST = measure.Timing(gap_ms=(0, 1), hold_ms=(0, 1))


@pytest.fixture
def setup():
    kbd = FakeKeyboard(delay_ns=3_000_000)
    rig = FakeRig(on_press=kbd.on_press)
    yield kbd, rig
    rig.close()


def test_run_block_times_each_edge(setup):
    kbd, fake = setup
    with Rig(fake.port) as rig, kbd.watch() as watch:
        samples = measure.run_block(rig, watch, "B", "r1", 0, 5, FAST, random.Random(1))
    assert [(s.sample, s.edge) for s in samples][:2] == [(0, "press"), (0, "release")]
    assert len(samples) == 10 and not any(s.miss for s in samples)
    for s in samples:
        lo, hi, mid = s.latency()
        assert lo <= mid <= hi
        assert 2.0e6 < mid < 10e6  # ~3 ms after the command, give or take the round trip


def test_misses_are_recorded(setup, monkeypatch):
    kbd, fake = setup
    kbd.drop = lambda press: press  # presses never arrive
    monkeypatch.setattr(measure, "MISS_TIMEOUT_NS", 30_000_000)
    with Rig(fake.port) as rig, kbd.watch() as watch:
        samples = measure.run_block(rig, watch, "D", "r1", 0, 2, FAST, random.Random(1))
    assert [s.miss for s in samples] == [True, False, True, False]
    assert samples[0].latency() == (None, None, None)


def test_relay_correction():
    s = measure.Sample("B", "r", 0, "press", 1000, 3000, 10000, False)
    assert s.latency() == (7000, 9000, 8000)
    assert s.latency(500) == (6500, 8500, 7500)


def test_csv_round_trip_and_analysis(tmp_path):
    rng = random.Random(4)
    samples = []
    for path, base in (("D", 8e6), ("B", 9e6)):
        for i in range(300):
            for edge in ("press", "release"):
                t_send = i * 10**9
                t_ack = t_send + 1_000_000
                t_event = int(t_ack + base + rng.gauss(0, 1e6))
                samples.append(measure.Sample(path, "r", i, edge, t_send, t_ack, t_event, False))
    samples.append(measure.Sample("B", "r", 300, "press", 0, 1, None, True))
    csv_path = tmp_path / "r.csv"
    measure.write_csv(csv_path, samples)
    measure.write_header(tmp_path / "r.json", {"calibration": {
        "t_on_us": {"mean": 800.0}, "t_off_us": {"mean": 100.0}}})
    back = measure.read_csv(csv_path)
    assert back == samples
    groups = analyse.latencies(analyse.load_runs([csv_path]))
    assert groups[("B", "press")]["misses"] == 1
    b = stats.percentile(groups[("B", "press")]["ms"], 50)
    assert b == pytest.approx(9.5 - 0.8, abs=0.3)  # mid = ack + half rtt; minus turn-on
    text = analyse.table(groups)
    assert text.splitlines()[2].startswith("D    press")
    diffs = analyse.differences(groups)
    assert "B - D press" in diffs
    d = float(diffs.splitlines()[0].split("median")[1].split("ms")[0])
    assert d == pytest.approx(1.0 - 0.7 * 0, abs=0.4)


def test_cal_summary():
    from latency.rig import Calibration
    c = Calibration([800, 820, -1], [90, 110, 100], 3, 1)
    s = cal.summarise(c, "key", "v")
    assert s["t_on_us"]["n"] == 2 and s["t_on_us"]["mean"] == 810
    assert cal.relay_ns(s, "press") == 810_000 and cal.relay_ns(s, "release") == 100_000
    assert cal.relay_ns(None, "press") == 0
    assert "turn-on  mean 810.0 us" in cal.text(s)


def test_percentile_and_bootstrap():
    assert stats.percentile([1, 2, 3, 4], 50) == 2.5
    assert stats.percentile([5], 99) == 5
    a = [10 + (i % 7) * 0.1 for i in range(200)]
    b = [9 + (i % 5) * 0.1 for i in range(200)]
    d, lo, hi = stats.bootstrap_median_diff(a, b, n=300)
    assert lo <= d <= hi and d == pytest.approx(1.1, abs=0.2)
