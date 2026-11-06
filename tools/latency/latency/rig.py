"""The fixture Pico (rig/): one-byte commands over its USB serial port.

press/release/echo return (t_send, t_ack) on time.monotonic_ns(): the press
happened between them (LATENCY.md §1)."""
from __future__ import annotations

import os
import select
import termios
import time
import tty
from dataclasses import dataclass
from pathlib import Path

PRODUCT = "Latency rig"
ACK = b"K"


class RigError(RuntimeError):
    pass


def find_port(sysfs: Path = Path("/sys/class/tty"), dev: Path = Path("/dev")) -> Path:
    """The rig's tty, found by its USB product string (ttyACM0 may be anything)."""
    found = []
    for tty_dir in sorted(sysfs.glob("ttyACM*")):
        usb = (tty_dir / "device").resolve().parent
        product = usb / "product"
        if product.is_file() and product.read_text().strip() == PRODUCT:
            found.append(dev / tty_dir.name)
    if not found:
        raise RigError("latency rig not found (is it plugged in and running rig firmware?)")
    if len(found) > 1:
        raise RigError(f"several rigs found: {', '.join(map(str, found))}; use --port")
    return found[0]


@dataclass
class Calibration:
    on_us: list   # per cycle; -1 = timed out
    off_us: list
    cycles: int
    timeouts: int


class Rig:
    def __init__(self, port: Path | str, clock=time.monotonic_ns):
        self._clock = clock
        self.fd = os.open(str(port), os.O_RDWR | os.O_NOCTTY)
        try:
            tty.setraw(self.fd)
            attrs = termios.tcgetattr(self.fd)
            attrs[3] &= ~termios.ECHO
            termios.tcsetattr(self.fd, termios.TCSANOW, attrs)
        except termios.error:
            pass  # a pipe in tests
        self._drain()

    def close(self) -> None:
        os.close(self.fd)

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()
        return False

    def _drain(self) -> None:
        while select.select([self.fd], [], [], 0)[0]:
            if not os.read(self.fd, 256):
                break

    def _read(self, timeout_s: float) -> bytes:
        r, _, _ = select.select([self.fd], [], [], timeout_s)
        if not r:
            raise RigError("no reply from the rig")
        data = os.read(self.fd, 4096)
        if not data:
            raise RigError("rig disconnected")
        return data

    def _bracket(self, cmd: bytes) -> tuple[int, int]:
        t_send = self._clock()
        os.write(self.fd, cmd)
        reply = self._read(0.5)
        t_ack = self._clock()
        if reply[:1] != ACK:
            raise RigError(f"unexpected reply {reply!r} to {cmd!r}")
        return t_send, t_ack

    def press(self) -> tuple[int, int]:
        return self._bracket(b"P")

    def release(self) -> tuple[int, int]:
        return self._bracket(b"R")

    def echo(self) -> tuple[int, int]:
        return self._bracket(b"E")

    def _line_cmd(self, cmd: bytes) -> str:
        os.write(self.fd, cmd)
        buf = b""
        while not buf.endswith(b"\n"):
            buf += self._read(1.0)
        return buf.decode("ascii", "replace").strip()

    def version(self) -> str:
        return self._line_cmd(b"V")

    def status(self) -> str:
        return self._line_cmd(b"S")

    def bootsel(self) -> None:
        os.write(self.fd, b"B")

    def calibrate(self, timeout_s: float = 60.0) -> Calibration:
        """Times the jig relay (LATENCY.md §4): ~1000 cycles, about 20 s."""
        os.write(self.fd, b"C")
        buf = b""
        deadline = time.monotonic() + timeout_s
        while not buf.endswith(b"\nK"):
            if time.monotonic() > deadline:
                raise RigError("calibration didn't finish")
            buf += self._read(max(0.1, deadline - time.monotonic()))
        on, off, cycles, timeouts = [], [], 0, 0
        for line in buf[:-1].decode("ascii").splitlines():
            parts = line.split()
            if parts[:1] == ["s"] and len(parts) == 3:
                on.append(int(parts[1]))
                off.append(int(parts[2]))
            elif parts[:1] == ["done"] and len(parts) == 3:
                cycles, timeouts = int(parts[1]), int(parts[2])
        if cycles != len(on):
            raise RigError(f"calibration reported {cycles} cycles, got {len(on)}")
        return Calibration(on, off, cycles, timeouts)
