# SPEC: Pico 2 W Bluetooth-to-USB Keyboard Bridge

This document is the implementation spec for an agent (or human) building the firmware and tools. Read it fully before writing code. Work milestone by milestone (§9); do not start a milestone until the previous one's acceptance criteria pass.

---

## 1. Purpose

Make a Bluetooth keyboard on a PC behave like it does on a Mac: always connected, instantly ready, usable from power-on (BIOS, disk-encryption prompt) and able to wake the machine.

The bridge is a Raspberry Pi Pico 2 W that holds the Bluetooth links and bonds itself and presents a standard **wired USB HID keyboard (and mouse)** to the host. Because the host only sees USB, the bridge works before any OS Bluetooth stack loads, works on machines without Bluetooth, and can wake the host via USB remote wakeup.

Secondary use: carry one Bluetooth keyboard plus the bridge to manage BIOS/console on many machines (repair shops, server rooms, data centres) instead of carrying wired keyboards.

## 2. Scope

### In scope
- Several Bluetooth HID devices connected at once (target 3–4; final number set by benchmark in M4).
- Bluetooth Classic (BR/EDR) **and** BLE devices in the same firmware, with multiple stored bonds.
- Keyboards (boot + NKRO), media/consumer keys, mice.
- All pairing methods devices ask for: Just Works, passkey entry (bridge displays code, user types it on the keyboard), legacy PIN.
- USB remote wakeup on any keypress from any device.
- Configuration and debugging over a vendor HID interface: CLI first, WebHID page later.

### Out of scope (decided)
- **Wi-Fi.** Never started. The CYW43439 radio is dedicated to Bluetooth.
- Non-HID Bluetooth profiles (audio, serial, etc.).
- Boot mouse interface.
- Passing Bluetooth report descriptors through to USB. The USB descriptor is fixed; Bluetooth input is translated into it.

### Deferred
- Mouse scroll smoothing and high-resolution scroll (resolution multiplier). See timothyb89/bt2usb.

## 3. Hardware and toolchain

| Item | Choice |
| --- | --- |
| Board | Raspberry Pi Pico 2 W (RP2350 + CYW43439). `PICO_BOARD=pico2_w` |
| SDK | pico-sdk 2.2.x (pin the exact version in the repo) |
| Bluetooth | BTstack as bundled in pico-sdk (`pico_btstack_classic`, `pico_btstack_ble`, `pico_btstack_cyw43`) |
| USB | TinyUSB as bundled in pico-sdk (device mode) |
| Build | CMake + Ninja, Arm GNU Toolchain |
| Host tests | Host GCC/Clang, CMake/CTest, Unity (or equivalent minimal C test framework) |
| CLI | Python 3 + `hidapi` (`pip install hidapi`), package name `bridgectl` |
| Debug | Raspberry Pi Debug Probe (SWD + UART). Logs over UART on GP0/GP1 |
| Flashing | `picotool` over USB, using the reset interface (§5.7), so the device never needs unplugging. SWD via the Debug Probe as a fallback |

USB IDs: use VID `0x2E8A` with a placeholder PID during development. Before any public release, request a PID through Raspberry Pi's USB PID program (raspberrypi/usb-pid on GitHub).

Do **not** enable USB CDC stdio: we own the USB descriptor. Logs go to UART and to the config interface log stream.

## 4. Architecture

### 4.1 Execution model
Single-threaded, single core, cooperative:

```c
for (;;) {
    cyw43_arch_poll();   // drives BTstack (use pico_cyw43_arch_poll)
    tud_task();          // TinyUSB device
    app_task();          // timers, status LED, flush pending reports
    watchdog_update();
}
```

- Use the `pico_cyw43_arch_poll` variant so BTstack callbacks, TinyUSB callbacks and app code all run on the same thread. **No locks are needed and none should be added.**
- Nothing in the loop may block or busy-wait. All waits are timers (BTstack run-loop timers or `absolute_time_t` checks).
- Only move to a background/IRQ or dual-core model if profiling shows a real latency problem. Document the decision if it happens.

### 4.2 Layers

```
            +--------------------------------------+
            |  app/  (wiring, main loop, config)   |
            +--------------------------------------+
               |                |               |
   +-----------v---+   +--------v-------+   +---v-------------+
   | bt/ adapters  |   |  core/ (pure)  |   | usb/ adapters   |
   | BTstack calls |-->| merge, router, |-->| TinyUSB calls,  |
   | -> core events|   | devices, proto |   | descriptors     |
   +---------------+   +----------------+   +-----------------+
```

