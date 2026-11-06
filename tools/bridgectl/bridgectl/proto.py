"""Config protocol codec. Mirrors firmware/src/core/proto*.c; see protocol/PROTOCOL.md."""
from __future__ import annotations

import struct
from dataclasses import dataclass, field

PROTOCOL_VERSION = 10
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
CMD_GET_STATS = 0x08
CMD_FACTORY_RESET = 0x09
CMD_INJECT = 0x10
CMD_SCAN_START = 0x20
CMD_SCAN_STOP = 0x21
CMD_PAIR = 0x22
CMD_FORGET = 0x23
CMD_LIST_DEVICES = 0x24

INJECT_CONNECT = 1
INJECT_KEYBOARD = 2
INJECT_CONSUMER = 3
INJECT_MOUSE = 4
INJECT_DISCONNECT = 5
INJECT_GET = 6
INJECT_SCHEDULE = 7

DEVICE_KINDS = ["none", "virtual", "classic", "ble"]

EVT_LOG = 0x01
EVT_SCAN_RESULT = 0x02
EVT_PAIRING_PASSKEY = 0x03
EVT_PAIRING_PIN = 0x04
EVT_DEVICE_STATE = 0x05
EVT_BATTERY = 0x06
EVT_PRESENCE_REQUIRED = 0x07

DEVICE_STATES = {1: "pairing", 2: "paired", 3: "connected", 4: "disconnected",
                 5: "failed", 6: "forgotten", 7: "scan complete"}
BT_STATES = ["off", "starting", "working", "failed"]
PAIRING_STATES = ["idle", "scanning", "pairing"]
RSSI_UNKNOWN = 127
FORGET_ALL = bytes([0xFF] * 6)

STATUS_NAMES = {
    0: "ok",
    1: "unknown command",
    2: "bad length",
    3: "bad value",
    4: "unsupported",
    5: "busy",
    6: "not confirmed (the button on the bridge wasn't pressed)",
}
ST_DENIED = 6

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
    SettingDef(5, "classic_led_mode", 1),  # 0 auto; 1..4 forced LED framing (diagnostics)
    SettingDef(6, "classic_reconnect", 1),  # page bonded Classic devices after boot/link loss
    SettingDef(7, "report_protocol", 1),  # 1 use device descriptors (M6); 0 boot protocol only
    SettingDef(8, "apple_fn_mode", 1),  # Apple F-row: 0 F-keys, 1 media first, 2 F-keys first
    SettingDef(9, "magic_mouse_scroll", 1),  # Magic Mouse 2 scrolling: 0 off, 1 slow .. 63 fast
    SettingDef(10, "magic_mouse_middle", 1),  # Magic Mouse 2 middle click from finger position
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
    btstack: tuple = (0, 0, 0)
    cyw43: tuple = (0, 0, 0)
    ctrl_hci_revision: int = 0   # controller firmware, 0 = unknown
    ctrl_lmp_subversion: int = 0

    @property
    def flag_names(self) -> list:
        return [n for bit, n in BUILD_FLAGS.items() if self.build_flags & bit]


def decode_info(p: bytes) -> Info:
    if len(p) < 52:
        raise DecodeError("len", f"GET_INFO payload too short ({len(p)})")
    flags = struct.unpack_from("<H", p, 4)[0]
    rev, lmp = struct.unpack_from("<HH", p, 48)
    return Info(p[0], (p[1], p[2], p[3]), flags, _cstr(p[6:26]), _cstr(p[26:42]),
                tuple(p[42:45]), tuple(p[45:48]), rev, lmp)


STATUS_WORDS = ["uptime_s", "reports_in", "reports_out", "reports_dropped", "cfg_rx",
                "cfg_tx", "cfg_errors", "events_dropped", "reset_chip_raw", "reset_wd_raw",
                "wakeups", "boot_protocol_sets"]
STATUS_SIZE = 57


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
    counters["bt_state"] = p[55]
    counters["pairing_state"] = p[56]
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


def parse_addr(text: str) -> bytes:
    """'DC:2C:26:A1:B2:C3' -> 6 bytes, most significant first."""
    parts = text.replace("-", ":").split(":")
    if len(parts) != 6 or not all(len(p) == 2 for p in parts):
        raise ValueError(f"bad Bluetooth address {text!r} (want AA:BB:CC:DD:EE:FF)")
    return bytes(int(p, 16) for p in parts)


def format_addr(addr: bytes) -> str:
    return ":".join(f"{b:02X}" for b in addr)


# Address types (PROTOCOL.md).
ATYPE_CLASSIC = 0
ATYPE_LE_PUBLIC = 1
ATYPE_LE_RANDOM = 2
ATYPE_NAMES = {ATYPE_CLASSIC: "classic", ATYPE_LE_PUBLIC: "le-public", ATYPE_LE_RANDOM: "le-random"}
ATYPE_BY_NAME = {v: k for k, v in ATYPE_NAMES.items()}


