// Config protocol codec for the WebHID page. Mirrors
// tools/bridgectl/bridgectl/proto.py and firmware/src/core/proto*.c; see
// protocol/PROTOCOL.md. Tested against protocol/test_vectors.json
// (web/tests/test.html).

export const PROTOCOL_VERSION = 10;
export const FRAME_SIZE = 64;
export const HEADER_SIZE = 5;
export const PAYLOAD_MAX = FRAME_SIZE - HEADER_SIZE;

export const VID = 0x2e8a;
export const PID = 0xff01; // placeholder until Raspberry Pi allocates one
export const CONFIG_USAGE_PAGE = 0xff00;
export const CONFIG_USAGE = 0x01;

export const TYPE_REQUEST = 1;
export const TYPE_RESPONSE = 2;
export const TYPE_EVENT = 3;

export const CMD = {
  GET_INFO: 0x01,
  GET_STATUS: 0x02,
  LOG_SUBSCRIBE: 0x03,
  REBOOT: 0x04,
  REBOOT_BOOTSEL: 0x05,
  GET_SETTINGS: 0x06,
  SET_SETTING: 0x07,
  GET_STATS: 0x08,
  FACTORY_RESET: 0x09,
  INJECT: 0x10,
  SCAN_START: 0x20,
  SCAN_STOP: 0x21,
  PAIR: 0x22,
  FORGET: 0x23,
  LIST_DEVICES: 0x24,
};

export const EVT = {
  LOG: 0x01,
  SCAN_RESULT: 0x02,
  PAIRING_PASSKEY: 0x03,
  PAIRING_PIN: 0x04,
  DEVICE_STATE: 0x05,
  BATTERY: 0x06,
  PRESENCE_REQUIRED: 0x07,
};

export const STATUS_NAMES = {
  0: "ok",
  1: "unknown command",
  2: "bad length",
  3: "bad value",
  4: "unsupported",
  5: "busy",
  6: "not confirmed (the button on the bridge wasn't pressed in time)",
};
export const ST_DENIED = 6;

export const DEVICE_STATES = {
  1: "pairing",
  2: "paired",
  3: "connected",
  4: "disconnected",
  5: "failed",
  6: "forgotten",
  7: "scan complete",
};
export const DEV_STATE = {
  PAIRING: 1, PAIRED: 2, CONNECTED: 3, DISCONNECTED: 4, FAILED: 5, FORGOTTEN: 6,
  SCAN_COMPLETE: 7,
};
export const BT_STATES = ["off", "starting", "working", "failed"];
export const PAIRING_STATES = ["idle", "scanning", "pairing"];
export const LOG_LEVELS = ["debug", "info", "warn", "error", "none"];
export const LOG_FLAG_MORE = 0x01;
export const RSSI_UNKNOWN = 127;
export const FORGET_ALL = new Uint8Array([0xff, 0xff, 0xff, 0xff, 0xff, 0xff]);
export const RESET_REASONS = ["unknown", "power-on", "brown-out", "run-pin", "debugger",
  "watchdog-timeout", "software", "glitch", "rescue"];
export const BUILD_FLAGS = { 0x1: "debug", 0x2: "inject", 0x4: "reset-iface" };

export const STATUS_MOUNTED = 0x1;
export const STATUS_SUSPENDED = 0x2;
export const STATUS_WAKEUP_ENABLED = 0x4;
export const STATUS_LOG_SUBSCRIBED = 0x8;

// Settings: id, name, size, and how the page edits them.
export const SETTINGS = [
  { id: 1, name: "force_6kro", size: 1, kind: "bool",
    label: "Always use the boot keyboard interface (6-key rollover)" },
  { id: 2, name: "classic_supervision_ms", size: 2, kind: "number", min: 500, max: 32000,
    label: "Classic link supervision timeout (ms)" },
  { id: 3, name: "ble_supervision_ms", size: 2, kind: "number", min: 500, max: 32000,
    label: "BLE link supervision timeout (ms)" },
  { id: 4, name: "log_level", size: 1, kind: "choice", choices: LOG_LEVELS,
    label: "Log level" },
  { id: 5, name: "classic_led_mode", size: 1, kind: "choice",
    choices: ["auto", "interrupt, no ID", "interrupt, ID 1", "SET_REPORT, no ID",
      "SET_REPORT, ID 1"],
    label: "Classic keyboard LED framing (diagnostics)" },
  { id: 6, name: "classic_reconnect", size: 1, kind: "bool",
    label: "Page bonded Classic devices that don't reconnect by themselves" },
  { id: 7, name: "report_protocol", size: 1, kind: "bool",
    label: "Use each device's report descriptor (media keys, mice); off = boot protocol only" },
  { id: 8, name: "apple_fn_mode", size: 1, kind: "choice",
    choices: ["off (F-keys as sent)", "media keys first (as on a Mac)", "F-keys first"],
    label: "Apple keyboards' F-row" },
  { id: 9, name: "magic_mouse_scroll", size: 1, kind: "number", min: 0, max: 63,
    label: "Magic Mouse scrolling speed (0 off, 1 slow .. 63 fast; on at connect)" },
  { id: 10, name: "magic_mouse_middle", size: 1, kind: "bool",
    label: "Magic Mouse middle click (one finger in the middle of the surface)" },
];
export const SETTINGS_BY_NAME = Object.fromEntries(SETTINGS.map((s) => [s.name, s]));
export const SETTINGS_BY_ID = Object.fromEntries(SETTINGS.map((s) => [s.id, s]));

