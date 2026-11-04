"""Config protocol codec. Mirrors firmware/src/core/proto*.c; see protocol/PROTOCOL.md."""
from __future__ import annotations

import struct
from dataclasses import dataclass, field

PROTOCOL_VERSION = 2
FRAME_SIZE = 64
HEADER_SIZE = 5
PAYLOAD_MAX = FRAME_SIZE - HEADER_SIZE

TYPE_REQUEST = 1
TYPE_RESPONSE = 2
TYPE_EVENT = 3

CMD_GET_INFO = 0x01
CMD_GET_STATUS = 0x02
CMD_LOG_SUBSCRIBE = 0x03
CMD_REBOOT = 0x04
CMD_REBOOT_BOOTSEL = 0x05
CMD_GET_SETTINGS = 0x06
CMD_SET_SETTING = 0x07
CMD_INJECT = 0x10

INJECT_CONNECT = 1
INJECT_KEYBOARD = 2
INJECT_CONSUMER = 3
INJECT_MOUSE = 4
INJECT_DISCONNECT = 5
INJECT_GET = 6
INJECT_SCHEDULE = 7

DEVICE_KINDS = ["none", "virtual", "classic", "ble"]

EVT_LOG = 0x01

STATUS_NAMES = {
    0: "ok",
    1: "unknown command",
    2: "bad length",
    3: "bad value",
    4: "unsupported",
    5: "busy",
}

LOG_LEVELS = ["debug", "info", "warn", "error", "none"]
LOG_FLAG_MORE = 0x01

RESET_REASONS = ["unknown", "power-on", "brown-out", "run-pin", "debugger",
                 "watchdog-timeout", "software", "glitch", "rescue"]

BUILD_FLAGS = {0x1: "debug", 0x2: "inject", 0x4: "reset-iface"}

STATUS_MOUNTED = 0x1
STATUS_SUSPENDED = 0x2
STATUS_WAKEUP_ENABLED = 0x4
STATUS_LOG_SUBSCRIBED = 0x8


@dataclass(frozen=True)
class SettingDef:
    id: int
    name: str
    size: int


SETTINGS = [
    SettingDef(1, "force_6kro", 1),
    SettingDef(2, "classic_supervision_ms", 2),
    SettingDef(3, "ble_supervision_ms", 2),
    SettingDef(4, "log_level", 1),
]
SETTINGS_BY_NAME = {s.name: s for s in SETTINGS}
SETTINGS_BY_ID = {s.id: s for s in SETTINGS}


class DecodeError(ValueError):
    def __init__(self, kind: str, msg: str):
        super().__init__(msg)
        self.kind = kind  # "short", "type", "len"


@dataclass
class Frame:
    type: int
    cmd: int
    seq: int = 0
    status: int = 0
    payload: bytes = b""

    def encode(self) -> bytes:
        if len(self.payload) > PAYLOAD_MAX:
            raise ValueError(f"payload too long ({len(self.payload)} > {PAYLOAD_MAX})")
        head = bytes([self.type, self.cmd, self.seq & 0xFF, self.status, len(self.payload)])
        return (head + self.payload).ljust(FRAME_SIZE, b"\0")

    @classmethod
    def decode(cls, data: bytes) -> "Frame":
        if len(data) < HEADER_SIZE:
            raise DecodeError("short", f"frame too short ({len(data)} bytes)")
        ftype, cmd, seq, status, length = data[:HEADER_SIZE]
        if ftype not in (TYPE_REQUEST, TYPE_RESPONSE, TYPE_EVENT):
            raise DecodeError("type", f"unknown frame type {ftype}")
        if length > PAYLOAD_MAX or length > len(data) - HEADER_SIZE:
            raise DecodeError("len", f"bad payload length {length}")
        return cls(ftype, cmd, seq, status, bytes(data[HEADER_SIZE:HEADER_SIZE + length]))


def _cstr(raw: bytes) -> str:
    return raw.split(b"\0", 1)[0].decode("ascii", "replace")


@dataclass
class Info:
    protocol_version: int
    fw_version: tuple
    build_flags: int
    git: str
    board: str

    @property
    def flag_names(self) -> list:
        return [n for bit, n in BUILD_FLAGS.items() if self.build_flags & bit]


def decode_info(p: bytes) -> Info:
    if len(p) < 42:
        raise DecodeError("len", f"GET_INFO payload too short ({len(p)})")
    flags = struct.unpack_from("<H", p, 4)[0]
    return Info(p[0], (p[1], p[2], p[3]), flags, _cstr(p[6:26]), _cstr(p[26:42]))