def atype_name(atype: int) -> str:
    return ATYPE_NAMES.get(atype, f"type {atype}")


def is_le(atype: int) -> bool:
    return atype in (ATYPE_LE_PUBLIC, ATYPE_LE_RANDOM)


def cod_kind(cod: int) -> str:
    if cod == 0:
        return "unknown"  # not seen in a scan
    if (cod >> 8) & 0x1F != 0x05:
        return "other"
    return {0: "peripheral", 1: "keyboard", 2: "mouse", 3: "keyboard+mouse"}[(cod >> 6) & 3]


def appearance_kind(appearance: int) -> str:
    """GAP appearance (LE) -> kind. Category 0x00F is HID."""
    if appearance == 0:
        return "hid"  # advertised the HID service but no appearance
    if appearance >> 6 != 0x0F:
        return "other"
    return {0x3C1: "keyboard", 0x3C2: "mouse", 0x3C3: "joystick", 0x3C4: "gamepad",
            0x3C5: "tablet", 0x3C6: "card reader", 0x3C7: "pen",
            0x3C8: "barcode"}.get(appearance, "hid")


def device_kind(atype: int, cls: int) -> str:
    """Class field of SCAN_RESULT / device entry: CoD (Classic) or appearance (LE)."""
    return appearance_kind(cls) if is_le(atype) else cod_kind(cls)


def _u24(p: bytes, off: int) -> int:
    return p[off] | (p[off + 1] << 8) | (p[off + 2] << 16)


@dataclass
class ScanResult:
    addr: bytes
    atype: int
    cod: int  # Classic: class of device; LE: appearance
    rssi: int | None
    name: str

    @property
    def kind(self) -> str:
        return device_kind(self.atype, self.cod)


def decode_scan_result(p: bytes) -> ScanResult:
    if len(p) < 11:
        raise DecodeError("len", "SCAN_RESULT too short")
    rssi = struct.unpack_from("b", p, 10)[0]
    return ScanResult(bytes(p[:6]), p[6], _u24(p, 7), None if rssi == RSSI_UNKNOWN else rssi,
                      p[11:].decode("utf-8", "replace"))


def decode_passkey(p: bytes) -> tuple:
    if len(p) < 10:
        raise DecodeError("len", "PAIRING_PASSKEY too short")
    return bytes(p[:6]), struct.unpack_from("<I", p, 6)[0]


def decode_pin(p: bytes) -> tuple:
    if len(p) < 6:
        raise DecodeError("len", "PAIRING_PIN too short")
    return bytes(p[:6]), p[6:].decode("ascii", "replace")


@dataclass
class DeviceState:
    addr: bytes
    state: int
    status: int
    slot: int | None

    @property
    def state_name(self) -> str:
        return DEVICE_STATES.get(self.state, f"state {self.state}")


def decode_device_state(p: bytes) -> DeviceState:
    if len(p) < 9:
        raise DecodeError("len", "DEVICE_STATE too short")
    return DeviceState(bytes(p[:6]), p[6], p[7], None if p[8] == 0xFF else p[8])


@dataclass
class DeviceEntry:
    total: int
    index: int
    addr: bytes | None = None
    atype: int = ATYPE_CLASSIC
    cod: int = 0
    flags: int = 0
    slot: int | None = None
    battery: int | None = None      # percent, None = never reported
    battery_age_s: int | None = None  # seconds since it was reported
    security: int = 0   # SEC_* (what the pairing achieved), 0 = unknown
    key_size: int = 0   # bytes, 0 = unknown
    mm: int = 0         # MM_* Magic Mouse multitouch state, | MM_REPORTS
    name: str = ""

    @property
    def weak(self) -> bool:
        """Unauthenticated (Just Works) or legacy PIN (SECURITY.md SEC-16)."""
        if not self.security & SEC_KNOWN:
            return False
        return bool(self.security & SEC_LEGACY) or not self.security & SEC_AUTHENTICATED

    @property
    def charging(self) -> bool:
        return self.battery is not None and bool(self.flags & DEVICE_CHARGING)

    @property
    def kind(self) -> str:
        return device_kind(self.atype, self.cod)

    @property
    def connected(self) -> bool:
        return bool(self.flags & DEVICE_CONNECTED)

    @property
    def report_protocol(self) -> bool:
        return bool(self.flags & DEVICE_REPORT_PROTOCOL)

    @property
    def caps(self) -> list[str]:
        """What the device's report descriptor provides (report protocol only)."""
        if not self.report_protocol:
            return []
        return [n for bit, n in DEVICE_CAPS.items() if self.flags & bit]

    @property
    def protocol(self) -> str:
        if not self.connected:
            return ""
        return "report" if self.report_protocol else "boot"


