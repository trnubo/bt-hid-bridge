"""Linux input devices, read directly (no python-evdev): find a path's event
nodes in sysfs, grab them, put their timestamps on CLOCK_MONOTONIC, and wait
for one key's press or release with the kernel's timestamp."""
from __future__ import annotations

import fcntl
import os
import select
import struct
import time
from dataclasses import dataclass
from pathlib import Path

EVIOCGRAB = 0x40044590      # _IOW('E', 0x90, int)
EVIOCSCLOCKID = 0x400445A0  # _IOW('E', 0xa0, int)
CLOCK_MONOTONIC = 1
EV_KEY = 1
KEY_F24 = 194
BUS_USB = 0x03
BUS_BLUETOOTH = 0x05

EVENT = struct.Struct("@llHHi")  # struct input_event: timeval, type, code, value


@dataclass
class InputDev:
    node: Path       # /dev/input/eventN
    name: str
    phys: str
    uniq: str
    bus: int
    vendor: int
    product: int


def _read(p: Path) -> str:
    try:
        return p.read_text().strip()
    except OSError:
        return ""


def list_devices(sysfs: Path = Path("/sys/class/input"), dev: Path = Path("/dev/input")) -> list:
    out = []
    for ev in sorted(sysfs.glob("event*"), key=lambda p: int(p.name[5:] or 0)):
        d = ev / "device"
        ident = d / "id"
        out.append(InputDev(dev / ev.name, _read(d / "name"), _read(d / "phys"), _read(d / "uniq"),
                            int(_read(ident / "bustype") or "0", 16),
                            int(_read(ident / "vendor") or "0", 16),
                            int(_read(ident / "product") or "0", 16)))
    return out


def select_devices(devs: list, *, name: str | None = None, bus: int | None = None,
                   vid: int | None = None, pid: int | None = None) -> list:
    def ok(d: InputDev) -> bool:
        return ((name is None or name.lower() in d.name.lower()) and
                (bus is None or d.bus == bus) and
                (vid is None or d.vendor == vid) and (pid is None or d.product == pid))
    return [d for d in devs if ok(d)]


def parse_events(data: bytes) -> list:
    """[(t_ns, type, code, value)] from raw input_event structs."""
    out = []
    for off in range(0, len(data) - EVENT.size + 1, EVENT.size):
        sec, usec, typ, code, value = EVENT.unpack_from(data, off)
        out.append((sec * 1_000_000_000 + usec * 1000, typ, code, value))
    return out


class KeyWatch:
    """Grabbed event nodes, timestamps on CLOCK_MONOTONIC."""

    def __init__(self, nodes: list, key: int = KEY_F24, opener=os.open, ioctl=fcntl.ioctl,
                 clock=time.monotonic_ns):
        self.key = key
        self._ioctl, self._clock = ioctl, clock
        self.fds = []
        try:
            for node in nodes:
                fd = opener(str(node), os.O_RDONLY | os.O_NONBLOCK)
                self.fds.append(fd)
                ioctl(fd, EVIOCSCLOCKID, struct.pack("i", CLOCK_MONOTONIC))
                ioctl(fd, EVIOCGRAB, 1)
        except BaseException:
            self.close()
            raise

    def close(self) -> None:
        for fd in self.fds:
            try:
                self._ioctl(fd, EVIOCGRAB, 0)
            except OSError:
                pass
            os.close(fd)
        self.fds = []

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()
        return False

    def drain(self) -> None:
        """Discards anything pending (so a late event can't count as the next)."""
        for fd in self.fds:
            try:
                while os.read(fd, EVENT.size * 64):
                    pass
            except BlockingIOError:
                pass

    def wait(self, value: int, deadline_ns: int) -> int | None:
        """Kernel timestamp of the watched key going to `value` (1 down, 0 up),
        or None if the deadline passes first. Auto-repeat (2) is ignored."""
        while True:
            left = (deadline_ns - self._clock()) / 1e9
            if left <= 0:
                return None
            ready, _, _ = select.select(self.fds, [], [], left)
            for fd in ready:
                try:
                    data = os.read(fd, EVENT.size * 64)
                except BlockingIOError:
                    continue
                for t, typ, code, val in parse_events(data):
                    if typ == EV_KEY and code == self.key and val == value:
                        return t
