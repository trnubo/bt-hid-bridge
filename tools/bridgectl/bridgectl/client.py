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
        # Called with (cmd, timeout_s) when a command waits for the button.
        self.on_presence = None

    def request(self, cmd: int, payload: bytes = b"") -> Frame:
        self._seq = (self._seq + 1) & 0xFF
        seq = self._seq
        self.t.write(Frame(proto.TYPE_REQUEST, cmd, seq, 0, payload).encode())
        wait = proto.PRESENCE_WAIT_S if cmd in proto.PRESENCE_CMDS else self.timeout
        deadline = time.monotonic() + wait
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError_(f"no response to command 0x{cmd:02x}")
            data = self.t.read(max(1, int(remaining * 1000)))
            if data is None:
                continue
            frame = Frame.decode(data)
            if frame.type == proto.TYPE_EVENT and frame.cmd == proto.EVT_PRESENCE_REQUIRED:
                if self.on_presence is not None:
                    self.on_presence(*proto.decode_presence(frame.payload))
            elif frame.type == proto.TYPE_EVENT:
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

    def get_stats(self, reset: bool = False) -> proto.Stats:
        flags = bytes([proto.STATS_FLAG_RESET]) if reset else b""
        return proto.decode_stats(self.request(proto.CMD_GET_STATS, flags).payload)

    def get_settings(self) -> dict:
        return proto.decode_settings(self.request(proto.CMD_GET_SETTINGS).payload)

    def set_setting(self, name: str, value: int) -> int:
        resp = self.request(proto.CMD_SET_SETTING, proto.encode_setting(name, value))
        return proto.decode_settings(resp.payload)[name]

    def subscribe_logs(self, on: bool = True) -> None:
        self.request(proto.CMD_LOG_SUBSCRIBE, bytes([1 if on else 0]))

    def reboot(self, bootsel: bool = False) -> None:
        self.request(proto.CMD_REBOOT_BOOTSEL if bootsel else proto.CMD_REBOOT)

    def factory_reset(self) -> None:
        self.request(proto.CMD_FACTORY_RESET)

    # Bluetooth device management.
    def scan_start(self, seconds: int) -> None:
        self.request(proto.CMD_SCAN_START, bytes([seconds]))

    def scan_stop(self) -> None:
        self.request(proto.CMD_SCAN_STOP)

    def pair(self, addr: bytes, atype: int | None = None, allow_legacy: bool = False) -> None:
        self.request(proto.CMD_PAIR, proto.encode_pair(addr, atype, allow_legacy))

    def forget(self, addr: bytes) -> None:
        self.request(proto.CMD_FORGET, addr)

    def list_devices(self) -> list:
        first = proto.decode_device_entry(self.request(proto.CMD_LIST_DEVICES, b"\0").payload)
        entries = [first] if first.addr is not None else []
        for i in range(1, first.total):
            entries.append(proto.decode_device_entry(
                self.request(proto.CMD_LIST_DEVICES, bytes([i])).payload))
        return entries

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