# LIST_DEVICES flags
DEVICE_CONNECTED = 0x01
DEVICE_REPORT_PROTOCOL = 0x02
DEVICE_CAPS = {0x04: "keyboard", 0x08: "media", 0x10: "mouse", 0x20: "apple-fn", 0x40: "leds"}
DEVICE_CHARGING = 0x80
BATTERY_UNKNOWN = 0xFF
BATTERY_AGE_UNKNOWN = 0xFFFF
# LIST_DEVICES security byte
SEC_KNOWN = 0x01
SEC_SC = 0x02
SEC_AUTHENTICATED = 0x04
SEC_LEGACY = 0x08
# LIST_DEVICES Magic Mouse byte: state in the low nibble, bit 7 = multitouch reports seen
MM_STATES = {0: "", 1: "enabling", 2: "on", 3: "refused", 4: "not sent", 5: "off (settings)"}
MM_REPORTS = 0x80


def decode_device_entry(p: bytes) -> DeviceEntry:
    if len(p) < 2:
        raise DecodeError("len", "LIST_DEVICES response too short")
    if len(p) == 2:  # index past the end: just the total
        return DeviceEntry(p[0], p[1])
    if len(p) < 20:
        raise DecodeError("len", "LIST_DEVICES entry too short")
    age = struct.unpack_from("<H", p, 15)[0]
    return DeviceEntry(p[0], p[1], bytes(p[2:8]), p[8], _u24(p, 9), p[12],
                       None if p[13] == 0xFF else p[13],
                       None if p[14] == BATTERY_UNKNOWN else p[14],
                       None if age == BATTERY_AGE_UNKNOWN else age,
                       p[17], p[18], p[19],
                       p[20:].decode("utf-8", "replace"))


@dataclass
class Battery:
    addr: bytes
    level: int
    charging: bool


def decode_battery(p: bytes) -> Battery:
    if len(p) < 8:
        raise DecodeError("len", "BATTERY event too short")
    return Battery(bytes(p[:6]), p[6], bool(p[7] & 1))


# GET_STATS
STATS_FLAG_RESET = 0x01
DEVICE_KINDS = {0: "free", 1: "virtual", 2: "classic", 3: "ble"}


@dataclass
class Stats:
    window_ms: int
    loops: int
    loop_max_us: int
    reports_ignored: int
    kbq_max: int
    busy_pct: int
    slots: list  # [(kind, reports)]
    rate_limited: int = 0  # reports dropped by the per-device rate limit, since boot

    @property
    def loop_period_us(self) -> float:
        """Average time between passes (work + sleep)."""
        return self.window_ms * 1000.0 / self.loops if self.loops else 0.0


def decode_stats(p: bytes) -> Stats:
    if len(p) < 23:
        raise DecodeError("len", "GET_STATS payload too short")
    window, loops, loop_max, ignored = struct.unpack_from("<4I", p, 0)
    n = p[18]
    if len(p) < 23 + 5 * n:
        raise DecodeError("len", "GET_STATS slots truncated")
    slots = [(p[23 + 5 * i], struct.unpack_from("<I", p, 24 + 5 * i)[0]) for i in range(n)]
    return Stats(window, loops, loop_max, ignored, p[16], p[17], slots,
                 struct.unpack_from("<I", p, 19)[0])


PAIR_ALLOW_LEGACY = 0x01
ATYPE_AS_SCANNED = 0xFF
# PAIR, FORGET, REBOOT_BOOTSEL and FACTORY_RESET wait for a press of the bridge's button.
PRESENCE_CMDS = (CMD_PAIR, CMD_FORGET, CMD_REBOOT_BOOTSEL, CMD_FACTORY_RESET)
PRESENCE_WAIT_S = 13.0  # firmware timeout (10 s) plus a margin


def encode_pair(addr: bytes, atype: int | None = None, allow_legacy: bool = False) -> bytes:
    """PAIR payload. Without atype the firmware uses the type seen in the last scan."""
    if allow_legacy:
        return bytes(addr) + bytes([ATYPE_AS_SCANNED if atype is None else atype,
                                    PAIR_ALLOW_LEGACY])
    return bytes(addr) if atype is None else bytes(addr) + bytes([atype])


def decode_presence(p: bytes) -> tuple:
    """PRESENCE_REQUIRED -> (cmd, timeout_s)."""
    if len(p) < 2:
        raise DecodeError("len", "PRESENCE_REQUIRED too short")
    return p[0], p[1]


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
    """Joins LOG event chunks into lines and tracks event sequence gaps.

    Every event type shares one sequence counter, so feed it all events, not
    only LOG ones; non-LOG events just advance the expected seq.
    """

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
        if frame.cmd != EVT_LOG:
            return None
        chunk = decode_log(frame.payload)
        self._parts.append(chunk.text)
        if chunk.more:
            return None
        line = "".join(self._parts)
        self._parts = []
        return chunk.level, line