export class DecodeError extends Error {
  constructor(kind, msg) {
    super(msg);
    this.kind = kind; // "short", "type", "len"
  }
}

// --- bytes ---------------------------------------------------------------------

export function hexToBytes(hex) {
  const out = new Uint8Array(hex.length / 2);
  for (let i = 0; i < out.length; i++) out[i] = parseInt(hex.substr(2 * i, 2), 16);
  return out;
}

export function bytesToHex(b) {
  return Array.from(b, (x) => x.toString(16).padStart(2, "0")).join("");
}

const u16 = (p, o) => p[o] | (p[o + 1] << 8);
const u24 = (p, o) => p[o] | (p[o + 1] << 8) | (p[o + 2] << 16);
const u32 = (p, o) => (p[o] | (p[o + 1] << 8) | (p[o + 2] << 16) | (p[o + 3] << 24)) >>> 0;
const i8 = (x) => (x << 24) >> 24;
const utf8 = (p) => new TextDecoder("utf-8").decode(p);

function cstr(p) {
  const end = p.indexOf(0);
  return String.fromCharCode(...(end < 0 ? p : p.subarray(0, end)));
}

// --- frames --------------------------------------------------------------------

export function encodeFrame({ type, cmd, seq = 0, status = 0, payload = new Uint8Array() }) {
  if (payload.length > PAYLOAD_MAX) {
    throw new Error(`payload too long (${payload.length} > ${PAYLOAD_MAX})`);
  }
  const out = new Uint8Array(FRAME_SIZE);
  out.set([type, cmd, seq & 0xff, status, payload.length]);
  out.set(payload, HEADER_SIZE);
  return out;
}

export function decodeFrame(data) {
  if (data.length < HEADER_SIZE) throw new DecodeError("short", `frame too short (${data.length} bytes)`);
  const [type, cmd, seq, status, len] = data;
  if (![TYPE_REQUEST, TYPE_RESPONSE, TYPE_EVENT].includes(type)) {
    throw new DecodeError("type", `unknown frame type ${type}`);
  }
  if (len > PAYLOAD_MAX || len > data.length - HEADER_SIZE) {
    throw new DecodeError("len", `bad payload length ${len}`);
  }
  return { type, cmd, seq, status, payload: data.slice(HEADER_SIZE, HEADER_SIZE + len) };
}

// --- payloads ------------------------------------------------------------------

export function decodeInfo(p) {
  if (p.length < 52) throw new DecodeError("len", `GET_INFO payload too short (${p.length})`);
  const buildFlags = u16(p, 4);
  return {
    protocolVersion: p[0],
    fw: [p[1], p[2], p[3]],
    buildFlags,
    flagNames: Object.entries(BUILD_FLAGS).filter(([bit]) => buildFlags & bit).map(([, n]) => n),
    git: cstr(p.subarray(6, 26)),
    board: cstr(p.subarray(26, 42)),
    btstack: [p[42], p[43], p[44]],
    cyw43: [p[45], p[46], p[47]],
    ctrlHciRevision: u16(p, 48),
    ctrlLmpSubversion: u16(p, 50),
  };
}

export const STATUS_WORDS = ["uptime_s", "reports_in", "reports_out", "reports_dropped", "cfg_rx",
  "cfg_tx", "cfg_errors", "events_dropped", "reset_chip_raw", "reset_wd_raw", "wakeups",
  "boot_protocol_sets"];

export function decodeStatus(p) {
  if (p.length < 57) throw new DecodeError("len", `GET_STATUS payload too short (${p.length})`);
  const counters = {};
  STATUS_WORDS.forEach((w, i) => { counters[w] = u32(p, 6 + 4 * i); });
  counters.devices = p[54];
  counters.bt_state = p[55];
  counters.pairing_state = p[56];
  return {
    flags: p[0], protocolIf0: p[1], protocolIf1: p[2], leds: p[3], resetReason: p[4],
    counters,
  };
}

