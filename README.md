<p align="center"><img src="docs/images/banner.svg" alt="bt-hid-bridge: Bluetooth keyboards and mice in, a wired USB keyboard and mouse out" width="100%"></p>

# bt-hid-bridge

Firmware for a Raspberry Pi Pico 2 W that holds your Bluetooth keyboards and
mice and presents them to the computer as one ordinary **wired USB keyboard
and mouse**. The computer needs no Bluetooth, no drivers and no pairing: it
just sees USB.

> **Built by AI, driven by a human.** Every line of code, test and
> documentation in this repository was written by an AI coding agent
> (Claude, in Claude Code). A human set the goals, made the design and
> security decisions, built the hardware and ran every hardware test; nothing
> device-specific was called working until they confirmed it. How that
> worked is in [DEVELOPMENT.md](DEVELOPMENT.md).

**Web page:** <https://trnubo.github.io/bt-hid-bridge/> (Chrome, Edge or
another Chromium browser).

## Why

A Bluetooth keyboard on a Mac is always there: it types at the boot chime,
unlocks the disk and wakes the machine. On a PC it usually isn't. The
operating system's Bluetooth stack only starts once the OS has loaded, so
the keyboard is useless in the BIOS, the boot menu and the disk-encryption
prompt, often can't wake the machine, and has to be paired again for every
operating system and every computer.

The bridge moves Bluetooth out of the computer. It keeps the links and the
pairing keys itself and speaks plain USB HID, which every BIOS and OS
understands from power-on. The same bridge also lets one Bluetooth keyboard
work on many machines (a homelab, a server room, a repair bench) by moving a
small USB stick instead of re-pairing.

## Features

- **Looks like a wired keyboard and mouse** to any computer: a boot-protocol
  keyboard on the first interface for BIOS/UEFI setup, N-key rollover
  otherwise, media keys and a mouse with wheel and horizontal scroll.
