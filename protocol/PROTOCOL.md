# Config protocol

Version **10**.

Changes from 9: FACTORY_RESET (0x09, needs presence); Info gained the
BTstack, cyw43-driver and controller firmware versions (52 bytes); the
device entry gained security, key size and Magic Mouse bytes before the name
(name moves to offset 20); Stats gained `rate_limited` at offset 19 (slots
start at 23, at most 7).
Changes from 8: presence confirmation (PAIR, FORGET and REBOOT_BOOTSEL wait
for a press of the bridge's button: PRESENCE_REQUIRED event 0x07, status 6
DENIED); PAIR takes an optional flags byte (bit 0: allow legacy PIN pairing).
Changes from 7: settings 9 `magic_mouse_scroll` and 10 `magic_mouse_middle`.
Changes from 6: the device entry gained battery level and age before the name
(name moves to offset 17) and flag bit 7 (charging); BATTERY event (0x06).
Changes from 5: settings 7 `report_protocol` and 8 `apple_fn_mode`; device
entry flags gained bit 1 (report protocol) and bits 2..6 (what the device's
descriptor provides).
Changes from 4: setting 6 `classic_reconnect`; Stats gained `busy_pct` at
offset 17 (slot count moves to 18, slots start at 19).
Changes from 3: an address type byte in SCAN_RESULT (after the address) and
in the device entry (after the address); PAIR takes an optional address type;
GET_STATS (0x08); `reports_dropped` no longer counts reports the firmware
ignores (they are in GET_STATS `reports_ignored`) but does count keyboard
states lost to queue overflow.
Changes from 2: Bluetooth commands 0x20-0x24 and events 0x02-0x05; Status
gained `bt_state` and `pairing_state` (57 bytes).
Changes from 1: INJECT (0x10); Status gained `wakeups`, `boot_protocol_sets`
and `devices`. Used by `bridgectl` and (from M7) the WebHID page, over USB
interface 2 (vendor usage page `0xFF00`, usage `0x01`).

Any change to this file must update `test_vectors.json` in the same commit and
bump the protocol version if it is not backwards compatible. The firmware
(`firmware/src/core/proto*.c`, via `tests/test_proto_vectors.c`) and
`bridgectl` (`tools/bridgectl/tests/test_proto.py`) both test against the vectors. Each `inject` vector is applied to a fresh
bridge that has one virtual device in slot 0.

## Transport

Interface 2 has one 64-byte input report and one 64-byte output report, with
no report IDs. Hosts write requests to the output report (hidapi: prefix a
`0x00` report-ID byte) and read responses and events from the input report.

The host sends one request at a time and waits for its response. A request
that arrives while the previous one is still being handled is dropped and
counted in `cfg_errors`.

## Frame

All multi-byte integers are little-endian.

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | 1 | type | 1 = request, 2 = response, 3 = event |
| 1 | 1 | cmd | command id (request/response) or event id |
| 2 | 1 | seq | request: chosen by host; response: echoed; event: running counter |
| 3 | 1 | status | responses only, else 0 |
| 4 | 1 | len | payload length, 0..59 |
| 5 | len | payload | |
| 5+len | | padding | zero to 64 bytes, ignored |

A frame with an unknown type, or `len` > 59 or past the received bytes, is
ignored and counted in `cfg_errors`. Frames with a valid header but a type
other than request get no response.

**Event seq** increments for every event the firmware generates, including
events it then drops because the queue is full. A gap in seq means events
were lost; `events_dropped` in `GET_STATUS` counts them too.

## Status codes

| Code | Name | Meaning |
| --- | --- | --- |
| 0 | OK | |
| 1 | UNKNOWN_CMD | |
| 2 | BAD_LENGTH | payload length wrong for the command |
| 3 | BAD_VALUE | value out of range |
| 4 | UNSUPPORTED | e.g. unknown setting id |
| 5 | BUSY | the command can't run now (e.g. pairing in progress, another command waiting for presence) |
| 6 | DENIED | presence not confirmed: the bridge's button wasn't pressed within the time given in PRESENCE_REQUIRED |

On any error the response payload is empty.

### Presence confirmation

