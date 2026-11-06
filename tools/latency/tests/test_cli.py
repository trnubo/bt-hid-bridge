import json

from latency import cli, inputdev, measure, paths
from fakes import FakeKeyboard, FakeRig


def test_run_then_analyse(tmp_path, monkeypatch, capsys):
    kbd = FakeKeyboard(delay_ns=4_000_000)
    rig = FakeRig(on_press=kbd.on_press)
    monkeypatch.setattr(measure, "ACTIVE", measure.Timing(gap_ms=(0, 1), hold_ms=(0, 1)))
    monkeypatch.setattr(paths, "find_nodes", lambda code, devs, name: ["fake"])
    monkeypatch.setattr(inputdev, "list_devices", lambda: [])
    real = inputdev.KeyWatch
    monkeypatch.setattr(inputdev, "KeyWatch", lambda nodes, key: real(
        ["fake"], key, opener=lambda *_: __import__("os").dup(kbd.r), ioctl=lambda *_: None))
    prompts = []
    monkeypatch.setattr("builtins.input", lambda text: prompts.append(text) or "")
    try:
        assert cli.main(["--port", rig.port, "run", "--paths", "db", "--samples", "6",
                         "--block", "3", "--out", str(tmp_path), "--note", "1 m"]) == 0
    finally:
        rig.close()
    assert len(prompts) == 4 and "Fn+1" in prompts[0] and "Fn+2" in prompts[1]  # D, B, D, B
    assert rig.received.endswith(b"R")  # released at the end
    csv_file = next(tmp_path.glob("*.csv"))
    header = json.loads(csv_file.with_suffix(".json").read_text())
    assert header["paths"] == ["D", "B"] and header["note"] == "1 m"
    samples = measure.read_csv(csv_file)
    assert len(samples) == 24 and not any(s.miss for s in samples)
    capsys.readouterr()
    assert cli.main(["analyse", str(csv_file)]) == 0
    out = capsys.readouterr().out
    assert "D    press" in out and "B - D press" in out


def test_devices_lists_paths(monkeypatch, capsys):
    monkeypatch.setattr(inputdev, "list_devices", lambda: [])
    assert cli.main(["devices"]) == 0
    assert "path B (bridge): not present" in capsys.readouterr().out
