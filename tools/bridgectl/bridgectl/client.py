"""Request/response client over any transport with write(frame) / read(timeout_ms)."""
from __future__ import annotations

import time
from collections import deque

from . import proto
from .proto import Frame


class DeviceError(RuntimeError):
    def __init__(self, cmd: int, status: int):
        name = proto.STATUS_NAMES.get(status, f"status {status}")
        super().__init__(f"command 0x{cmd:02x} failed: {name}")
        self.cmd = cmd
        self.status = status


class TimeoutError_(RuntimeError):
    pass


class Client:
    def __init__(self, transport, timeout: float = 1.0):
        self.t = transport
        self.timeout = timeout
        self._seq = 0
        self.events: deque = deque()  # events seen while waiting for responses

    def request(self, cmd: int, payload: bytes = b"") -> Frame:
        self._seq = (self._seq + 1) & 0xFF
        seq = self._seq
        self.t.write(Frame(proto.TYPE_REQUEST, cmd, seq, 0, payload).encode())
        deadline = time.monotonic() + self.timeout
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError_(f"no response to command 0x{cmd:02x}")
            data = self.t.read(max(1, int(remaining * 1000)))
            if data is None:
                continue
            frame = Frame.decode(data)
            if frame.type == proto.TYPE_EVENT:
                self.events.append(frame)
            elif frame.type == proto.TYPE_RESPONSE and frame.seq == seq and frame.cmd == cmd:
                if frame.status != 0:
                    raise DeviceError(cmd, frame.status)
                return frame
            # Stale responses (e.g. from an earlier timed-out request) are skipped.

    def next_event(self, timeout: float) -> Frame | None:
        if self.events:
            return self.events.popleft()
        data = self.t.read(max(1, int(timeout * 1000)))
        if data is None:
            return None
        frame = Frame.decode(data)
        return frame if frame.type == proto.TYPE_EVENT else None

    def get_info(self) -> proto.Info:
        return proto.decode_info(self.request(proto.CMD_GET_INFO).payload)

    def get_status(self) -> proto.Status:
        return proto.decode_status(self.request(proto.CMD_GET_STATUS).payload)

    def get_settings(self) -> dict:
        return proto.decode_settings(self.request(proto.CMD_GET_SETTINGS).payload)

    def set_setting(self, name: str, value: int) -> int:
        resp = self.request(proto.CMD_SET_SETTING, proto.encode_setting(name, value))
        return proto.decode_settings(resp.payload)[name]

    def subscribe_logs(self, on: bool = True) -> None:
        self.request(proto.CMD_LOG_SUBSCRIBE, bytes([1 if on else 0]))

    def reboot(self, bootsel: bool = False) -> None:
        self.request(proto.CMD_REBOOT_BOOTSEL if bootsel else proto.CMD_REBOOT)

    # INJECT (debug builds): virtual devices.
    def inject(self, payload: bytes) -> bytes:
        return self.request(proto.CMD_INJECT, payload).payload

    def inject_connect(self) -> int:
        return self.inject(proto.inject_connect())[0]

    def inject_get(self, slot: int) -> tuple:
        """-> (kind name, leds)"""
        resp = self.inject(proto.inject_get(slot))
        kind = resp[0]
        return (proto.DEVICE_KINDS[kind] if kind < len(proto.DEVICE_KINDS) else str(kind),
                resp[1])