PAIR, FORGET, REBOOT_BOOTSEL and FACTORY_RESET could let any program on the host (or a
website given WebHID access) take over the bridge, so they need a person at
the bridge (SECURITY.md SEC-36). A well-formed request of one of them is not
answered at once: the bridge sends a PRESENCE_REQUIRED event, its status LED
double-flashes, and the command runs when the BOOTSEL button is pressed and
released (under 5 s). The response then arrives as usual (same seq), or with
status DENIED after the timeout. Other commands are answered meanwhile;
another of these gets BUSY while one is waiting. Clients wait at least
the timeout plus a margin for these responses. Malformed requests get their
error at once. Holding BOOTSEL for 5 s or more still means button pairing or
forget all (SPEC M7); those are physical already.

## Commands

| Id | Name | Request payload | Response payload |
| --- | --- | --- | --- |
| 0x01 | GET_INFO | none | Info (42 bytes) |
| 0x02 | GET_STATUS | none | Status (57 bytes) |
| 0x03 | LOG_SUBSCRIBE | `[enable u8]` (0/1) | none |
| 0x04 | REBOOT | none | none; reboots ~50 ms after the response is sent |
| 0x05 | REBOOT_BOOTSEL | none | none; reboots into the UF2 bootloader. Needs presence |
| 0x06 | GET_SETTINGS | none | Settings list |
| 0x07 | SET_SETTING | one Settings entry | the stored entry, echoed |
| 0x08 | GET_STATS | none, or `[flags u8]`: bit 0 starts a new window after reading | Stats (19 + 5 per slot bytes). BAD_VALUE for unknown flag bits |
| 0x09 | FACTORY_RESET | none | needs presence; none; forgets every device (as FORGET all), resets every setting to its default (saved), then reboots ~50 ms after the response is sent |
| 0x10 | INJECT | see below; debug builds only | see below |
| 0x20 | SCAN_START | `[seconds u8]` 1..60 | none; Classic inquiry and BLE scan together. SCAN_RESULT events, then DEVICE_STATE "scan complete" after the given time. BUSY while pairing or Bluetooth isn't up; BAD_VALUE for 0 or > 60. Bonded BLE devices can't reconnect while a scan runs |
| 0x21 | SCAN_STOP | none | none |
| 0x22 | PAIR | `[addr 6]`, `[addr 6][atype]` or `[addr 6][atype][flags]`; atype 0xFF = as seen in the last scan; flags bit 0: allow legacy PIN pairing (pre-2.1 keyboards: weak, offered only when asked for) | needs presence; none; DEVICE_STATE pairing, then PAIRING_PASSKEY or PAIRING_PIN if the keyboard needs one, then paired + connected, or failed. Without atype: the type seen in the last scan, else Classic. Pairs afresh even if already bonded. Only the device being paired may pair: other pairing attempts are refused at any time (a bonded device reconnects with its stored key). One pairing at a time (BUSY); gives up after 60 s. BAD_VALUE for an unknown atype, unknown flag bits or a device that is connected |
| 0x23 | FORGET | `[addr 6]`; `ff ff ff ff ff ff` = all | needs presence; none; disconnects, deletes the link key and record, DEVICE_STATE forgotten. BAD_VALUE if not paired |
| 0x24 | LIST_DEVICES | `[index u8]` | Device entry for that index, or just `[total][index]` past the end |

Bluetooth commands return UNSUPPORTED when the radio failed to start.
Addresses are 6 bytes, most significant first (the order they're written in:
`DC:2C:26:A1:B2:C3` is `dc 2c 26 a1 b2 c3`). An address type (`atype`) byte
goes with it where Classic and BLE differ: 0 Classic (BR/EDR), 1 BLE public,
2 BLE random. A BLE keyboard that advertises with a resolvable private address
is paired under that address; once paired it is known (DEVICE_STATE
connected, LIST_DEVICES) by its identity address, which can differ.

Commands with no request payload reject a non-empty one with BAD_LENGTH.

Log subscription is cleared on USB unmount or re-enumeration; the host must
subscribe again. It is one flag for the whole device, shared by every host
client (bridgectl, the web page), so clients don't unsubscribe when they stop
listening: that would stop the others.

