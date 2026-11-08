import os
import struct
import time

from latency import inputdev, paths
from fakes import event


def make_dev(root, n, name, bus, vid, pid):
    d = root / "sys" / f"event{n}" / "device"
    (d / "id").mkdir(parents=True)
    (d / "name").write_text(name + "\n")
    (d / "phys").write_text("phys\n")
    (d / "id" / "bustype").write_text(f"{bus:04x}\n")
    (d / "id" / "vendor").write_text(f"{vid:04x}\n")
    (d / "id" / "product").write_text(f"{pid:04x}\n")


def test_paths_select_the_right_nodes(tmp_path):
    make_dev(tmp_path, 3, "Keychron Keychron K10 Pro", 0x03, 0x3434, 0x0A30)
    make_dev(tmp_path, 4, "Keychron K10 Pro", 0x05, 0x3434, 0x0A30)
    make_dev(tmp_path, 10, "BT HID Bridge Keyboard", 0x03, 0x2E8A, 0xFF01)
    make_dev(tmp_path, 11, "BT HID Bridge NKRO", 0x03, 0x2E8A, 0xFF01)
    make_dev(tmp_path, 12, "Some Mouse", 0x03, 0x1234, 0x5678)
    devs = inputdev.list_devices(tmp_path / "sys", tmp_path / "dev")
    assert [d.node.name for d in devs] == ["event3", "event4", "event10", "event11", "event12"]
    names = lambda code: [n.name for n in paths.find_nodes(code, devs)]
    assert names("W") == ["event3"]
    assert names("D") == ["event4"]
    assert names("B") == ["event10", "event11"]


def test_parse_events():
    data = event(1_500_000_000, 1, 186, 1) + event(1_500_001_000, 0, 0, 0)
    assert inputdev.parse_events(data) == [(1_500_000_000, 1, 186, 1), (1_500_001_000, 0, 0, 0)]


def test_watch_sets_clock_and_grab_and_waits():
    r, w = os.pipe()
    os.set_blocking(r, False)
    calls = []
    watch = inputdev.KeyWatch(["x"], opener=lambda *_: os.dup(r),
                              ioctl=lambda fd, req, arg: calls.append((req, arg)))
    assert calls == [(inputdev.EVIOCSCLOCKID, struct.pack("i", 1)), (inputdev.EVIOCGRAB, 1)]
    now = time.monotonic_ns() // 1000 * 1000  # events carry microseconds
    os.write(w, event(now, 1, 30, 1) + event(now + 1000, 1, 186, 2) + event(now + 2000, 1, 186, 1))
    assert watch.wait(1, now + 10**9) == now + 2000  # other key and auto-repeat skipped
    assert watch.wait(0, time.monotonic_ns() + 20_000_000) is None
    os.write(w, event(now, 1, 186, 0))
    watch.drain()
    assert watch.wait(0, time.monotonic_ns() + 20_000_000) is None  # drained
    watch.close()
    assert calls[-1] == (inputdev.EVIOCGRAB, 0)
