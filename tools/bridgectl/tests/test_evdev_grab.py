"""Finding and grabbing the bridge's evdev nodes, against a fake sysfs."""
import os

import pytest

from bridgectl.evdev_grab import EVIOCGRAB, Grab, GrabError, find_event_nodes


def make_sysfs(tmp_path):
    devices = tmp_path / "devices"
    for name, vid, pid, serial, events in [
        ("1-1", "2e8a", "ff01", "ABC", ["event5", "event20"]),
        ("1-2", "046d", "c52b", "X", ["event3"]),
        ("1-3", "2e8a", "ff01", "OTHER", ["event9"]),
    ]:
        usb = devices / name
        usb.mkdir(parents=True)
        (usb / "idVendor").write_text(vid + "\n")
        (usb / "idProduct").write_text(pid + "\n")
        (usb / "serial").write_text(serial + "\n")
        for ev in events:
            node = usb / f"{name}:1.0" / "input" / ev
            node.mkdir(parents=True)
    cls = tmp_path / "class"
    cls.mkdir()
    for ev in (devices).rglob("event*"):
        (cls / ev.name).symlink_to(ev)
    (cls / "event1").symlink_to(tmp_path)  # not a USB device
    return cls


def test_find_nodes_by_ids_and_serial(tmp_path):
    cls = make_sysfs(tmp_path)
    dev = tmp_path / "dev"
    assert find_event_nodes(0x2E8A, 0xFF01, sysfs=cls, dev=dev) == [
        dev / "event20", dev / "event5", dev / "event9"]
    assert find_event_nodes(0x2E8A, 0xFF01, "ABC", sysfs=cls, dev=dev) == [
        dev / "event20", dev / "event5"]


def test_grab_and_release():
    calls = []
    opened = iter([10, 11])
    with Grab(["a", "b"], ioctl=lambda fd, req, v: calls.append((fd, req, v)),
              opener=lambda p, f: next(opened), closer=lambda fd: calls.append(("close", fd))):
        assert calls == [(10, EVIOCGRAB, 1), (11, EVIOCGRAB, 1)]
    assert calls[2:] == [(10, EVIOCGRAB, 0), ("close", 10), (11, EVIOCGRAB, 0), ("close", 11)]


def test_permission_error_explains_udev_and_releases():
    closed = []

    def opener(path, flags):
        if path == "b":
            raise PermissionError(13, "Permission denied", path)
        return 7

    with pytest.raises(GrabError, match="udev rule"):
        with Grab(["a", "b"], ioctl=lambda *a: None, opener=opener, closer=closed.append):
            pass
    assert closed == [7]


def test_no_nodes_is_an_error():
    with pytest.raises(GrabError):
        with Grab([]):
            pass