export function decodeSettings(p) {
  const out = {};
  let i = 0;
  while (i + 2 <= p.length) {
    const id = p[i], size = p[i + 1];
    if (i + 2 + size > p.length) throw new DecodeError("len", "truncated settings entry");
    let v = 0;
    for (let k = size - 1; k >= 0; k--) v = v * 256 + p[i + 2 + k];
    out[SETTINGS_BY_ID[id] ? SETTINGS_BY_ID[id].name : `id${id}`] = v;
    i += 2 + size;
  }
  if (i !== p.length) throw new DecodeError("len", "trailing bytes in settings payload");
  return out;
}

export function encodeSetting(name, value) {
  const s = SETTINGS_BY_NAME[name];
  if (!s) throw new Error(`unknown setting ${name}`);
  const out = new Uint8Array(2 + s.size);
  out[0] = s.id;
  out[1] = s.size;
  for (let k = 0; k < s.size; k++) out[2 + k] = (value >> (8 * k)) & 0xff;
  return out;
}

export function decodeStats(p) {
  if (p.length < 23) throw new DecodeError("len", "GET_STATS payload too short");
  const n = p[18];
  if (p.length < 23 + 5 * n) throw new DecodeError("len", "GET_STATS slots truncated");
  const slots = [];
  for (let i = 0; i < n; i++) slots.push([p[23 + 5 * i], u32(p, 24 + 5 * i)]);
  return {
    windowMs: u32(p, 0), loops: u32(p, 4), loopMaxUs: u32(p, 8), reportsIgnored: u32(p, 12),
    kbqMax: p[16], busyPct: p[17], slots, rateLimited: u32(p, 19),
  };
}

// --- Bluetooth -----------------------------------------------------------------

export const ATYPE = { CLASSIC: 0, LE_PUBLIC: 1, LE_RANDOM: 2 };
export const isLe = (atype) => atype === ATYPE.LE_PUBLIC || atype === ATYPE.LE_RANDOM;

export function parseAddr(text) {
  const parts = text.trim().replace(/-/g, ":").split(":");
  if (parts.length !== 6 || !parts.every((x) => /^[0-9a-fA-F]{2}$/.test(x))) {
    throw new Error(`bad Bluetooth address "${text}" (want AA:BB:CC:DD:EE:FF)`);
  }
  return new Uint8Array(parts.map((x) => parseInt(x, 16)));
}

export function formatAddr(addr) {
  return Array.from(addr, (b) => b.toString(16).toUpperCase().padStart(2, "0")).join(":");
}

export function codKind(cod) {
  if (cod === 0) return "unknown";
  if (((cod >> 8) & 0x1f) !== 0x05) return "other";
  return ["peripheral", "keyboard", "mouse", "keyboard+mouse"][(cod >> 6) & 3];
}

export function appearanceKind(a) {
  if (a === 0) return "hid";
  if (a >> 6 !== 0x0f) return "other";
  return { 0x3c1: "keyboard", 0x3c2: "mouse", 0x3c3: "joystick", 0x3c4: "gamepad",
    0x3c5: "tablet", 0x3c6: "card reader", 0x3c7: "pen", 0x3c8: "barcode" }[a] || "hid";
}

export const deviceKind = (atype, cls) => (isLe(atype) ? appearanceKind(cls) : codKind(cls));

export function decodeScanResult(p) {
  if (p.length < 11) throw new DecodeError("len", "SCAN_RESULT too short");
  const rssi = i8(p[10]);
  const atype = p[6], cod = u24(p, 7);
  return { addr: p.slice(0, 6), atype, cod, rssi: rssi === RSSI_UNKNOWN ? null : rssi,
    name: utf8(p.subarray(11)), kind: deviceKind(atype, cod) };
}

export function decodePasskey(p) {
  if (p.length < 10) throw new DecodeError("len", "PAIRING_PASSKEY too short");
  return { addr: p.slice(0, 6), passkey: u32(p, 6) };
}

export function decodePin(p) {
  if (p.length < 6) throw new DecodeError("len", "PAIRING_PIN too short");
  return { addr: p.slice(0, 6), pin: String.fromCharCode(...p.subarray(6)) };
}

export function decodeDeviceState(p) {
  if (p.length < 9) throw new DecodeError("len", "DEVICE_STATE too short");
  return { addr: p.slice(0, 6), state: p[6], status: p[7], slot: p[8] === 0xff ? null : p[8],
    stateName: DEVICE_STATES[p[6]] || `state ${p[6]}` };
}

export const DEVICE_CONNECTED = 0x01;
export const DEVICE_REPORT_PROTOCOL = 0x02;
export const DEVICE_CAPS = { 0x04: "keyboard", 0x08: "media", 0x10: "mouse", 0x20: "apple-fn",
  0x40: "leds" };