- **Usable before the OS loads** and **wakes the computer** from sleep with
  any keypress or mouse click (the waking key isn't typed).
- **Several devices at once** (up to 4 by default), Bluetooth Classic and BLE
  mixed, merged into one keyboard and one mouse.
- **Reconnects by itself:** devices reconnect when they wake, and the bridge
  calls back keyboards that don't; lock-key LEDs (Caps Lock and so on) are
  sent to every keyboard.
- **No stuck keys:** a key held when a device drops out is released at once.
- **Apple devices:** the Magic Keyboard's F-row gives media keys as on a Mac
  (or F-keys first), Fn+arrows give Home/End/Page Up/Page Down; the Magic
  Mouse 2 scrolls with its touch surface, with an optional middle click.
- **Battery levels** of devices that report them.
- **Security-focused:** pairing only in a window you open, for the device you
  picked; pairing, forgetting and firmware updates need a press of the
  bridge's button, so software on the computer can't take it over; full
  128-bit keys only; each pairing shown with its real strength; repeated
  failed attempts are backed off; no keystrokes in logs. The focus is
  attacks over the air and from software on the computer, **not physical
  access**: pairing keys are stored unencrypted in the Pico's flash and the
  firmware isn't signed (no secure boot), so anyone holding the bridge can
  read its keys or load other firmware. See [SECURITY.md](SECURITY.md).
- **Three ways to manage it:** a [web page](https://trnubo.github.io/bt-hid-bridge/)
  (WebHID, nothing to install), the `bridgectl` command-line tool, or the
  bridge's own button when no computer is to hand.
- **Fast:** in our tests it adds no measurable latency over the computer's
  own Bluetooth ([Latency](#latency)).

## How it works

The Pico 2 W's CYW43439 radio runs Bluetooth Classic and BLE at the same time
(Wi-Fi is never started). [BTstack](https://github.com/bluekitchen/btstack)
connects to each keyboard and mouse as a HID host, the bridge reads each
device's own report descriptor, and every report is translated into the
bridge's fixed USB descriptor by [TinyUSB](https://github.com/hathach/tinyusb):

| USB interface | Used for |
| --- | --- |
| 0: boot keyboard | Keys, when the computer asks for boot protocol (BIOS/UEFI) |
| 1: extended | N-key rollover keyboard, media keys, mouse |
| 2: config | The bridge's own protocol, for the web page and `bridgectl` |

Keys from every device are merged (Shift on one keyboard and A on another
types a capital A). Bonds and settings are kept in the Pico's flash and
survive power cycles and firmware updates. Everything runs in one
cooperative loop on one core; the logic that decides things (merging,
routing, pairing policy, report parsing) is portable C with host unit tests
and fuzzing. The design is in [SPEC.md](SPEC.md).

Tested with an Apple Magic Keyboard, Apple Magic Mouse 2, Keychron K10 Pro
(all Bluetooth Classic) and a Dell BLE mouse, on Fedora Linux with a Dell
XPS 13: typing in its UEFI setup and waking it from suspend were both
confirmed. Other machines and operating systems haven't been tested yet.

## Getting started

### You need

- A Raspberry Pi Pico 2 W and a USB cable that carries data.
- A Bluetooth keyboard or mouse (or several).
- For setup: a Chromium-based browser (Chrome, Edge, Brave…) on Linux,
  Windows, macOS or ChromeOS, or Python 3 for `bridgectl`.

### 1. Build the firmware

There's no prebuilt download yet. Building needs the Arm GCC toolchain, CMake
and Ninja (Fedora packages and details: [DEVELOPMENT.md](DEVELOPMENT.md#setup-fedora)):

```bash
git clone --recursive https://github.com/trnubo/bt-hid-bridge.git && cd bt-hid-bridge
cmake -S firmware -B firmware/build -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C firmware/build        # -> firmware/build/bridge.uf2
```

### 2. Flash it

Hold the Pico's **BOOTSEL** button while plugging it in. It appears as a USB
drive called `RP2350`; copy `firmware/build/bridge.uf2` onto it. The Pico
restarts as a "BT HID Bridge" keyboard and mouse.

To update later: run `bridgectl bootsel` (or use the web page's bootloader
button, *Restart into bootloader…*) and press the bridge's button to confirm, or hold BOOTSEL while
plugging in again, then copy the new file. Paired devices and settings are
kept.

### 3. Linux only: allow access

Browsers and `bridgectl` need permission to talk to the bridge's config
interface. Install the udev rule once:

```bash
sudo cp tools/udev/60-bt-hid-bridge.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger
```

Other systems shouldn't need this step (only Linux has been tested).

### 4. Pair a device

1. Open <https://trnubo.github.io/bt-hid-bridge/>, press **Connect** and pick
   *Bluetooth Bridge*. The browser remembers it.
2. Put the keyboard or mouse in pairing mode, press **Scan** and pick it from
   the list.
3. Press the bridge's **BOOTSEL** button briefly when the page asks: this
   proves you're at the bridge.
4. If the page shows a passkey, type it on the keyboard and press Enter.

The device then works as part of the bridge's USB keyboard and mouse, and
reconnects by itself from now on. The same page shows paired devices with
their battery and pairing strength, forgets them, changes settings and shows
the log.

<p align="center"><img src="docs/images/webui.png" alt="The web page: pairing, and four paired devices with their input, pairing and encryption strength, battery and address" width="760"></p>

<sub>The page with sample data (from the built-in preview, made-up
addresses).</sub>

### Or from the command line

```bash
pip install ./tools/bridgectl
bridgectl scan                       # devices in pairing mode
bridgectl pair AA:BB:CC:DD:EE:FF     # then press the bridge's button
bridgectl devices                    # paired devices, battery, pairing strength
bridgectl settings                   # list; change with: bridgectl set NAME VALUE
bridgectl forget AA:BB:CC:DD:EE:FF   # or: forget --all
bridgectl info                       # firmware version
```

Useful settings: `apple_fn_mode` (Apple F-row: 1 media keys first, 2 F-keys
first, 0 off), `magic_mouse_scroll` (0 off, 1–63 speed),
`magic_mouse_middle` (middle click on the Magic Mouse), `force_6kro` (for a
BIOS that only reads the boot keyboard). `bridgectl factory-reset` forgets
everything and restores defaults (after a button press).

### Or with just the button

With no computer at hand, hold the bridge's BOOTSEL button and watch the LED;
the action happens when you let go:

| Held | LED | Let go to |
| --- | --- | --- |
| under 5 s | on | do nothing |
| 5 to 25 s | slow blink | pair the first keyboard or mouse found in pairing mode within 30 s (no passkey; pre-Bluetooth-2.1 keyboards that need a PIN must be paired from the page or CLI) |
| 25 to 40 s | fast blink | forget every paired device (LED on for 2 s when done) |
| over 40 s | off | cancel |

While pairing the LED blinks once a second; otherwise it flashes briefly once
a second.

## Latency

Measured on 2026-11-09 with a relay rig ([LATENCY.md](LATENCY.md)): a second
Pico closes a solid-state relay across a key switch of a Keychron K10 Pro,
and the PC timestamps the key event in the kernel. 1000 presses per path,
each accurate to about ±0.2 ms. Raw data:
[docs/latency/2026-11-09/](docs/latency/2026-11-09/).

| Path | Press median | p95 | p99 | Release median | p95 | p99 |
| --- | --- | --- | --- | --- | --- | --- |
| Wired USB-C | 15.2 ms | 22.9 | 23.6 | 13.6 ms | 22.3 | 23.3 |
| PC's own Bluetooth | 25.9 ms | 35.2 | 38.0 | 25.4 ms | 35.7 | 37.9 |
| Through the bridge | 26.4 ms | 34.7 | 37.7 | 25.9 ms | 35.9 | 38.5 |
| Bridge, with a BLE mouse also active | 26.8 ms | 35.9 | 39.8 | 26.3 ms | 36.1 | 40.4 |

- **The bridge performs like a direct Bluetooth connection.** Bridge minus
  PC Bluetooth, median: press +0.45 ms (95% CI −0.61 to +1.74), release
  +0.50 ms (−1.09 to +1.55). Neither is distinguishable from zero, and the
  tails match: acceptable for a Bluetooth bridge.
- **Going wireless costs about 11 ms, wherever the keyboard connects.** The
  wired median is 15 ms; both Bluetooth paths are about 26 ms. The extra
  time is spent getting the key press from the keyboard to the receiver over
  Bluetooth (the keyboard's Bluetooth handling and the radio's timing), so
  the PC's own Bluetooth pays it just as the bridge does.
- **A second, busy device costs little.** With a BLE mouse moving throughout,
  the keyboard's median rose by +0.35 ms (CI −0.87 to +1.48) on press and
  +0.20 ms on release; p99 rose by about 2 ms (a handful of samples, so not
  established). Nothing was dropped.
- **The keyboard itself is the slowest part, even wired.** Wired latency
  spans about 5 to 24 ms in two clusters, on every path. USB polls at 1 ms,
  so this is inside the keyboard: probably a ~5 ms debounce plus its main
  loop being busy (likely RGB backlight updates).

## References

Libraries and tools:

- [pico-sdk](https://github.com/raspberrypi/pico-sdk) 2.2.0,
  [BTstack](https://github.com/bluekitchen/btstack) 1.6.2 (HID host and HIDS
  client examples), [cyw43-driver](https://github.com/georgerobotics/cyw43-driver),
  [TinyUSB](https://github.com/hathach/tinyusb) (`hid_composite` example),
  [picotool](https://github.com/raspberrypi/picotool)
- [hid-tools](https://gitlab.freedesktop.org/libevdev/hid-tools) (`hid-decode`),
  [Unity](https://github.com/ThrowTheSwitch/Unity), libFuzzer,
  [hidapi](https://github.com/libusb/hidapi)
- [WebHID API](https://developer.mozilla.org/en-US/docs/Web/API/WebHID_API)

Similar projects we learned from:

- [jamescarruthers/bt2usb](https://github.com/jamescarruthers/bt2usb): Classic keyboards with passkey pairing, WebHID and CLI config (Rust, Pico W)
- [timothyb89/bt2usb](https://github.com/timothyb89/bt2usb): high-resolution scroll, Magic Trackpad emulation
- [shahabmokhtari/bluetooth-to-usb-keyboard](https://github.com/shahabmokhtari/bluetooth-to-usb-keyboard): offline pairing UI, BLE bond management
- [Bluepad32](https://github.com/ricardoquesada/bluepad32): multi-device dual-mode host on Pico W
- [jfedor2/hid-remapper](https://github.com/jfedor2/hid-remapper): multi-device merging, web config
- [kungaa/PC-wake-dongle](https://github.com/kungaa/PC-wake-dongle): USB wake from Bluetooth on a Pico 2 W
- [QMK](https://github.com/qmk/qmk_firmware) and VIA: boot/NKRO routing, raw HID config, remote wakeup (design reference only)
- Linux [hid-magicmouse](https://github.com/torvalds/linux/blob/master/drivers/hid/hid-magicmouse.c): Magic Mouse multitouch mode and scrolling

Specifications and security:

- [USB HID 1.11 and HID Usage Tables](https://www.usb.org/hid)
- Bluetooth Core Specification (Secure Simple Pairing, Secure Connections, LE Security Manager)
- Bluetooth HID attacks the design defends against:
  [CVE-2023-45866](https://nvd.nist.gov/vuln/detail/CVE-2023-45866) (unauthenticated HID injection),
  [BLUFFS, CVE-2023-24023](https://nvd.nist.gov/vuln/detail/CVE-2023-24023),
  [KNOB, CVE-2019-9506](https://nvd.nist.gov/vuln/detail/CVE-2019-9506),
  [BIAS, CVE-2020-10135](https://nvd.nist.gov/vuln/detail/CVE-2020-10135),
  [BLURtooth, CVE-2020-15802](https://nvd.nist.gov/vuln/detail/CVE-2020-15802)

## Development

Building, testing, flashing during development, the web page preview, the
latency rig and open items: **[DEVELOPMENT.md](DEVELOPMENT.md)**.

## Licensing

The code and documentation in this repository are licensed under the
[Apache License 2.0](LICENSE).

The firmware is built with libraries that keep their own licences (they are
git submodules, not copied into this repository):

| Library | Licence |
| --- | --- |
| [pico-sdk](https://github.com/raspberrypi/pico-sdk) | BSD 3-Clause |
| [TinyUSB](https://github.com/hathach/tinyusb) | MIT |
| [BTstack](https://github.com/bluekitchen/btstack) | BlueKitchen's non-commercial licence, plus Raspberry Pi's licence (`pico_btstack/LICENSE.RP` in the SDK) allowing any use on Raspberry Pi products such as the Pico 2 W |
| [cyw43-driver](https://github.com/georgerobotics/cyw43-driver) | Use only with Raspberry Pi microcontrollers (`LICENSE.RP`) |
| [Unity](https://github.com/ThrowTheSwitch/Unity) (tests only) | MIT |

So a built `bridge.uf2` may only be used on Raspberry Pi hardware, which is
the only place it runs anyway, and anyone redistributing it must include
those libraries' copyright notices. The tools use
[hidapi](https://github.com/libusb/hidapi) (BSD licence option) and,
optionally, matplotlib.

QMK (GPL) and Linux's hid-magicmouse (GPL) were used as design references
only: the behaviour was reimplemented, not copied. The USB PID `0xFF01` is a
development placeholder.
