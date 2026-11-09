# Development notes

Everything needed to build, test and change bt-hid-bridge. The user-facing
overview is the [README](README.md).

## How this project is built

The code, tests and documents were written by an AI coding agent (Claude,
in Claude Code); a human set the goals, made the decisions, built the
hardware and ran every hardware test. The working method:

- [SPEC.md](SPEC.md) is the implementation spec the agent works from,
  milestone by milestone (M0–M11, §9). Each milestone ends with CI green, a
  hardware checklist in `docs/hw-tests/Mx.md` and the human's sign-off.
- **Device-only behaviour is never claimed without a human confirming it**
  (SPEC §8.4). Results are recorded in the milestone's `docs/hw-tests/` file
  with date, firmware hash, machine and devices.
- Flash rarely (SPEC §8.3): fix and test on the workstation first, batch
  changes, and say in advance what a flash will verify. The agent asks before
  every hardware session.
- `protocol/PROTOCOL.md` and `protocol/test_vectors.json` change together,
  with a protocol version bump. Files stay under ~300 lines.

## Documents

| Document | Contents |
| --- | --- |
| [SPEC.md](SPEC.md) | The implementation spec: architecture, USB and Bluetooth design, testing policy, milestones with what was built |
| [SECURITY.md](SECURITY.md) | Threat model and security requirements (SEC-n), what the pairing labels mean |
| [protocol/PROTOCOL.md](protocol/PROTOCOL.md) | The config protocol over the vendor HID interface (used by bridgectl and the web page) |
| [LATENCY.md](LATENCY.md) | The relay latency rig: hardware, wiring, method; results in [docs/latency/](docs/latency/) |
| [docs/hw-tests/](docs/hw-tests/) | Hardware test checklists and results, one per milestone |
| [docs/investigations/](docs/investigations/) | Apple device findings (renaming, Magic Mouse); the security audit against SECURITY.md (gaps G1–G22) |

## Layout

| Path | Contents |
| --- | --- |
| `firmware/` | Firmware (CMake, pico-sdk). `src/core/` is portable and host-tested; `bt/` and `usb/` are thin adapters |
| `tests/` | Host unit tests for `core/` (Unity, CTest, ASan + UBSan) and the `hid-decode` descriptor check |
| `fuzz/` | libFuzzer harnesses for every parser of radio or host data |
| `protocol/` | Config protocol spec and test vectors shared by C, Python and JavaScript |
| `tools/bridgectl/` | Python CLI for the config interface |
| `web/` | The WebHID page (static, no dependencies); `web/tests/` has its codec tests and a preview against a fake bridge |
| `rig/`, `tools/latency/` | Latency rig firmware and the `latency` measurement tool |
| `tools/udev/` | udev rules for non-root access |
| `scripts/ci.sh` | Local CI: every check in SPEC §8.1 |
| `external/` | Submodules: `pico-sdk` (pinned to 2.2.0), `unity` (v2.6.1) |
| `docs/` | Hardware test records, investigations, latency data, images |

## Setup (Fedora)