export const DEVICE_CHARGING = 0x80;
export const BATTERY_UNKNOWN = 0xff;
export const BATTERY_AGE_UNKNOWN = 0xffff;
export const BATTERY_LOW = 15; // percent: warn at or below
// LIST_DEVICES security byte (what the pairing achieved, SECURITY.md SEC-16)
export const SEC = { KNOWN: 0x01, SC: 0x02, AUTHENTICATED: 0x04, LEGACY: 0x08 };
// LIST_DEVICES Magic Mouse byte: state in the low nibble, bit 7 = multitouch reports seen
export const MM_STATES = { 0: "", 1: "enabling", 2: "on", 3: "refused", 4: "not sent",
  5: "off (settings)" };
export const MM_REPORTS = 0x80;

export function pairingWeak(sec) {
  if (!(sec & SEC.KNOWN)) return false;
  return (sec & SEC.LEGACY) !== 0 || (sec & SEC.AUTHENTICATED) === 0;
}

export function decodeDeviceEntry(p) {
  if (p.length < 2) throw new DecodeError("len", "LIST_DEVICES response too short");
  if (p.length === 2) return { total: p[0], index: p[1], addr: null };
  if (p.length < 20) throw new DecodeError("len", "LIST_DEVICES entry too short");
  const atype = p[8], cod = u24(p, 9), flags = p[12];
  const connected = (flags & DEVICE_CONNECTED) !== 0;
  const report = (flags & DEVICE_REPORT_PROTOCOL) !== 0;
  const battery = p[14] === BATTERY_UNKNOWN ? null : p[14];
  const age = u16(p, 15);
  return {
    total: p[0], index: p[1], addr: p.slice(2, 8), atype, cod, flags,
    slot: p[13] === 0xff ? null : p[13], name: utf8(p.subarray(20)),
    security: p[17], keySize: p[18], mm: p[19], weak: pairingWeak(p[17]),
    battery, batteryAgeS: age === BATTERY_AGE_UNKNOWN ? null : age,
    charging: battery !== null && (flags & DEVICE_CHARGING) !== 0,
    kind: deviceKind(atype, cod), connected,
    protocol: connected ? (report ? "report" : "boot") : "",
    caps: report ? Object.entries(DEVICE_CAPS).filter(([b]) => flags & b).map(([, n]) => n) : [],
  };
}

export function decodeBattery(p) {
  if (p.length < 8) throw new DecodeError("len", "BATTERY event too short");
  return { addr: p.slice(0, 6), level: p[6], charging: (p[7] & 1) !== 0 };
}

export const PAIR_ALLOW_LEGACY = 0x01;
export const ATYPE_AS_SCANNED = 0xff;
// PAIR, FORGET, REBOOT_BOOTSEL and FACTORY_RESET wait for a press of the bridge's button.
export const PRESENCE_CMDS = [0x22, 0x23, 0x05, 0x09];
export const PRESENCE_WAIT_MS = 13000; // firmware timeout (10 s) plus a margin

export function encodePair(addr, atype = null, allowLegacy = false) {
  if (atype === null && !allowLegacy) return addr.slice(0, 6);
  const out = new Uint8Array(allowLegacy ? 8 : 7);
  out.set(addr.subarray(0, 6));
  out[6] = atype === null ? ATYPE_AS_SCANNED : atype;
  if (allowLegacy) out[7] = PAIR_ALLOW_LEGACY;
  return out;
}

// PRESENCE_REQUIRED -> {cmd, timeoutS}.
export function decodePresence(p) {
  if (p.length < 2) throw new DecodeError("len", "PRESENCE_REQUIRED too short");
  return { cmd: p[0], timeoutS: p[1] };
}

// --- logs ----------------------------------------------------------------------

export function decodeLog(p) {
  if (p.length < 2) throw new DecodeError("len", "LOG event too short");
  return { level: p[0], more: (p[1] & LOG_FLAG_MORE) !== 0, text: utf8(p.subarray(2)) };
}

export function encodeLog(level, more, text) {
  const raw = new TextEncoder().encode(text).subarray(0, PAYLOAD_MAX - 2);
  const out = new Uint8Array(2 + raw.length);
  out[0] = level;
  out[1] = more ? LOG_FLAG_MORE : 0;
  out.set(raw, 2);
  return out;
}

// Joins LOG chunks into lines and counts event seq gaps. Every event type
// shares one seq counter, so feed it all events.
export class LogAssembler {
  constructor() {
    this.parts = [];
    this.expected = null;
    this.lost = 0;
  }

  // Returns [level, line] when a line completes, else null.
  feed(frame) {
    if (this.expected !== null && frame.seq !== this.expected) {
      this.lost += (frame.seq - this.expected) & 0xff;
      this.parts = [];
    }
    this.expected = (frame.seq + 1) & 0xff;
    if (frame.cmd !== EVT.LOG) return null;
    const c = decodeLog(frame.payload);
    this.parts.push(c.text);
    if (c.more) return null;
    const line = this.parts.join("");
    this.parts = [];
    return [c.level, line];
  }
}