- **core/** is portable C with **no pico-sdk, BTstack or TinyUSB includes**. It holds all decision logic and is fully unit-tested on the workstation.
- **bt/** and **usb/** are thin adapters: translate library callbacks into core calls and core outputs into library calls. Keep logic out of them.
- Core outputs go through a small interface (function pointers or a `core_io` struct) so host tests can capture them.

### 4.3 Repository layout

The original plan; the layout as built is in DEVELOPMENT.md.

```
firmware/
  CMakeLists.txt
  src/app/        main.c, app.c, settings.c
  src/core/       devices.c, kb_merge.c, mouse_merge.c, router.c, leds.c,
                  proto.c (config protocol codec), log.c, ring.h
  src/usb/        usb_descriptors.c, usb_hid.c, tusb_config.h
  src/bt/         bt_gap.c, bt_classic_hid.c, bt_ble_hid.c, bt_pairing.c,
                  btstack_config.h
  src/platform/   storage.c, status_led.c, reset_reason.c
tests/            host unit tests for core/ (CMake + CTest)
fuzz/             libFuzzer harnesses for parsers
protocol/         PROTOCOL.md, test_vectors.json (shared by C and Python tests)
tools/bridgectl/  Python CLI
web/              WebHID page (M7)
docs/hw-tests/    manual hardware test checklists, one per milestone
```

## 5. USB device design

Three HID interfaces plus a vendor reset interface for picotool (§5.7). Interface order matters: the boot keyboard must be interface 0, because some KVMs and BIOSes only use the first interface. The HID layout matches QMK's (verified on a Keychron K10 Pro).

| # | Interface | Report IDs | Endpoints | Contents |
| --- | --- | --- | --- | --- |
| 0 | Boot keyboard | None | IN 8 B, bInterval 1 | Subclass 1, protocol 1. Input `[mods][reserved][k1..k6]`; LED output report (via control `SET_REPORT`) |
| 1 | Extended | Yes | IN 32 B, bInterval 1 | ID 1 NKRO keyboard (+ LED output report), ID 2 consumer, ID 3 mouse |
| 2 | Config | None | IN 64 B + OUT 64 B | Vendor usage page `0xFF00`, usage `0x01`. Fixed 64-byte input and output reports |

Configuration descriptor sets **Remote Wakeup** in `bmAttributes`.

### 5.1 Report formats

| Report | Bytes |
| --- | --- |
| Boot keyboard (iface 0) | `mods, 0x00, k1..k6` (8 bytes) |
| NKRO (iface 1, ID 1) | `0x01, mods, bitmap[16]` covering usages 0x00–0x7F |
| Consumer (iface 1, ID 2) | `0x02, usage_lo, usage_hi` |
| Mouse (iface 1, ID 3) | `0x03, buttons, x_lo, x_hi, y_lo, y_hi, wheel, pan` (x/y int16, wheel/pan int8) |

Validate every descriptor with `hid-decode` (hid-tools) as part of host CI (§8.1).

### 5.2 Keyboard routing (boot vs NKRO)

Every keystroke goes out through **exactly one** interface. The OS treats every keyboard interface as a real keyboard, so sending on both types each key twice.

- Host sends `SET_PROTOCOL(boot)` to interface 0 (a BIOS) → keyboard reports go to interface 0; interface 1 sends no keyboard reports.
- Otherwise (report protocol, the default after reset) → keyboard reports go to interface 1 as NKRO; interface 0 is silent.
- Setting `force_6kro` → always use interface 0.
- Consumer and mouse reports always go to interface 1.
- Bus reset or re-enumeration → protocol returns to report mode.

Known risk: a BIOS that never sends `SET_PROTOCOL(boot)` would get no keys. `force_6kro` is the workaround; record BIOS test results in `docs/hw-tests/`.

### 5.3 Merging devices

The host sees one keyboard and one mouse regardless of how many Bluetooth devices are connected.

- Keep per-device state: modifiers and pressed keys (NKRO bitmap internally).
- On any change, recompute the merged state from all devices:
  - modifiers = OR of all devices
  - NKRO bitmap = OR of all devices
  - 6KRO = union of pressed keys; if more than 6, send `0x01` (ErrorRollOver) in all six slots
- Send only when the merged report changes.
- Never lose a transition: if the keyboard state changes again before the previous state reached the host (a press and release inside one USB poll, e.g. a burst of Bluetooth packets), queue the previous state and send the states in order, one per poll. Queue depth 8; overflow is counted in `reports_dropped`.
- Mice: forward movement as it arrives (sum deltas if several arrive before a send), OR the buttons, add wheel/pan.
- Media keys: per-device current usage; send the most recent press, send 0 when all released.

### 5.4 Stuck-key prevention (required)

A key held when a device drops must be released on the host, or it auto-repeats until the bridge is reset.

- On device disconnect or link loss: clear that device's state, recompute, send the merged report immediately.
- On USB bus reset or resume: re-send the current merged state.
- Link loss is only detected after the link supervision timeout. Set short timeouts (configurable; start with ~2 s Classic, ~2 s BLE) and tune in M5. Only the central sets it: keyboards that page the bridge to reconnect usually switch roles after the link is up, and BTstack writes the timeout only at connection complete, so the bridge writes it again after the role switch.

### 5.5 Lock-key LEDs

- Accept LED output reports from interface 0 and interface 1 (OSes may send to either or both).
- Store the latest LED state.
- Fan it out to every connected keyboard: Classic via an output report on the HID interrupt channel (`DATA|Output`, as Linux and Windows send LEDs; some keyboards ignore `SET_REPORT` on the control channel), framed as its report descriptor's LED output report in report protocol, else like the keyboard's own input reports (with report ID 1 if it sends them, see §6.3); BLE via a write to the output report characteristic (the descriptor's LED report, or the boot keyboard output report). Devices without an LED output report (mice) get nothing. Setting `classic_led_mode` can force another framing for diagnosis.
- Push the stored state to each keyboard when it **connects or reconnects**.

### 5.6 Remote wakeup

- When USB is suspended, the host has enabled remote wakeup, and a key, media key or mouse button is newly pressed on any device: call `tud_remote_wakeup()`.
- Mouse movement, wheel and pan never wake the host (a bumped desk shouldn't), and motion during suspend is discarded.
- Drop the waking press (do not queue it) so no stray character is typed and nothing is clicked: a key, media key or mouse button pressed during suspend stays masked until it is released. Its later release is harmless.
- Keep Bluetooth connectable during USB suspend (§6.4).
- Expose suspend state and "wakeup enabled by host" in the status command.

### 5.7 picotool reset interface

Include the pico-sdk's USB reset interface as the **last** interface (index 3): vendor class `0xFF` with the reset subclass/protocol from `pico/usb_reset_interface.h`. The SDK's implementation lives in `pico_stdio_usb/reset_interface.c`; we don't use stdio USB, so register an equivalent TinyUSB application class driver ourselves.

This lets picotool reboot the running firmware into BOOTSEL and load new firmware without touching the device:

```bash
picotool load -u -v -x -f --vid 0 build/bridge.uf2   # -f: force BOOTSEL via the reset interface
picotool reboot -u -f --vid 0                         # just reboot into BOOTSEL
```

`--vid 0` (with no `--pid`) is required: picotool only auto-detects Raspberry Pi's own PIDs, and `--vid 0` makes it accept any device exposing the reset interface, then follow it into BOOTSEL by serial number. `--vid 0x2E8A --pid <ours>` does not work, because picotool also applies that filter to the BOOTSEL device after the reboot. In `picotool reboot`, `-u` must come before the device-selection options. Add `--ser <serial>` when several Picos are attached.

- Build option `BRIDGE_ENABLE_RESET_IFACE`, default ON (since M10: ON in Debug builds only).
- Linux needs a udev rule for non-root picotool access; Windows needs the WinUSB driver bound to this interface (e.g. via Zadig). Document both (DEVELOPMENT.md).
- Bonds and settings live in a reserved flash region that firmware loads don't touch; verify in M3 that bonds survive an update. Never run `picotool erase` in the normal workflow.
- The config protocol's `REBOOT_BOOTSEL` stays as a second route.

## 6. Bluetooth design

### 6.1 Stack configuration
- `ENABLE_CLASSIC` and `ENABLE_BLE` both on.
- `MAX_NR_HID_HOST_CONNECTIONS`, `MAX_NR_HIDS_CLIENTS`, `MAX_NR_HCI_CONNECTIONS` and the link-key / LE device DB sizes derive from one constant `BRIDGE_MAX_DEVICES` (start at 4; CMake cache variable, 1..8). RAM is not the limit: each device slot costs about 2.3 KB.
- Bonds persist via BTstack's TLV flash storage. App settings use the same TLV store with app-specific tags.

### 6.2 Discovery and pairing
- Pairing is one device at a time, started explicitly by the config interface (`SCAN_START`).
- Classic: inquiry, filter by Class of Device major class 0x05 (Peripheral).
- BLE: scan for advertisements with the HID service UUID (0x1812), or a HID GAP appearance when the UUID list didn't fit; active scanning, since names usually arrive in the scan response. Classic inquiry and the BLE scan run together for the requested time.
- Report scan results as events to the CLI; the user picks one with `PAIR`.
- IO capability **DisplayOnly** (Classic SSP and BLE SM), bonding on, Secure Connections allowed:
  - Keyboard KeyboardOnly → passkey entry. Emit a `PAIRING_PASSKEY` event with the 6-digit code for the CLI/web page to display.
  - Keyboard NoInputNoOutput → Just Works.
  - Legacy PIN request → answer `0000` and emit an event telling the user to type `0000` + Enter. (Superseded in M10: legacy PIN only when PAIR allows it, with a random 6-digit PIN.)
- Only HID devices are accepted. Reject other connection attempts.

### 6.3 HID data
- Report protocol is preferred on both transports (M6, setting `report_protocol`, default on): the device's report descriptor (Classic: SDP; BLE: report map) is parsed in core/ (`hid_desc.c`) into the fields the bridge translates: keyboard modifiers, key arrays and NKRO bitmaps, consumer arrays and bits, mouse buttons, relative X/Y/wheel/AC Pan (only inside a Mouse or Pointer application collection), Apple's Fn bit, and the keyboard LED output report. Joysticks, absolute pointers, vendor pages and features only advance offsets. A descriptor with no keys, consumer keys or mouse falls back to boot protocol. Each device's keyboard is the OR of its keyboard reports (a 6KRO and an NKRO report, say), so a report for one ID never releases keys held in another.
- Classic: BTstack HID host (see `hid_host_demo.c`). Outgoing connections use BTstack's report mode (SDP, then control and interrupt channels); boot protocol, when needed, is requested afterwards: BTstack's boot mode sends SET_PROTOCOL before opening the interrupt channel, and the Apple Magic Keyboard doesn't answer until both channels exist. Incoming connections are accepted in report mode and BTstack queries SDP once both channels are up; reports that arrive before the descriptor go through the boot keyboard heuristics below (not for devices whose class of device says mouse).
- Boot heuristics (boot protocol and the pre-descriptor window): some keyboards accept `SET_PROTOCOL(boot)` but keep sending report-protocol framing (Keychron K10 Pro: keyboard reports as ID 1 with the boot layout, plus other report IDs). Once a connection shows ID-1 framing, only ID 1 is parsed as a keyboard report; other IDs are dropped (counted), never read as boot reports.
- LED output reports use the descriptor's LED report (ID, bit position, length) in report protocol; the boot framings of §5.5 otherwise.
- BLE: BTstack HIDS client (HID over GATT), report mode with the report map; if the map is unusable the client is restarted in boot mode. Vendors rarely test BLE boot mode (desktop OSes use report mode): the Dell Mouse accepts boot protocol but sends a fixed, meaningless boot mouse report, so boot mouse reports are only used in that fallback, never with `report_protocol` 0.
- Apple keyboards (a descriptor with Apple's Fn bit, vendor page 0xFF usage 0x03) send plain F1..F12; the bridge translates the F-row to consumer usages as macOS does (brightness, Mission Control, Launchpad, media, volume), Fn+F-key giving the F-key, and Fn+Backspace/Enter/arrows to Delete/Insert/Home/End/Page Up/Page Down. Setting `apple_fn_mode` picks media first (default), F-keys first, or off. The choice is made when a key goes down and kept until it's released, so changing Fn mid-press can't leave a key stuck.
- All report parsing lives in core/ (pure functions over byte buffers) and is fuzzed (`fuzz/fuzz_hid.c` for descriptors and report-protocol input).

### 6.4 Connection management
- Page scan always on (bridge connectable) so bonded Classic keyboards can reconnect by paging it. Not discoverable except while pairing.
- Accept incoming HID connections from bonded devices.
- For bonded devices that do not reconnect on their own, the bridge pages them with backoff (core/reconnect.c, setting `classic_reconnect`): after boot or a link loss, a 3 s grace period for the device to come back itself, then pages one device at a time, backoff 1 s doubling to 60 s, for at most 5 minutes (a switched-off keyboard isn't paged forever). Pages time out after 2.56 s (not 5.12 s), since the radio doesn't page scan while paging.
- BLE: the bridge is always the central and never advertises. Bonded BLE devices are kept in the controller's filter accept list and the bridge connects whenever one of them advertises. Devices using resolvable private addresses need the controller's address resolution (BTstack `ENABLE_LE_PRIVACY_ADDRESS_RESOLUTION`; used when the controller supports it). This background connect is paused while a pairing scan or pairing connect runs (one outgoing LE connection at a time in BTstack), and while the device table is full (a refused device would advertise again at once: a connect/refuse loop); it resumes when a slot frees.
- `PAIR` always pairs afresh, deleting any old keys for that address first (a reset keyboard has lost its half).
- Classic outgoing connects are serialized: BTstack's HID host runs one SDP query at a time through one shared request, and a report-mode connect issued while another connection's query is queued is never started and can't be cancelled (that address is then refused until reboot; seen in M7). A pairing connect waits until no connection is in its SDP stage (an outgoing connect not yet open, or a connection waiting for its descriptor), and reconnect pages hold off likewise.
- Pairing connects page with the default 5.12 s timeout; background reconnect pages keep 2.56 s (a device just switched on to pair can answer late; M7 saw a 2.56 s page time out).
- Reconnect latency (keypress on an idle keyboard → key typed) is a key metric, measured in M5. The firmware logs `latency: slot N first report X ms after first contact (HID open at Y ms)`, from the incoming connection request (or our page / LE connection) to the first input report.
- The main loop sleeps (WFE via `cyw43_arch_wait_for_work_until`, 1 ms timeout) when there is no work; Bluetooth work wakes it at once, USB events wait at most 1 ms.

## 7. Config protocol (vendor HID interface)

Defined in `protocol/PROTOCOL.md`; this section is the starting point. CLI and later the WebHID page use the same protocol.

All reports are 64 bytes:

```
byte 0  type     1=request, 2=response, 3=event
byte 1  cmd      command or event id
byte 2  seq      request sequence number, echoed in the response
byte 3  status   0=ok, else error code (responses only)
byte 4  len      payload length (0..59)
byte 5+ payload
```

Initial commands (M1 unless noted):

| Command | Purpose |
| --- | --- |
| `GET_INFO` | Firmware version, git hash, protocol version, board, build flags |
| `GET_STATUS` | USB state (suspended, protocol per interface, wakeup enabled), LED state, counters (reports in/out, drops), uptime, reset reason |
| `LOG_SUBSCRIBE` | Stream log lines as events |
| `REBOOT`, `REBOOT_BOOTSEL` | Restart, or restart into the UF2 bootloader |
| `GET_SETTINGS`, `SET_SETTING` | e.g. `force_6kro`, supervision timeouts |
| `INJECT` (debug builds only) | Create a virtual device slot and feed it keyboard/mouse/consumer reports, or disconnect it. Uses the same device table as Bluetooth devices |
| `SCAN_START`, `SCAN_STOP` (M3) | Discovery; results arrive as `SCAN_RESULT` events |
| `PAIR`, `FORGET`, `LIST_DEVICES` (M3) | Device management |
| `GET_STATS` (M4) | Benchmark counters: main-loop timing, per-device report counts, ignored reports, keyboard queue high-water mark |

Events: `LOG`, `SCAN_RESULT`, `PAIRING_PASSKEY`, `PAIRING_PIN`, `DEVICE_STATE`.

`INJECT` is compiled only when `BRIDGE_ENABLE_INJECT=ON`. It lets the whole keyboard pipeline (merge, routing, LEDs, stuck-key release, wakeup) be tested on real USB before any Bluetooth code exists.

The protocol codec (encode/decode) is in core/ and tested against `protocol/test_vectors.json`. The Python CLI tests use the same vectors.

## 8. Testing

### 8.1 Workstation (no hardware)

Must pass in CI on every change:

- **Firmware build** for `pico2_w` (Release and Debug), with a size report.
- **Host unit tests** for all of core/: merge (modifiers, NKRO OR, 6KRO rollover), routing (protocol changes, force_6kro, bus reset), stuck-key release on disconnect, LED fan-out and push on connect, wakeup decision (drop waking key), device table, protocol codec, BT report parsers.
- **Sanitizers**: host tests built with ASan + UBSan.
- **Fuzzing**: libFuzzer harnesses for every parser that reads radio or host data (BT reports, report descriptors, config protocol frames). Run briefly in CI, longer locally.
- **Descriptor check**: a host tool dumps the USB report descriptors as bytes; CI decodes them with `hid-decode` and diffs against a checked-in expected output.
- **CLI tests**: Python unit tests for the codec against shared test vectors, and CLI commands against a fake transport.
- **Static analysis**: `-Wall -Wextra -Werror -Wshadow -Wconversion` (firmware code, not vendor code), plus clang-tidy or cppcheck.

### 8.2 Real device required

| Area | How |
| --- | --- |
| USB enumeration, descriptors as the host sees them | `lsusb -v`, `hid-decode` on `/sys/class/hidraw/hidrawN/device/report_descriptor` |
| Keyboard pipeline via `INJECT` | `bridgectl selftest`: inject reports, read back from hidraw of interfaces 0 and 1, assert bytes. Semi-automated |
| Boot protocol in a real BIOS/UEFI, disk-encryption prompt | Manual, per machine; record results |
| Remote wakeup | Suspend host, inject or press a key, confirm wake. Check Linux `/sys/bus/usb/devices/*/power/wakeup` and Windows Device Manager setting |
| Pairing methods, bonds surviving power cycles | Real keyboards that need each method |
| Concurrent connections, Classic + BLE mixed | Real devices; benchmark |
| Reconnect latency, supervision timeouts, stuck-key on battery pull | Real devices, timed |
| LED fan-out | Toggle Caps Lock on host, watch keyboards |
| Power draw in USB suspend | USB power meter |
| Control traffic (`SET_PROTOCOL`, `SET_REPORT`, wakeup) | `usbmon` + Wireshark |

Recommended hardware-in-the-loop rig (from M3): a second Pico W running arduino-pico `KeyboardBT` (Classic) or `KeyboardBLE`, scripted over its own USB serial, acting as a test keyboard. This makes pairing, reconnect and stuck-key tests repeatable.

### 8.3 Flashing policy

Device time is slow and needs a human, so flash rarely and make every flash count.

- Do as much as possible on the workstation first. A flash is only justified when host tests, sanitizers and the descriptor check all pass **and** the change needs device verification.
- Batch changes: one flash should cover a set of related changes, not one tweak.
- Before flashing, write down what this flash will verify (which `docs/hw-tests/` steps, which `selftest` cases).
- Never flash to find out whether something compiles or to "try" a fix. Reproduce a hardware bug in a host test first where possible, fix it there, then flash once to confirm.
- Make each flash informative: add logs and `GET_STATUS` counters for the behaviour under test, so one session gives enough data to diagnose a failure.
- The agent asks the human before starting a hardware session and states the planned flashes and tests.
- Record each hardware session in the milestone's `docs/hw-tests/` file: firmware git hash, what was tested, results.

### 8.4 Rules for agents on hardware testing
- **Never claim a device-only behaviour works without a human confirming it.** For each milestone, write `docs/hw-tests/Mx.md` with numbered manual steps and expected results, and ask the human to run it.
- When a human reports results, record them in that file (date, host OS/machine, pass/fail, notes).
- Prefer making behaviour observable through `GET_STATUS` counters and the log stream, so failures on hardware can be diagnosed from the CLI.

## 9. Milestones

Each milestone ends with: CI green, `docs/hw-tests/Mx.md` written, human hardware sign-off.

### M0: Skeleton and tooling
- Repo layout (§4.3), CMake for firmware and host tests, CI pipeline (§8.1).
- Firmware boots, blinks status LED, logs over UART, enables watchdog, records reset reason.
- TinyUSB device with only the picotool reset interface (§5.7), so every later flash is done with `picotool load -f --vid 0` without unplugging.
- **Acceptance:** CI builds firmware and runs an empty host test suite; UF2 boots on a Pico 2 W; a second firmware build loads with `picotool load -u -v -x -f --vid 0` without touching the board.

### M1: USB composite device + config channel + CLI
- All three HID interfaces with final descriptors (§5); Remote Wakeup bit set.
- Config protocol (§7): `GET_INFO`, `GET_STATUS`, `LOG_SUBSCRIBE`, `REBOOT`, `REBOOT_BOOTSEL`, settings.
- `bridgectl` with matching commands plus `bridgectl logs`.
- **Acceptance:** Linux sees three HID interfaces with expected decoded descriptors; CLI reads info/status and streams logs; `REBOOT_BOOTSEL` enters the bootloader.

### M2: Keyboard pipeline with virtual devices
- core/: device table, merge, routing, LEDs, stuck-key release, wakeup decision.
- `INJECT` command; `bridgectl inject` and `bridgectl selftest`.
- Remote wakeup implemented and tested via injection.
- **Acceptance:** host tests cover §5.2–5.6; `selftest` passes on Linux; BIOS boot-keyboard test passes on at least one machine; host wakes from suspend on injected key.

### M3: First Bluetooth Classic keyboard
- BT stack init (Classic + BLE enabled, Wi-Fi never started), discovery, pairing with all methods and events to the CLI, bonds persisted.
- Classic HID host in boot protocol feeding the device table.
- Incoming reconnects accepted; LED state pushed on connect.
- CLI: `scan`, `pair`, `forget`, `devices`.
- **Acceptance:** a Classic keyboard pairs (with passkey shown in CLI where required), types, survives bridge and keyboard power cycles, and its held key releases when its battery is pulled (within the supervision timeout).

### M4: Multiple devices + BLE
- BLE HIDS client, scan for HID service.
- Several devices at once, Classic and BLE mixed.
- Benchmark connection count and set `BRIDGE_MAX_DEVICES`.
- **Acceptance:** documented benchmark; at least 3 mixed devices typing concurrently with correct merging; no dropped reports under fast typing (counters stay at zero).

### M5: Wakeup and reconnect hardening
- Connectable during USB suspend; bridge-initiated paging with backoff for devices that don't reconnect.
- Measure and tune reconnect latency and supervision timeouts.
- Measure power draw in suspend.
- **Acceptance:** documented reconnect latency per device; host wakes reliably from suspend via a real keyboard after the keyboard has gone idle.

### M6: Report protocol, media keys, mice
- Report-descriptor parser (core/, fuzzed) for Classic devices in report mode and BLE report maps.
- Consumer keys and mice merged into interface 1.
- Apple Fn translation (the Magic Keyboard's media keys are its F-row).
- **Acceptance:** media keys work from Classic and BLE keyboards; a Classic and a BLE mouse move the cursor and click.

### M7: WebHID page and offline controls
- Static web page (Chromium WebHID) implementing the same protocol: status, scan/pair with passkey display, forget, settings, logs. Plain HTML/CSS/JS in `web/`, no dependencies (works offline from `http://localhost`); its codec is tested against `protocol/test_vectors.json` in headless Chromium (CI).
- BOOTSEL button fallback (agreed with the human): actions on release, the status LED shows what a release would do. Under 5 s: nothing (LED on). 5–25 s: pair the first HID device found in pairing mode within 30 s (LED slow blink). 25–40 s: forget all bonds (LED fast blink; on for 2 s when done). Over 40 s: cancelled (LED off). Button pairing uses Just Works (IO capability NoInputNoOutput for that pairing only), since there's no screen for a passkey; BLE devices count only if their advertisement has a discoverable flag, so a bonded device advertising to reconnect isn't picked. The LED blinks at 1 Hz while any pairing runs. BOOTSEL is read every 20 ms from RAM (it shares the flash chip-select; ~50 µs with interrupts off).
- **Acceptance:** full pairing flow works from the web page with no CLI.