### Info

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | protocol version |
| 1 | 3 | firmware major, minor, patch |
| 4 | 2 | build flags: bit 0 debug build, bit 1 INJECT compiled in, bit 2 picotool reset interface |
| 6 | 20 | git describe, ASCII, zero-padded (truncated to 20) |
| 26 | 16 | board name, ASCII, zero-padded |
| 42 | 3 | BTstack version: major, minor, patch |
| 45 | 3 | cyw43-driver version: major, minor, patch |
| 48 | 2 | Bluetooth controller HCI revision (from Read Local Version Information; 0 = not read yet) |
| 50 | 2 | Bluetooth controller LMP subversion (its firmware build; 0 = not read yet) |

The versions are there so a published Bluetooth vulnerability can be checked
against the bridge (SECURITY.md SEC-39).

### Status

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | flags: bit 0 mounted, bit 1 suspended, bit 2 remote wakeup enabled by host, bit 3 log subscribed |
| 1 | 1 | interface 0 protocol: 0 boot, 1 report |
| 2 | 1 | interface 1 protocol |
| 3 | 1 | host LED state: bit 0 Num, 1 Caps, 2 Scroll, 3 Compose, 4 Kana |
| 4 | 1 | reset reason (below) |
| 5 | 1 | reserved, 0 |
| 6 | 4 | uptime, seconds |
| 10 | 4 | reports_in (device reports accepted, from Bluetooth and INJECT) |
| 14 | 4 | reports_out (HID input reports sent to the host) |
| 18 | 4 | reports_dropped: input lost. Reports for an unknown device; keyboard reports with usages above 0x7F while on the NKRO route, which can't carry them; keyboard states that overflowed the queue (more than 8 changes between two USB polls) |
| 22 | 4 | cfg_rx (config output reports received) |
| 26 | 4 | cfg_tx (config input reports sent) |
| 30 | 4 | cfg_errors (malformed or overlapping requests) |
| 34 | 4 | events_dropped (config frames that didn't fit the send queue) |
| 38 | 4 | raw POWMAN CHIP_RESET at boot |
| 42 | 4 | raw WATCHDOG REASON at boot |
| 46 | 4 | wakeups (remote wakeup requests sent to the host) |
| 50 | 4 | boot_protocol_sets (SET_PROTOCOL(boot) received on interface 0; BIOS diagnostics) |
| 54 | 1 | devices (connected devices, Bluetooth and virtual) |
| 55 | 1 | bt_state: 0 off, 1 starting, 2 working, 3 failed |
| 56 | 1 | pairing_state: 0 idle, 1 scanning, 2 pairing |

Reset reasons: 0 unknown, 1 power-on, 2 brown-out, 3 run-pin, 4 debugger,
5 watchdog-timeout, 6 software (reboot command, picotool, bootrom),
7 glitch, 8 rescue.

### Device entry (LIST_DEVICES)

`[total][index][addr 6][atype][class u24][flags][slot, 0xFF = none][battery u8][battery_age u16][security][key_size][mm][name...]`;
class: Classic class of device, or BLE GAP appearance (0 = unknown). Name up
to 24 bytes. battery: percent 0..100 as the device last reported it, 0xFF =
never reported; for a device that isn't connected, its last report before
it disconnected (kept in RAM until the bridge restarts). battery_age: seconds
since that report (saturates at 65534), 0xFFFF = never. Flags:

| Bit | Meaning |
| --- | --- |
| 0 | connected |
| 1 | report protocol: input is parsed with the device's report descriptor (M6); 0 = boot protocol (or not connected) |
| 2 | keyboard keys (with bit 1) |
| 3 | consumer (media) keys |
| 4 | mouse (buttons, X/Y) |
| 5 | Apple Fn key (F-row translated, setting 8) |
| 6 | keyboard LEDs (output report) |
| 7 | battery charging (with a known battery level) |

security: what the pairing achieved (SECURITY.md SEC-16), read from the
stored key, so it is there for devices that aren't connected too:

| Bit | Meaning |
| --- | --- |
| 0 | known: a key is stored and the other bits are valid |
| 1 | Secure Connections (P-256) |
| 2 | authenticated: a passkey or number was compared (MITM protection) |
| 3 | legacy PIN pairing (pre-2.1 keyboard) |

Clients label the pairing strong, unauthenticated or weak from these bits and
the address type (an LE bond without bit 1 is LE legacy pairing, which is
weak), and the encryption AES-CCM (LE, or Classic with bit 1) or E0; see
SECURITY.md "What the pairing labels mean". key_size: encryption key size in bytes (Classic: of the live
link, 0 when not connected; BLE: of the stored key); 0 = unknown.

mm: Magic Mouse 2 multitouch (M9). Low 4 bits: 0 not a Magic Mouse (or not
connected), 1 enabling, 2 on (the mouse accepted it), 3 refused (points and
clicks only), 4 not sent (control channel stayed busy), 5 off (settings 9
and 10 are both 0). Bit 7: reports in multitouch format have arrived, so the
mode really is on.

### Stats (GET_STATS)

For benchmarks (M4). The window starts at boot and again after a request with
flag bit 0.

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | window_ms: length of the window so far |
| 4 | 4 | loops: main-loop passes in the window (the loop sleeps between passes when idle, so window / loops is the pass period) |
| 8 | 4 | loop_max_us: longest pass (busy time, excluding the sleep) in the window |
| 12 | 4 | reports_ignored: device reports not used (other report IDs, malformed); expected with some devices, since boot |
| 16 | 1 | kbq_max: keyboard state queue high-water mark since boot (8 = it overflowed; see `reports_dropped`) |
| 17 | 1 | busy_pct: share of the window spent working rather than sleeping, 0..100 |
| 18 | 1 | slots: device table size (BRIDGE_MAX_DEVICES, at most 7) |
| 19 | 4 | rate_limited: reports dropped since boot because one Bluetooth device sent more than 1000 in a second (SECURITY.md SEC-30) |
| 23 | 5 × slots | per slot: `[kind u8][reports u32]`: kind as INJECT GET (0 free); reports accepted since the device connected |

### Settings

A Settings list is a sequence of entries `[id u8][size u8][value, size bytes]`.
GET_SETTINGS returns every setting in id order.

| Id | Name | Size | Range | Default | Notes |
| --- | --- | --- | --- | --- | --- |
| 1 | force_6kro | 1 | 0..1 | 0 | keyboard reports always on interface 0 (M2) |
| 2 | classic_supervision_ms | 2 | 500..32000 | 2000 | link supervision timeout for new Classic links |
| 3 | ble_supervision_ms | 2 | 500..32000 | 2000 | supervision timeout requested for new BLE links (the keyboard may later negotiate its own) |
| 4 | log_level | 1 | 0..4 | 1 | 0 debug, 1 info, 2 warn, 3 error, 4 none. Release builds compile debug out |
| 5 | classic_led_mode | 1 | 0..4 | 0 | Classic LED output framing: 0 auto (match the keyboard's input reports), 1 interrupt no ID, 2 interrupt ID 1, 3 SET_REPORT no ID, 4 SET_REPORT ID 1. Diagnostics |
| 6 | classic_reconnect | 1 | 0..1 | 1 | page bonded Classic devices that don't reconnect by themselves: after boot or a link loss, 3 s grace, then backoff 1 s doubling to 60 s, for 5 minutes (M5) |
| 7 | report_protocol | 1 | 0..1 | 1 | 1: use each device's report descriptor (media keys, mice, NKRO), boot protocol only when the descriptor has nothing usable. 0: boot protocol for every device (M5 behaviour, diagnostics). Applies to new connections |
| 8 | apple_fn_mode | 1 | 0..2 | 1 | Apple keyboards' F-row: 0 F-keys as sent, 1 media keys (Fn+F-key gives the F-key, as on a Mac), 2 F-keys (Fn+F-key gives media). In 1 and 2, Fn+Backspace/Enter/arrows give Delete/Insert/Home/End/Page Up/Page Down |
| 9 | magic_mouse_scroll | 1 | 0..63 | 48 | Magic Mouse 2 scrolling from finger drags on its surface (M9): 0 off, 1 (slow) .. 63 (fast), one wheel or pan detent per (64 − value) × 7 touch units (Linux hid-magicmouse's `scroll_speed`, whose default is 32; 48 was preferred on hardware). Multitouch mode is switched on when the mouse connects, if this or setting 10 is non-zero then |
| 10 | magic_mouse_middle | 1 | 0..1 | 0 | Magic Mouse 2: a click with one finger in the middle of the surface is a middle click, at the left or right edge a left or right click (Linux's `emulate_3button`). Needs multitouch mode (see 9) |

Settings are saved to flash (BTstack's TLV store, tag `BRST`) on every
change and loaded at boot; firmware updates keep them. SET_SETTING errors: UNSUPPORTED for an unknown id, BAD_LENGTH if
`size` doesn't match the setting or the request length, BAD_VALUE if out of
range. A failed SET_SETTING leaves the value unchanged.

### INJECT

Compiled only with `BRIDGE_ENABLE_INJECT` (default in Debug builds; GET_INFO
build flag bit 1). Without it, INJECT returns UNSUPPORTED. It creates virtual
devices in the same device table as Bluetooth devices and feeds them the same
way, so the whole keyboard pipeline can be tested over USB. INJECT can only
drive virtual devices; other slots return BAD_VALUE.

The request payload starts with an op byte:

| Op | Name | Request | Response |
| --- | --- | --- | --- |
| 1 | CONNECT | `[1]` | `[slot]`; BUSY when the table is full. The current host LED state is pushed to it |
| 2 | KEYBOARD | `[2][slot][mods][keys...]` up to 56 keys | none. The full set of keys held now (boot-report semantics, any count); none = all released. Usage 0x01-0x03 keeps the previous keys |
| 3 | CONSUMER | `[3][slot][usage u16]` | none. 0 = released |
| 4 | MOUSE | `[4][slot][buttons][dx i16][dy i16][wheel i8][pan i8]` | none |
| 5 | DISCONNECT | `[5][slot]` | none. Releases everything the device held |
| 6 | GET | `[6][slot]` | `[kind][leds]`: kind 0 none, 1 virtual, 2 Classic, 3 BLE; leds = state last pushed to the device. Works on any slot |
| 7 | SCHEDULE | `[7][slot][delay s, 1..255][mods][key]` | none. Presses the key after the delay and releases it 100 ms later, for wakeup and BIOS tests run while the host is asleep or rebooting. One pending schedule; a new one replaces it |

Errors: BAD_LENGTH for a wrong size, BAD_VALUE for an unknown op, a slot that
isn't a virtual device, or a zero delay.

## Events

| Id | Name | Payload |
| --- | --- | --- |
| 0x01 | LOG | `[level u8][flags u8][text, up to 57 bytes]` |
| 0x02 | SCAN_RESULT | `[addr 6][atype][class u24][rssi i8, 127 = unknown][name...]`, name up to 48 bytes UTF-8. Classic: only HID peripherals (major class 0x05), class = class of device. BLE: devices advertising the HID service (0x1812) or a HID appearance, class = appearance (0 = unknown). Each device once per scan, again if its name arrives later (BLE: usually in the scan response) |
| 0x03 | PAIRING_PASSKEY | `[addr 6][passkey u32]`: the user types it (6 digits, leading zeros) on the keyboard, then Enter |
| 0x04 | PAIRING_PIN | `[addr 6][pin ascii]`: legacy pairing (only when PAIR allowed it); a random 6-digit PIN the user types then Enter |
| 0x05 | DEVICE_STATE | `[addr 6][state][status][slot, 0xFF = none]`. State: 1 pairing, 2 paired, 3 connected, 4 disconnected, 5 failed (status = HCI error code), 6 forgotten, 7 scan complete (addr zero) |
| 0x06 | BATTERY | `[addr 6][level u8, percent][flags u8: bit 0 charging]`: a connected device reported a new battery level or charging state (or its first). Sources: HID battery fields in its report descriptor (Absolute State Of Charge 0x85:0x65 is already percent; Battery Strength 0x06:0x20 is scaled over its logical range), or the BLE Battery Service. Never estimated |
| 0x07 | PRESENCE_REQUIRED | `[cmd u8][timeout_s u8]`: command `cmd` waits for a press of the bridge's button, at most `timeout_s` seconds (see Presence confirmation) |

**LOG**: one log line, UTF-8, no trailing newline. Lines longer than 57 bytes
are split across consecutive events; every chunk except the last has flag
bit 0 (`MORE`) set. A seq gap inside a line means part of it was lost.
