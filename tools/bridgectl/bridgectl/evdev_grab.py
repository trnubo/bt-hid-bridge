"""Exclusive grab of the bridge's Linux input devices (EVIOCGRAB).

While grabbed, the kernel delivers the bridge's key and mouse events only to
us, not to the desktop. The selftest needs this: injected keys are real input,
and even "unused" keys like F13-F24 are bound on Linux (F20 mic mute, F21
touchpad toggle, ...). hidraw, which the selftest reads, is unaffected.
"""
from __future__ import annotations

import fcntl
import os
from pathlib import Path

EVIOCGRAB = 0x40044590  # _IOW('E', 0x90, int)


class GrabError(RuntimeError):
    pass


def _usb_device_dir(path: Path) -> Path | None:
    """Nearest ancestor of a sysfs input node that is the USB device."""
    for parent in [path, *path.parents]:
        if (parent / "idVendor").is_file():
            return parent
    return None


def find_event_nodes(vid: int, pid: int, serial: str | None = None,
                     sysfs: Path = Path("/sys/class/input"),
                     dev: Path = Path("/dev/input")) -> list:
    nodes = []
    for ev in sorted(sysfs.glob("event*")):
        usb = _usb_device_dir(ev.resolve())
        if usb is None:
            continue
        ids = ((usb / "idVendor").read_text().strip(), (usb / "idProduct").read_text().strip())
        if ids != (f"{vid:04x}", f"{pid:04x}"):
            continue
        if serial and (usb / "serial").read_text().strip() != serial:
            continue
        nodes.append(dev / ev.name)
    return nodes


class Grab:
    """Context manager holding the grab on every given event node."""

    def __init__(self, nodes: list, ioctl=fcntl.ioctl, opener=os.open, closer=os.close):
        self._nodes = nodes
        self._ioctl, self._open, self._close = ioctl, opener, closer
        self._fds: list = []

    def __enter__(self):
        if not self._nodes:
            raise GrabError("no input devices found for the bridge")
        try:
            for node in self._nodes:
                fd = self._open(str(node), os.O_RDONLY | os.O_NONBLOCK)
                self._fds.append(fd)
                self._ioctl(fd, EVIOCGRAB, 1)
        except PermissionError as e:
            self.__exit__(None, None, None)
            raise GrabError(f"cannot open {e.filename}: install the current udev rule "
                            "(tools/udev/60-bt-hid-bridge.rules) and replug the bridge") from e
        except OSError as e:
            self.__exit__(None, None, None)
            raise GrabError(f"cannot grab the bridge's input devices: {e}") from e
        return self

    def __exit__(self, *exc):
        for fd in self._fds:
            try:
                self._ioctl(fd, EVIOCGRAB, 0)
            except OSError:
                pass
            self._close(fd)
        self._fds = []
        return False