### M8: Device battery levels
- Read each connected device's battery charge and report it through the config protocol, `bridgectl` and the WebHID page.
- BLE: GATT Battery Service (0x180F, Battery Level characteristic, notifications where supported).
- Classic: HID battery reports where the device sends them (e.g. Apple keyboards send report ID 0x90 unprompted; others use a Battery Strength usage, page 0x06 usage 0x20, in their report descriptor, so this builds on M6's descriptor parser). Devices without one report "unknown".
- Protocol: battery level per device in `LIST_DEVICES` (or a new command), plus a `DEVICE_STATE`-style event when it changes; `bridgectl devices` shows it; the WebHID page shows it per device, with a low-battery warning.
- Never invent a level: only what the device reports, with when it was last reported.
- **Acceptance:** the Apple Magic Keyboard (Classic) and a BLE device show battery levels in the CLI and the web page that match what macOS or the device itself reports, within a few percent; a device without battery reporting shows "unknown".
- Also in M8 (added after M7 started):
  - **Investigate renaming Apple devices.** Done: docs/investigations/M8-apple.md; the human decided not to build the bridge-side alias (cosmetic; if ever built, it must say it applies to this bridge and pairing only). Apple keyboards and mice carry the name the last Mac gave them (e.g. "Alex's Magic Keyboard"). Find out whether the device's own name can be changed without a Mac (macOS does it over Bluetooth; how is to be determined), and otherwise offer a name stored on the bridge (an alias in the bond record, shown by the CLI and web page). Report findings and a recommendation before building.
  - **Investigate Magic Mouse gestures.** Done: docs/investigations/M8-apple.md; phase 1 is M9. Without its multitouch mode the Magic Mouse only moves and clicks (M6). Linux's hid-magicmouse enables that mode with a feature report and turns the touch reports into scrolling (and more). Find out what it takes on the bridge (enable report, touch report layout, scroll from touch motion, momentum), how it maps onto the USB mouse (wheel/pan, possibly high-resolution scroll, see Deferred in §2), and its cost; recommend scope before building.
  - **Test the Keychron K10 Pro's media keys** in report protocol (M6 couldn't: it was in use elsewhere). Unlike Apple keyboards it sends real consumer usages (QMK-style descriptor, likely an NKRO bitmap too), so it exercises the non-Apple media path from a Classic keyboard. Record its descriptor and results in docs/hw-tests.

