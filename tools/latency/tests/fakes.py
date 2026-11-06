"""A simulated rig on a pseudo-terminal, and a keyboard that turns its
presses into input events after a set delay."""
from __future__ import annotations

import os
import threading
import time

from latency import inputdev


class FakeRig:
    """Answers the rig protocol on the master side of a pty."""

    def __init__(self, calibration=None, on_press=None):
        self.master, self._slave = os.openpty()  # keep the slave open: else reads fail (EIO)
        self.port = os.ttyname(self._slave)
        self.calibration = calibration or [(800, 90), (820, 95), (790, 100)]
        self.on_press = on_press  # called with True/False on P/R
        self.pressed = False
        self.received = b""
        self._stop = False
        self._t = threading.Thread(target=self._serve, daemon=True)
        self._t.start()

    def _send(self, data: bytes) -> None:
        os.write(self.master, data)

    def _serve(self) -> None:
        while not self._stop:
            try:
                data = os.read(self.master, 64)
            except OSError:
                return
            for c in data:
                self.received += bytes([c])
                ch = chr(c)
                if ch in "PR":
                    self.pressed = ch == "P"
                    if self.on_press:
                        self.on_press(self.pressed)
                    self._send(b"K")
                elif ch == "E":
                    self._send(b"K")
                elif ch == "V":
                    self._send(b"latency-rig 0.1.0 (test)\n")
                elif ch == "S":
                    self._send(f"pressed {int(self.pressed)} auto_releases 0\n".encode())
                elif ch == "C":
                    lines = "".join(f"s {a} {b}\n" for a, b in self.calibration)
                    timeouts = sum(a < 0 or b < 0 for a, b in self.calibration)
                    self._send(f"{lines}done {len(self.calibration)} {timeouts}\nK".encode())

    def close(self) -> None:
        self._stop = True
        os.close(self.master)
        os.close(self._slave)


def event(t_ns: int, typ: int, code: int, value: int) -> bytes:
    return inputdev.EVENT.pack(t_ns // 1_000_000_000, (t_ns % 1_000_000_000) // 1000, typ, code, value)


class FakeKeyboard:
    """A pipe standing in for an event node: rig presses become F24 events
    `delay_ns` later (kernel timestamp), unless `drop` says to miss."""

    def __init__(self, delay_ns: int = 3_000_000, drop=lambda press: False):
        self.r, self.w = os.pipe()
        os.set_blocking(self.r, False)
        self.delay_ns, self.drop = delay_ns, drop

    def on_press(self, press: bool) -> None:
        if self.drop(press):
            return
        t = time.monotonic_ns() + self.delay_ns
        os.write(self.w, event(t, inputdev.EV_KEY, inputdev.KEY_F24, 1 if press else 0) +
                 event(t, 0, 0, 0))

    def watch(self):
        return inputdev.KeyWatch(["fake"], opener=lambda *_: os.dup(self.r),
                                 ioctl=lambda *_: None)
