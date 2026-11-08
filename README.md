# bt-hid-bridge

Raspberry Pi Pico 2 W firmware that holds Bluetooth keyboard/mouse links and
presents a wired USB HID keyboard and mouse to the host. See [SPEC.md](SPEC.md).

Status: **M3** (Bluetooth Classic keyboards: scan, pair with passkey/PIN,
bonds and settings in flash, reconnect, LED push; on top of M2's pipeline).

## Layout

| Path | Contents |
| --- | --- |
| `firmware/` | Firmware (CMake, pico-sdk). `src/core/` is portable and host-tested |
| `tests/` | Host unit tests for `core/` (Unity, CTest, ASan + UBSan) and the `hid-decode` descriptor check |
| `fuzz/` | libFuzzer harnesses for everything parsed from USB (later: Bluetooth) |
| `protocol/` | Config protocol spec and test vectors shared by C and Python |
| `tools/bridgectl/` | Python CLI for the config interface |
| `scripts/ci.sh` | Local CI: every check in SPEC §8.1 |
| `external/` | Submodules: `pico-sdk` (pinned to 2.2.0), `unity` (v2.6.1) |
| `tools/udev/` | udev rules for non-root picotool / bridgectl access |
| `docs/hw-tests/` | Manual hardware test checklists, one per milestone |
| `rig/`, `tools/latency/` | Latency test rig firmware and the `latency` measurement tool ([LATENCY.md](LATENCY.md)) |
| `docs/latency/` | Latency results (raw data, one folder per session) |

## Setup (Fedora)

```bash
sudo dnf install -y arm-none-eabi-gcc-cs arm-none-eabi-gcc-cs-c++ arm-none-eabi-newlib \
    cmake ninja-build gcc gcc-c++ clang compiler-rt libasan libubsan cppcheck \
    libusb1-devel pkgconf-pkg-config
git submodule update --init external/pico-sdk external/unity
git -C external/pico-sdk submodule update --init lib/btstack lib/cyw43-driver lib/tinyusb lib/lwip
```

### picotool (with USB support)

The SDK build downloads its own picotool, but without USB support, so it can
only make UF2 files. Build a USB-capable one once:

```bash
git clone -b 2.2.0 https://github.com/raspberrypi/picotool.git ~/src/picotool
cmake -S ~/src/picotool -B ~/src/picotool/build -G Ninja \
    -DPICO_SDK_PATH=$PWD/external/pico-sdk -DCMAKE_INSTALL_PREFIX=$HOME/.local
ninja -C ~/src/picotool/build install
```

### USB permissions

**Linux:** install the udev rule (covers BOOTSEL, the reset interface and, from
M1, the config hidraw node):

```bash
sudo cp tools/udev/60-bt-hid-bridge.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger
```

**Windows:** picotool needs the WinUSB driver bound to the bridge's *Reset*
interface. Use [Zadig](https://zadig.akeo.ie/): Options → List All Devices,
pick "BT HID Bridge (Interface N)" whose name is *Reset*, select WinUSB,
Install Driver. Never replace the driver on the HID interfaces.

## Build

```bash
cmake -S firmware -B firmware/build -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C firmware/build            # -> firmware/build/bridge.uf2, prints size
```

Options: `-DBRIDGE_ENABLE_RESET_IFACE=OFF`, `-DBRIDGE_USB_PID=0x....`.

## Checks

```bash
scripts/ci.sh                  # everything: firmware, host tests, descriptors, fuzz, CLI, cppcheck
FUZZ_SECONDS=600 scripts/ci.sh # longer fuzzing
```

Individually:

```bash
CC=clang cmake -S tests -B tests/build -G Ninja    # ASan + UBSan on by default
ninja -C tests/build && ctest --test-dir tests/build --output-on-failure
```

After an intended report-descriptor change, review and refresh the expected
`hid-decode` output in the same commit:

```bash
tests/desc/check_descriptors.sh tests/build/dump_report_desc .venv/bin/hid-decode \
    tests/desc/expected --update
```

## bridgectl

`scripts/ci.sh` installs it into `.venv`. Then:

```bash
.venv/bin/bridgectl info            # firmware version, git hash, board
.venv/bin/bridgectl status          # USB state, host LEDs, counters, reset reason
.venv/bin/bridgectl logs            # stream log lines (Ctrl-C to stop)
.venv/bin/bridgectl settings        # list; change with: bridgectl set NAME VALUE
.venv/bin/bridgectl scan            # keyboards/mice in pairing mode
.venv/bin/bridgectl pair AA:BB:CC:DD:EE:FF   # shows a passkey to type if needed
.venv/bin/bridgectl devices         # paired devices, protocol and what they provide; `forget ADDR` / `forget --all`
.venv/bin/bridgectl stats           # main-loop timing, reports per device (`--reset`)
.venv/bin/bridgectl bench           # 30 s measurement while you type on every device
.venv/bin/bridgectl reboot          # or: bridgectl bootsel
```

Debug builds add `INJECT` (virtual devices) for testing without Bluetooth:

```bash
picotool load -u -v -x -f --vid 0 firmware/build-debug/bridge.uf2
.venv/bin/bridgectl selftest              # end-to-end pipeline check (input grabbed from the desktop)
.venv/bin/bridgectl inject connect        # -> slot number
.venv/bin/bridgectl inject key 0 a --mods lshift   # hold Shift+A; `inject key 0` releases
.venv/bin/bridgectl inject schedule 0 30 f13       # press later (wakeup / BIOS tests)
```

Devices are read with their own report descriptor (keyboards, media keys,
mice). Apple keyboards' F-row gives media keys, Fn+F-key the F-key, as on a
Mac: `bridgectl set apple_fn_mode 2` swaps that (F-keys first, e.g. for BIOS
setup keys), `0` turns the translation off. `bridgectl set report_protocol 0`
falls back to boot protocol for every device (diagnostics).

Add `--json` for machine-readable output, `--serial` to pick one of several
bridges. Settings and bonds are kept in flash. On Linux bridgectl uses hidapi's
`hidraw` backend, so several instances (e.g. `logs` plus commands) can run at once.

## Flashing

First time only: hold BOOTSEL while plugging in, then copy
`firmware/build/bridge.uf2` to the `RP2350` drive (or `picotool load -v -x`).

After that, never unplug: picotool uses the firmware's reset interface.

```bash
picotool load -u -v -x -f --vid 0 firmware/build/bridge.uf2   # update running firmware
picotool reboot -u -f --vid 0                                  # reboot into BOOTSEL
picotool info -f --vid 0                                       # show what's running
```

`--vid 0` is required: picotool only auto-detects Raspberry Pi's own PIDs, and
`--vid 0` (with no `--pid`) makes it accept any device exposing the reset
interface, then follow it into BOOTSEL by serial number. Don't pass
`--vid 0x2e8a --pid 0xff01`: picotool applies that filter to the BOOTSEL device
too and loses it after the reboot. With several Picos attached, add
`--ser <serial>`. In `picotool reboot`, device-selection options (`-f`,
`--vid`) must come after `-u`.

Bonds and settings live in a reserved flash region at the end of flash that
loads do not touch. Never run `picotool erase` in the normal workflow.

## Web page

`web/` is a static page that does what bridgectl does from Chrome, Edge or
another Chromium browser (WebHID): status, scan and pair (with the passkey
shown large), paired devices and forgetting them, settings, logs, restart.
WebHID needs a secure origin, so serve it rather than opening the file:

```bash
python3 -m http.server --directory web 8000   # then open http://localhost:8000
```

Press **Connect** and pick *Bluetooth Bridge*; the browser remembers the
permission and reconnects by itself after the bridge restarts. On Linux the
udev rule above gives the browser access (a Flatpak browser also needs device
access). Firefox and Safari have no WebHID.

For layout work without a bridge, `web/tests/preview.html` shows the real
page against a fake bridge with sample devices and settings. Open it from
the same server, or screenshot it headless:

```bash
chromium --headless=new --allow-file-access-from-files --virtual-time-budget=5000 \
  --window-size=1280,2300 --screenshot=page.png "file://$PWD/web/tests/preview.html"
```

Headless Chromium is never narrower than 500 px; for a phone width, put the
preview in a 390 px wide `<iframe>`.

## BOOTSEL button

With no computer at hand, hold the bridge's BOOTSEL button and watch the LED;
the action happens when you let go:

| Held | LED | Let go to |
| --- | --- | --- |
| under 5 s | on | do nothing |
| 5 to 25 s | slow blink | pair the first keyboard or mouse found in pairing mode within 30 s (Just Works: no passkey; a legacy-PIN keyboard needs `0000` + Enter typed) |
| 25 to 40 s | fast blink | forget every paired device (LED on for 2 s when done) |
| over 40 s | off | cancel |

While pairing the LED blinks once a second; otherwise it flashes briefly once a
second.

## Logs

UART0 on GP0 (TX) / GP1 (RX), 115200 8N1. With the Raspberry Pi Debug Probe:

```bash
picocom -b 115200 /dev/ttyACM0
```

## Latency

Measured on 2026-11-09 with the relay rig described in
[LATENCY.md](LATENCY.md): a Pico closes a solid-state relay across a key
switch of a Keychron K10 Pro, and the PC timestamps the key event in the
kernel. 1000 presses per path, each accurate to about ±0.2 ms. Raw data and
setup: [docs/latency/2026-11-09/](docs/latency/2026-11-09/).

| Path | Press median | p95 | p99 | Release median | p95 | p99 |
| --- | --- | --- | --- | --- | --- | --- |
| Wired USB-C | 15.2 ms | 22.9 | 23.6 | 13.6 ms | 22.3 | 23.3 |
| PC's own Bluetooth | 25.9 ms | 35.2 | 38.0 | 25.4 ms | 35.7 | 37.9 |
| Through the bridge | 26.4 ms | 34.7 | 37.7 | 25.9 ms | 35.9 | 38.5 |
| Bridge, with a BLE mouse also active | 26.8 ms | 35.9 | 39.8 | 26.3 ms | 36.1 | 40.4 |

- **The bridge performs like a direct Bluetooth connection.** Bridge minus
  PC Bluetooth, median: press +0.45 ms (95% CI −0.61 to +1.74), release
  +0.50 ms (−1.09 to +1.55). Neither is distinguishable from zero, and the
  tails match. We consider this acceptable for a Bluetooth bridge.
- **The ~11 ms over wired is the Bluetooth link itself**, and the PC's own
  Bluetooth pays it too.
- **A second, busy device costs little.** With the Dell Mouse moving
  throughout, the K10's median rose by +0.35 ms (CI −0.87 to +1.48) on press
  and +0.20 ms on release; p99 rose by about 2 ms (a handful of samples, so
  not established). Nothing was dropped; the bridge's main loop went from 5%
  to 22% busy, and its longest pass from 2.4 to 5.6 ms.
- **The K10 itself is the slowest part, even wired.** Wired latency spans
  about 5 to 24 ms in two clusters, on every path. The USB link polls at
  1 ms, so this is inside the keyboard: probably a ~5 ms debounce plus its
  main loop being busy (likely the RGB backlight updates). Not tested yet:
  a wired run with the backlight off.

## USB IDs

VID `0x2E8A` with placeholder PID `0xFF01` during development. Request a real
PID through Raspberry Pi's USB PID programme (raspberrypi/usb-pid) before any
public release.

## Licensing

BTstack use on Raspberry Pi Pico W / Pico 2 W is covered by Raspberry Pi's
BTstack licence; keep the BTstack licence notices.