```bash
sudo dnf install -y arm-none-eabi-gcc-cs arm-none-eabi-gcc-cs-c++ arm-none-eabi-newlib \
    cmake ninja-build gcc gcc-c++ clang compiler-rt libasan libubsan cppcheck \
    libusb1-devel pkgconf-pkg-config chromium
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

**Linux:** `tools/udev/60-bt-hid-bridge.rules` covers BOOTSEL, the reset
interface, the config hidraw node (bridgectl, the web page) and the evdev
nodes `bridgectl selftest` grabs:

```bash
sudo cp tools/udev/60-bt-hid-bridge.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger
```

**Windows:** picotool needs the WinUSB driver bound to a Debug bridge's
*Reset* interface. Use [Zadig](https://zadig.akeo.ie/): Options → List All
Devices, pick "BT HID Bridge (Interface N)" whose name is *Reset*, select
WinUSB, Install Driver. Never replace the driver on the HID interfaces.

## Build

```bash
cmake -S firmware -B firmware/build -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C firmware/build                 # -> firmware/build/bridge.uf2, prints size
cmake -S firmware -B firmware/build-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
ninja -C firmware/build-debug
```

Debug builds add the picotool reset interface, `INJECT` (virtual devices)
and logging of input report contents; Release has none of them (SECURITY.md
SEC-33, SEC-37, SEC-38). The defaults follow the build type only when a
build directory is first configured: CMake keeps cached options, so a
directory configured before M10 (or switched between types) can keep a
Debug option. Reset them with
`cmake -S firmware -B firmware/build -UBRIDGE_ENABLE_RESET_IFACE -UBRIDGE_ENABLE_INJECT -UBRIDGE_DEBUG_LOG_REPORTS`,
and check with `bridgectl info` (`build` should show no flags on Release).

Options: `-DBRIDGE_MAX_DEVICES=1..8` (default 4), `-DBRIDGE_USB_PID=0x....`,
and the three above.

## Checks

```bash
scripts/ci.sh                  # everything: firmware, host tests, descriptors, fuzz, CLI, web, rig, cppcheck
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

CI also checks that a Release build has no Debug features and doesn't link
unused BTstack profiles (RFCOMM, audio and so on).

## Flashing during development

A Debug bridge has the picotool reset interface, so it never needs
unplugging:

```bash
picotool load -u -v -x -f --vid 0 firmware/build-debug/bridge.uf2   # update running firmware
picotool reboot -u -f --vid 0                                        # reboot into BOOTSEL
picotool info -f --vid 0                                             # show what's running
```

`--vid 0` is required: picotool only auto-detects Raspberry Pi's own PIDs, and
`--vid 0` (with no `--pid`) makes it accept any device exposing the reset
interface, then follow it into BOOTSEL by serial number. Don't pass
`--vid 0x2e8a --pid 0xff01`: picotool applies that filter to the BOOTSEL
device too and loses it after the reboot. With several Picos attached, add
`--ser <serial>`. In `picotool reboot`, device-selection options (`-f`,
`--vid`) must come after `-u`.

A Release bridge has no reset interface: `bridgectl bootsel` (confirmed with
a press of the button) or holding BOOTSEL while plugging in, then
`picotool load -v -x firmware/build/bridge.uf2` (no `-f`).

Bonds and settings live in a reserved region at the end of flash that loads
don't touch. Never run `picotool erase` in the normal workflow.

## bridgectl

`scripts/ci.sh` installs it into `.venv` (or `pip install -e tools/bridgectl`).
User commands are in the README; for development:

```bash
.venv/bin/bridgectl logs            # stream log lines (Ctrl-C to stop)
.venv/bin/bridgectl stats           # main-loop timing, reports per device (`--reset`)
.venv/bin/bridgectl bench           # 30 s measurement while you type on every device
```

Debug builds add `INJECT` (virtual devices) for testing without Bluetooth:

```bash
.venv/bin/bridgectl selftest              # end-to-end pipeline check (input grabbed from the desktop)
.venv/bin/bridgectl inject connect        # -> slot number
.venv/bin/bridgectl inject key 0 a --mods lshift   # hold Shift+A; `inject key 0` releases
.venv/bin/bridgectl inject schedule 0 30 f13       # press later (wakeup / BIOS tests)
```

Add `--json` for machine-readable output, `--serial` to pick one of several
bridges. On Linux bridgectl uses hidapi's `hidraw` backend, so several
instances (e.g. `logs` plus commands) can run at once.

## Web page

`web/` is plain HTML/CSS/JS with no build step. Serve it locally (WebHID needs
a secure origin, which includes `http://localhost`):

```bash
python3 -m http.server --directory web 8000   # then open http://localhost:8000
```

Its protocol codec is tested in headless Chromium against
`protocol/test_vectors.json` (`web/tests/test.html`, run by CI).