STATUS_WORDS = ["uptime_s", "reports_in", "reports_out", "reports_dropped", "cfg_rx",
                "cfg_tx", "cfg_errors", "events_dropped", "reset_chip_raw", "reset_wd_raw",
                "wakeups", "boot_protocol_sets"]
STATUS_SIZE = 55


@dataclass
class Status:
    flags: int
    protocol_if0: int
    protocol_if1: int
    leds: int
    reset_reason: int
    counters: dict = field(default_factory=dict)

    @property
    def reset_reason_name(self) -> str:
        if self.reset_reason < len(RESET_REASONS):
            return RESET_REASONS[self.reset_reason]
        return f"invalid({self.reset_reason})"


def decode_status(p: bytes) -> Status:
    if len(p) < STATUS_SIZE:
        raise DecodeError("len", f"GET_STATUS payload too short ({len(p)})")
    words = struct.unpack_from(f"<{len(STATUS_WORDS)}I", p, 6)
    counters = dict(zip(STATUS_WORDS, words))
    counters["devices"] = p[54]
    return Status(p[0], p[1], p[2], p[3], p[4], counters)


def decode_settings(p: bytes) -> dict:
    """[id][size][value LE]... -> {name: value}. Unknown ids keep a numeric name."""
    out = {}
    i = 0
    while i + 2 <= len(p):
        sid, size = p[i], p[i + 1]
        raw = p[i + 2:i + 2 + size]
        if len(raw) != size:
            raise DecodeError("len", "truncated settings entry")
        name = SETTINGS_BY_ID[sid].name if sid in SETTINGS_BY_ID else f"id{sid}"
        out[name] = int.from_bytes(raw, "little")
        i += 2 + size
    if i != len(p):
        raise DecodeError("len", "trailing bytes in settings payload")
    return out


def encode_setting(name: str, value: int) -> bytes:
    s = SETTINGS_BY_NAME[name]
    return bytes([s.id, s.size]) + int(value).to_bytes(s.size, "little")


def inject_connect() -> bytes:
    return bytes([INJECT_CONNECT])


def inject_keyboard(slot: int, mods: int, keys) -> bytes:
    keys = bytes(keys)
    if len(keys) > PAYLOAD_MAX - 3:
        raise ValueError(f"too many keys ({len(keys)})")
    return bytes([INJECT_KEYBOARD, slot, mods]) + keys


def inject_consumer(slot: int, usage: int) -> bytes:
    return bytes([INJECT_CONSUMER, slot]) + struct.pack("<H", usage)


def inject_mouse(slot: int, buttons=0, dx=0, dy=0, wheel=0, pan=0) -> bytes:
    return bytes([INJECT_MOUSE, slot, buttons]) + struct.pack("<hhbb", dx, dy, wheel, pan)


def inject_disconnect(slot: int) -> bytes:
    return bytes([INJECT_DISCONNECT, slot])


def inject_get(slot: int) -> bytes:
    return bytes([INJECT_GET, slot])


def inject_schedule(slot: int, delay_s: int, mods: int, key: int) -> bytes:
    return bytes([INJECT_SCHEDULE, slot, delay_s, mods, key])


@dataclass
class LogChunk:
    level: int
    more: bool
    text: str


def decode_log(p: bytes) -> LogChunk:
    if len(p) < 2:
        raise DecodeError("len", "LOG event too short")
    return LogChunk(p[0], bool(p[1] & LOG_FLAG_MORE), p[2:].decode("utf-8", "replace"))


def encode_log(level: int, more: bool, text: str) -> bytes:
    raw = text.encode()[:PAYLOAD_MAX - 2]
    return bytes([level, LOG_FLAG_MORE if more else 0]) + raw


class LogAssembler:
    """Joins LOG event chunks into lines and tracks event sequence gaps."""

    def __init__(self):
        self._parts: list = []
        self._expected_seq = None
        self.lost = 0

    def feed(self, frame: Frame):
        """Returns (level, line) when a line completes, else None."""
        if self._expected_seq is not None and frame.seq != self._expected_seq:
            self.lost += (frame.seq - self._expected_seq) & 0xFF
            self._parts = []  # the line we were building lost a chunk
        self._expected_seq = (frame.seq + 1) & 0xFF
        chunk = decode_log(frame.payload)
        self._parts.append(chunk.text)
        if chunk.more:
            return None
        line = "".join(self._parts)
        self._parts = []
        return chunk.level, line