### M9: Magic Mouse scrolling
- Phase 1 of docs/investigations/M8-apple.md: on connect, put a Magic Mouse 2 in multitouch mode (Feature SET_REPORT ID 0xF1, `02 01`; one retry after 500 ms), recognised from its descriptor (mouse report 0x12, vendor feature 0x55, battery 0x90), never by a hardcoded address.
- Parse its touch records (report 0x12: 14-byte header, 8 bytes per touch) in core/ (pure, fuzzed, host tests from recorded reports) and turn finger drags into wheel and AC Pan detents with Linux hid-magicmouse's algorithm (low resolution: the current USB mouse report).
- Setting for scrolling (off / speed) and optional middle click from the touch position. If the enable fails, the mouse stays point-and-click exactly as in M6.
- Later (with the Deferred hi-res item in §2): high-resolution wheel via a Resolution Multiplier. Not planned: momentum, swipe/pinch.
- Built as: core/magic_mouse.c (record parser, Linux's low-resolution scroll with acceleration off, `emulate_3button`), settings 9 `magic_mouse_scroll` (0 off, 1..63, default 48 as preferred on hardware, live) and 10 `magic_mouse_middle` (default off: clicks stay as in M6), protocol v8. The enable is sent 200 ms after the descriptor when either setting is non-zero; a touch-scroll never wakes the host (only button presses do, §5.6).
- **Acceptance:** vertical and horizontal scrolling with the Magic Mouse feels natural in a browser and a terminal on Linux (human); pointer, clicks, wakeup and stuck-button behaviour unchanged; no dropped reports.

### M10: Security hardening (P1)
SECURITY.md was written after M9; docs/investigations/security-audit.md checks the firmware against it. M10 fixes the P1 gaps (an attacker in radio range or on the host could type on the host or read keystrokes) plus two small P2 items. Decisions of 2026-11-05 are marked (decided).
- **Pairing only in a window, only for its target (G1, G2).** Classic: `ENABLE_EXPLICIT_IO_CAPABILITIES_REPLY`; an IO capability request (and a PIN request) is answered only if the pairing window is open for that address, else refused, so a device spoofing a bonded address can't re-pair. Bondable only during a window. LE: SM pairing declined unless the window is open for that address; a reconnect must re-encrypt with the stored key. The policy is a pure function in core/pairing with host tests.
- **No keystrokes in logs (G3).** Input reports are logged only in builds with `BRIDGE_DEBUG_LOG_REPORTS` (Debug default); CI checks Release has neither it nor INJECT. Passkeys are no longer logged, only the PAIRING_PASSKEY event carries them (G15).
- **16-byte encryption keys (G4)** on Classic and LE.
- **Presence confirmation (G5, decided).** PAIR, FORGET and REBOOT_BOOTSEL need a short BOOTSEL press (released before 5 s) within 10 s. The bridge sends a PRESENCE_REQUIRED event at once and the response when the press comes (or `denied` after 10 s); bridgectl and the web page tell the user to press the button. Button pairing (holding BOOTSEL) is already physical. Read-only commands and ordinary settings need nothing.
- **picotool reset interface off in Release (G6, decided)**; Debug keeps it. A Release bridge is updated with `bridgectl bootsel` (presence-confirmed) or by holding BOOTSEL while plugging in.
- **Legacy PIN (G7, decided).** Refused unless PAIR asks for it ("allow legacy pairing" in the CLI and page, with a warning); then a random 6-digit PIN from the hardware TRNG is shown, never `0000`.
- **Device names sanitised (G13)**: control characters stripped when stored (core/, tested), so logs and terminals can't be driven by a name.
- Protocol v9 for PRESENCE_REQUIRED, the PAIR legacy flag and the new status.
- **Acceptance:** all four test devices pair (passkey where they can) and reconnect as before; pairing a bonded address outside a window is refused (host tests; on hardware only if a spoofing device is available, docs/investigations/security-audit.md); PAIR, FORGET and BOOTSEL wait for the button and are refused without it; a Release build logs no report contents and has no reset interface.

### M11: Security hardening (P2)
- Record per bond what the pairing achieved (Secure Connections, MITM, key size, method, time) and show weak pairings in the CLI and page (G9); disconnect an SC bond that reconnects without SC (G10, BLUFFS/BIAS).
- Disconnect a Classic HID link whose encryption is switched off after it opened, and forward no reports from it meanwhile (G22).
- Per-address backoff after failed authentication (G12); per-device report rate limit (G14).
- BTstack and cyw43 versions in GET_INFO (G17); factory reset behind presence (G18); passive scanning outside pairing (G20); CI check that unused BTstack parts aren't linked (G21).
- Also (from the M10 session, not security): show a Magic Mouse's multitouch state in `bridgectl devices` and the page (once it failed to scroll after a bridge restart, unlogged; docs/hw-tests/M10.md).
- **Acceptance:** CI green, including the check for unused Bluetooth profiles; `bridgectl devices` and the page show each bond's pairing method, Secure Connections, key size and a weak label, and a Magic Mouse's multitouch state; `info` shows the stack versions; factory reset waits for the button and leaves no bonds and default settings; the four test devices still pair and reconnect, and repeated refused pairings from the laptop are backed off (human, docs/hw-tests/M11.md). Rate limiting, encryption-off and SC downgrade handling are tested in core/ only: no device on hand can trigger them.
- Deferred options (decided 2026-11-05): strict security mode (G11), post-pairing quarantine with a confirmation code (G16), bond encryption at rest (SECURITY.md §12 Tier 1: accepted, not now); requesting MITM protection (G8, decided 2026-11-06: deferred, and questionable, since no device on hand can use it).

## 10. Embedded coding rules

Size and structure:
- One responsibility per file; aim for files under ~300 lines and functions under ~40 lines. Split before exceeding.
- core/ never includes SDK, BTstack or TinyUSB headers.
- Adapters (bt/, usb/) contain translation only; any `if` about policy belongs in core/.

Memory and timing:
- No `malloc`/`free` after init. All pools are static and sized from config constants.
- Never block or `sleep_ms` in the main loop or any callback. Use timers and state machines.
- Callbacks do the minimum: update core state or record an event, then return.
- Keep descriptors and lookup tables `const` so they live in flash.

Safety and robustness:
- Treat every byte from the radio and from the host as untrusted. Bounds-check every length before reading; fuzz every parser.
- Use fixed-width integer types; no implicit narrowing (enforced by `-Wconversion`).
- Enable the watchdog; report the reset reason in `GET_STATUS`.
- Flash writes (bonds, settings) are rare and batched; they stall execution, so never write per keypress.
- Errors are returned, logged and counted. Never drop data silently: every drop increments a counter visible in `GET_STATUS`.

Observability:
- Logging with levels; verbose levels compiled out of Release builds. No logging inside the per-report hot path above debug level.
- Every state machine exposes its current state through `GET_STATUS` or `DEVICE_STATE` events.

Process:
- Write host tests for core/ before or with the code.
- Change `protocol/PROTOCOL.md` and the test vectors in the same commit as any protocol change; bump the protocol version.
- Changes to USB descriptors update the expected `hid-decode` output in the same commit.
- Small commits, each building and passing tests.

Licensing:
- BTstack use on Raspberry Pi Pico W/2 W is covered by Raspberry Pi's BTstack licence; keep the BTstack licence notices.
- QMK is GPL. Use it as a design reference only; do not copy code.

## 11. References

| Reference | Use |
| --- | --- |
| BTstack `example/hid_host_demo.c` | Classic HID host starting point |
| BTstack HIDS client examples (`hog_host_demo.c`) | BLE HID host starting point |
| pico-examples BTstack poll-mode examples | Poll-mode integration pattern |
| TinyUSB `examples/device/hid_composite` | Composite HID device starting point |
| jamescarruthers/bt2usb | Classic keyboards with passkey pairing, 3 devices, WebHID + CLI config (Rust, Pico W) |
| timothyb89/bt2usb | Hi-res scroll, Magic Trackpad emulation |
| shahabmokhtari/bluetooth-to-usb-keyboard | Offline pairing UI, BLE bond management |
| Bluepad32 | Multi-device dual-mode host on Pico W/2 W |
| jfedor2/hid-remapper | Multi-device merging, web config |
| kungaa/PC-wake-dongle | USB wake from Bluetooth on Pico 2 W; S5 wake and power notes |
| QMK + VIA | Boot/NKRO routing, shared endpoint with report IDs, raw HID config, remote wakeup (reference only, GPL) |
| USB HID 1.11 spec, HID Usage Tables | Descriptor and report formats, boot protocol, ErrorRollOver |

## 12. Linux debugging toolkit

| Tool | Shows |
| --- | --- |
| `lsusb -t`, `sudo lsusb -v -d VID:PID` | Interfaces, subclass/protocol, endpoints, Remote Wakeup bit |
| `hid-decode` (`pip install hid-tools`) on `/sys/class/hidraw/hidrawN/device/report_descriptor` | Decoded report descriptors |
| `sudo hid-recorder /dev/hidrawN` | Live report bytes |
| `sudo evtest` | Key events the kernel produced |
| `modprobe usbmon` + Wireshark | `SET_PROTOCOL`, `SET_REPORT`, wakeup traffic |
| Keychron K10 Pro (3434:02a0) | Known-good comparison with the same three-interface layout |