For layout work without a bridge, `web/tests/preview.html` shows the real page
against a fake bridge (`web/tests/fake_bridge.js`, sample devices with made-up
addresses). Open it from the same server, or screenshot it headless (this
made `docs/images/webui.png`):

```bash
chromium --headless=new --allow-file-access-from-files --virtual-time-budget=5000 \
  --hide-scrollbars --window-size=1280,2400 --screenshot=page.png "file://$PWD/web/tests/preview.html"
```

Headless Chromium is never narrower than 500 px; for a phone width, put the
preview in a 390 px wide `<iframe>`. Pages under `--virtual-time-budget`
can't use dynamic `import()` (it never completes): use static imports.

### Publishing the page (gh-pages)

The `gh-pages` branch holds the page (`index.html`, `style.css`, `js/`), the
README and `docs/images/` (shown on the page while no bridge is connected),
`LICENSE` and an empty `.nojekyll`. GitHub Pages serves it at
<https://trnubo.github.io/bt-hid-bridge/> once Pages is enabled for that
branch (Settings → Pages → Deploy from a branch → `gh-pages`, `/`). To
update it after changing `web/` or the README, commit them, then:

```bash
scripts/publish-pages.sh && git push origin gh-pages
```

To see the README on the page locally, serve the repository root rather than
`web/` (`python3 -m http.server 8000`, then open
<http://localhost:8000/web/>): the page looks for `README.md` beside itself,
then one level up. Relative links in the README point at the repository on
GitHub, since only the README and its images are published with the page.

The page talks to the bridge only through the browser's WebHID; it has no
server side and sends nothing anywhere.

## Logs

`bridgectl logs` (or the web page's log panel) streams the log over USB. The
UART is also available: UART0 on GP0 (TX) / GP1 (RX), 115200 8N1, e.g. with
the Raspberry Pi Debug Probe:

```bash
picocom -b 115200 /dev/ttyACM0
```

## Latency rig

See [LATENCY.md](LATENCY.md). The rig is a second Pico 2 W running `rig/`
(build: `cmake -S rig -B rig/build -G Ninja && ninja -C rig/build`); the
host tool is `tools/latency` (`pip install -e 'tools/latency[plots]'`).
`tools/udev/61-latency-test-keyboard.rules` lets the tool read the test
keyboard; remove it when testing is done.

## USB IDs

VID `0x2E8A` with placeholder PID `0xFF01` during development. Request a real
PID through Raspberry Pi's USB PID programme
([raspberrypi/usb-pid](https://github.com/raspberrypi/usb-pid)) before any
public release, and update `tools/udev/60-bt-hid-bridge.rules` with it.

## Open items

- **Magic Mouse multitouch re-send:** about one start in four the mouse
  accepts the multitouch enable but stays in plain mode; the firmware now
  re-sends it, but that hasn't been seen working on hardware yet
  (docs/hw-tests/M11.md).
- **Classic page-scan stall:** once, after a restart, the bridge stopped
  accepting Classic connections while BLE kept working; a restart cleared it.
  Link close reasons are now logged for the next occurrence (M11.md).
- **Longest main-loop pass** grows to about 5.6 ms with a busy BLE mouse
  (docs/latency/2026-11-09). Not a problem for typical latency; worth a look
  with a Debug build.
- **Latency:** the bridge has no internal latency histogram (LATENCY.md §6),
  and a wired K10 run with its backlight off would show whether its RGB
  updates cause its slow cluster.
- **Deferred by decision:** high-resolution scroll (SPEC §2), strict security
  mode, post-pairing quarantine, bond encryption at rest, MITM-protected
  pairing requests (SPEC M11).
- **Before a public release:** a real USB PID. A UF2 handed out (e.g. on a
  GitHub release) must come with the BTstack, cyw43-driver, pico-sdk and
  TinyUSB copyright notices (README, Licensing).
