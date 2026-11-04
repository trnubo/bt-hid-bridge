# Config protocol

Version **1**. Used by `bridgectl` and (from M7) the WebHID page, over USB
interface 2 (vendor usage page `0xFF00`, usage `0x01`).

Any change to this file must update `test_vectors.json` in the same commit and
bump the protocol version if it is not backwards compatible. The firmware
(`firmware/src/core/proto*.c`, via `tests/test_proto_vectors.c`) and
`bridgectl` (`tools/bridgectl/tests/test_proto.py`) both test against the vectors.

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
| 5 | BUSY | reserved |

On any error the response payload is empty.

## Commands

| Id | Name | Request payload | Response payload |
| --- | --- | --- | --- |
| 0x01 | GET_INFO | none | Info (42 bytes) |
| 0x02 | GET_STATUS | none | Status (46 bytes) |
| 0x03 | LOG_SUBSCRIBE | `[enable u8]` (0/1) | none |
| 0x04 | REBOOT | none | none; reboots ~50 ms after the response is sent |
| 0x05 | REBOOT_BOOTSEL | none | none; reboots into the UF2 bootloader |
| 0x06 | GET_SETTINGS | none | Settings list |
| 0x07 | SET_SETTING | one Settings entry | the stored entry, echoed |
| 0x10 | INJECT | (M2) | |
| 0x20..0x24 | SCAN_START, SCAN_STOP, PAIR, FORGET, LIST_DEVICES | (M3) | |

Commands with no request payload reject a non-empty one with BAD_LENGTH.

Log subscription is cleared on USB unmount or re-enumeration; the host must
subscribe again.

### Info

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | protocol version |
| 1 | 3 | firmware major, minor, patch |
| 4 | 2 | build flags: bit 0 debug build, bit 1 INJECT compiled in, bit 2 picotool reset interface |
| 6 | 20 | git describe, ASCII, zero-padded (truncated to 20) |
| 26 | 16 | board name, ASCII, zero-padded |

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
| 10 | 4 | reports_in (from Bluetooth devices and INJECT) |
| 14 | 4 | reports_out (HID input reports sent to the host) |
| 18 | 4 | reports_dropped |
| 22 | 4 | cfg_rx (config output reports received) |
| 26 | 4 | cfg_tx (config input reports sent) |
| 30 | 4 | cfg_errors (malformed or overlapping requests) |
| 34 | 4 | events_dropped (config frames that didn't fit the send queue) |
| 38 | 4 | raw POWMAN CHIP_RESET at boot |
| 42 | 4 | raw WATCHDOG REASON at boot |

Reset reasons: 0 unknown, 1 power-on, 2 brown-out, 3 run-pin, 4 debugger,
5 watchdog-timeout, 6 software (reboot command, picotool, bootrom),
7 glitch, 8 rescue.

### Settings

A Settings list is a sequence of entries `[id u8][size u8][value, size bytes]`.
GET_SETTINGS returns every setting in id order.

| Id | Name | Size | Range | Default | Notes |
| --- | --- | --- | --- | --- | --- |
| 1 | force_6kro | 1 | 0..1 | 0 | keyboard reports always on interface 0 (M2) |
| 2 | classic_supervision_ms | 2 | 500..32000 | 2000 | link supervision timeout (M3) |
| 3 | ble_supervision_ms | 2 | 500..32000 | 2000 | (M4) |
| 4 | log_level | 1 | 0..4 | 1 | 0 debug, 1 info, 2 warn, 3 error, 4 none. Release builds compile debug out |

Settings are kept in RAM until M3, when they move to the BTstack TLV flash
store. SET_SETTING errors: UNSUPPORTED for an unknown id, BAD_LENGTH if
`size` doesn't match the setting or the request length, BAD_VALUE if out of
range. A failed SET_SETTING leaves the value unchanged.

## Events

| Id | Name | Payload |
| --- | --- | --- |
| 0x01 | LOG | `[level u8][flags u8][text, up to 57 bytes]` |
| 0x02 | SCAN_RESULT | (M3) |
| 0x03 | PAIRING_PASSKEY | (M3) |
| 0x04 | PAIRING_PIN | (M3) |
| 0x05 | DEVICE_STATE | (M3) |

**LOG**: one log line, UTF-8, no trailing newline. Lines longer than 57 bytes
are split across consecutive events; every chunk except the last has flag
bit 0 (`MORE`) set. A seq gap inside a line means part of it was lost.
