# LATENCY: End-to-end latency test rig (Option 1)

Results: [docs/latency/](docs/latency/) (first session 2026-11-09, summarised in the README).

Test plan for measuring keypress-to-host latency of the same keyboard over three paths, so the bridge's added latency can be isolated:

| Path | Keyboard connection | Host sees |
| --- | --- | --- |
| **W** Wired | Keychron K10 Pro on its USB cable | K10 Pro USB HID |
| **D** Direct BT | K10 Pro Bluetooth, paired to the PC | BlueZ HID device |
| **B** Bridge | K10 Pro Bluetooth, paired to the bridge | Bridge USB HID |

The keyboard's matrix scan and debounce are identical on all three paths, so differences between paths come from the link. The primary result is **B − D** (bridge versus direct Bluetooth); **B − W** shows the total cost of going wireless through the bridge.

---

## 1. How it works

```
 host PC (Linux)                     test fixture (Pico)             K10 Pro
 ───────────────                     ───────────────────             ───────
 latency.py  ──USB CDC "P"──────▶   GPIO high ──▶ G3VM LED ──▶ G3VM output shorts the
   t_send                            ack "K"                       hot-swap socket of one key
   t_ack     ◀──────────────────
                                                                    │ scan, debounce,
   evdev event (kernel timestamp) ◀── path W / D / B ◀──────────────┘ report
   t_event
```

- The host script tells the fixture to press, recording `t_send` (just before the write) and `t_ack` (when the fixture's acknowledgement arrives).
- The fixture closes the relay the moment it receives the command, then acks.
- The host reads the resulting key event from evdev with a **kernel timestamp** on `CLOCK_MONOTONIC`, the same clock as `t_send` and `t_ack`.
- Everything is timed on one clock (the host's), so no clock synchronisation is needed.

The physical press happens somewhere between `t_send` and `t_ack`, plus the relay's turn-on time. So each sample has a latency **interval**:

```
latency_max = t_event − t_send − t_on
latency_min = t_event − t_ack  − t_on
latency     = midpoint;  uncertainty = (t_ack − t_send) / 2
```

The command round trip (`t_ack − t_send`) is typically 1–2 ms with a full-speed USB device. That uncertainty is the same on every path, so it cancels when comparing paths. Absolute numbers carry roughly ±0.5–1 ms of systematic uncertainty; path differences are accurate to statistical precision.

## 2. Hardware

| Item | Use |
| --- | --- |
| Raspberry Pi Pico 2 W (the development board; the radio is unused) | Test fixture, running `rig/` firmware |
| A fresh Raspberry Pi Pico 2 W | The bridge under test (Release firmware) |
| Omron G3VM-61A1 MOSFET relay (×2) | One to press the key; one for the calibration jig (§4) |
| Resistors: 220 Ω (×2), 10 kΩ (×1) | LED current limit, calibration pull-up |
| A spare MX-compatible switch, or two pieces of solid wire | Connection into the K10's hot-swap socket |
| Breadboard and jumper wires | |
| ESP32-S3 / ESP32-C3 | Not needed for this plan; see §10 |

### Relay notes (G3VM-61A1)

- It is a photo-MOSFET relay: an LED input, isolated from a bidirectional MOSFET output. The output polarity doesn't matter, which suits a keyboard matrix. The isolation also keeps the battery-powered keyboard electrically separate from the fixture, so Bluetooth runs aren't skewed by a USB ground or charge path.
- **It is slow by keyboard standards.** The datasheet gives turn-on time 0.8 ms typical and 2.0 ms max, turn-off 0.1 ms typical and 0.5 ms max, measured at 5 mA LED current. Turn-on gets faster with more LED current. Because this delay is the same on all three paths it cancels in comparisons, but it must be measured (§4) and subtracted for absolute numbers.
- LED input: trigger current is 1.6 mA typical, 3 mA max, and absolute maximum LED current is 50 mA.
- Drive the LED at ~10 mA straight from a Pico GPIO set to 12 mA drive strength: GPIO → 220 Ω → pin 1 (anode), pin 2 (cathode) → GND. That gives about (3.3 − 1.2) / 220 ≈ 9.5 mA.
- Optional, for faster turn-on: drive the LED at 20–30 mA through a small NPN or N-MOSFET from the 3.3 V or 5 V rail, with the resistor recalculated. Re-run the calibration after any change.

## 3. Wiring

### 3.1 Choose and remap the test key

- Pick one key and remap it in VIA / Keychron Launcher to **F16** (Linux key code 186). This changes only the keymap, not the firmware. F16 is bound to nothing by default on this Fedora/GNOME setup (xkb names it XF86Launch7, which GNOME leaves unbound), so test presses have no side effects; `latency run --key` takes another code if needed.
- The script also grabs the input device exclusively (`EVIOCGRAB`), so no other program sees the test events.

### 3.2 Connect the relay into the socket

1. Pull the switch from the chosen key's hot-swap socket.
2. Solder a wire to each leg of a spare switch and plug that switch into the socket, so the socket contacts are reliable. Alternatively, push two pieces of solid wire into the socket holes, but don't force anything thicker than a switch leg into the socket.
3. Connect the two wires to the relay output, pins 3 and 4, either way round.

```
  Pico GP22 ──[220 Ω]── 1 ┌─────────┐ 4 ── wire A ── K10 socket contact 1
                          │G3VM-61A1│
  Pico GND ────────────── 2 └─────────┘ 3 ── wire B ── K10 socket contact 2
```

The relay's 130 pF off-state capacitance sits across the switch. QMK's matrix delay is normally long enough that this has no effect. If phantom presses or missed releases appear, reduce lead length; if that doesn't help, note it and switch to the fallback in §10.

### 3.3 Calibration jig (second relay)

```
  Pico GP20 ──[220 Ω]── 1 ┌─────────┐ 4 ── Pico GP21 (input) ──[10 kΩ]── 3V3
                          │G3VM-61A1│
  Pico GND ────────────── 2 └─────────┘ 3 ── GND
```

If the two relays are from the same batch, the jig's timing stands in for the keyboard relay's. Better: calibrate the keyboard relay itself in the jig before installing it, and the jig relay too, and use the per-part result.

## 4. Calibrating relay timing

The fixture firmware has a `CAL` command: it raises the LED GPIO and timestamps the sense input going low (turn-on), then lowers it and timestamps the input going high (turn-off), all on the Pico's microsecond timer.

- Run 1000 cycles with random gaps.
- Record t_on and t_off: mean, standard deviation, min, max.
- Subtract mean t_on from press latencies and mean t_off from release latencies for absolute numbers.

The jitter (standard deviation) of t_on is part of the noise floor of every measurement.

## 5. Fixture firmware (Pico, `rig/`)

Small pico-sdk program; stdio over USB CDC is fine here, since this isn't the bridge.

- Commands, one byte each, no line buffering:

| Command | Action | Reply |
| --- | --- | --- |
| `P` | Press: GPIO high | `K` immediately after |
| `R` | Release: GPIO low | `K` |
| `E` | Echo | `K` (for round-trip measurement alone) |
| `C` | Run the calibration sequence | Results as text lines, then `K` |
| `V` | Version | Version string |

- Act on the command in the receive path before doing anything else; reply immediately after. No logging between receiving and acting.
- GPIO drive strength 12 mA; slew fast.
- Safety: if a press lasts longer than 2 s, release automatically (the host script crashed), so the keyboard is never left with a held key.
- As built: also `S` (status: pressed, automatic releases so far) and `B` (restart into the USB bootloader; the rig has no picotool reset interface). The rig uses its own USB serial interface, polled continuously in the main loop rather than through pico-sdk's stdio (which polls every 1 ms), so a command acts within microseconds of arriving. Pins: GP22 key relay, GP20 jig relay, GP21 jig sense. `C` streams one line `s <t_on_us> <t_off_us>` per cycle (−1 = timed out after 10 ms) and `done <cycles> <timeouts>`; the host computes the statistics. The host finds the rig by its USB product string "Latency rig".

## 6. Host script (`tools/latency`, Linux)

As built: the `latency` command (`pip install -e tools/latency`, already in the
project venv; `[plots]` adds matplotlib for the plots). It reads input events
straight from the kernel, so python-evdev isn't needed, and talks to the rig
over its tty, so pyserial isn't either. Reading the K10's input devices needs
`tools/udev/61-latency-test-keyboard.rules` (or root).

```bash
latency rig version                  # the rig answers
latency rig echo                     # command round trip (sets the ± of every sample)
latency calibrate --relay key        # relay in the jig (§4): latency-data/cal-key-<date>.json
latency devices                      # which input devices each path uses right now
latency run --paths WDB --cal latency-data/cal-key-<date>.json --note "1 m, line of sight"
latency run --paths DB --mode idle --cal ...
latency analyse latency-data/<run>.csv --plots latency-data/plots
```

`run` interleaves the paths in blocks (default 200 samples) and asks you to
switch the K10 between blocks; it saves the CSV after every block, and a
JSON header with the conditions (§8) and the calibration used.


Python 3 with `python-evdev` and `pyserial`.

### Design

- Select the input device for the path under test: by name and phys/uniq field (USB K10, BlueZ K10 device, or the bridge).
- Set the evdev clock to `CLOCK_MONOTONIC` (`EVIOCSCLOCKID`) so event timestamps match `time.monotonic_ns()`.
- Grab the device exclusively.
- Open the fixture's serial port.

### Per sample

1. Wait a random gap (see §7).
2. `t_send = monotonic_ns()`; write `P`; read `K`; `t_ack = monotonic_ns()`.
3. Read events until the F16 key-down (value 1) arrives; use its kernel timestamp as `t_event`. Ignore auto-repeat (value 2) and other keys.
4. Hold for a random 40–100 ms (well above the keyboard's debounce, below the host's auto-repeat delay).
5. Same procedure with `R`, waiting for key-up (value 0).
6. If no event arrives within 500 ms, record a **miss**, release the key, and continue. Misses are results, not errors.

### Output

CSV per run: `path, run_id, sample, edge (press/release), t_send, t_ack, t_event, latency_min, latency_max, latency_mid, miss`, plus a JSON header with conditions (§8).

### Analysis (`latency analyse`)

- Per path and edge: count, misses, median, p95, p99, max, mean ± SD (all on `latency_mid`, after relay correction).
- Overlaid CDF plot and histogram for W, D and B.
- Median difference B − D and B − W with bootstrap 95% confidence intervals.
- If the bridge exposes its internal latency histogram (SPEC Option 2), print it alongside, so the bridge's own processing time can be separated from radio and USB polling time. (Not built yet: the bridge has no such histogram.)

## 7. Test procedure

### 7.1 Setup for each path

- **W:** K10 mode switch to Cable, USB cable to the PC.
- **D:** K10 to Bluetooth on host slot 1 (Fn+1), paired to the PC. Unplug the K10's USB cable (or use a charger only), so it runs as in normal wireless use.
- **B:** K10 to Bluetooth on host slot 2 (Fn+2), paired to the bridge; bridge plugged into the PC. Same cable rule.
- The K10's separate host slots let D and B be switched without re-pairing.

### 7.2 Runs

| Run | Gap between presses | Samples per path | What it shows |
| --- | --- | --- | --- |
| Active | Random 150–400 ms | 1000 press + 1000 release | Latency while typing |
| Idle | Random 5–30 s | 150 press + 150 release | First keypress after the keyboard idles (Classic sniff mode) |
| Loaded (B only) | As Active | 1000 | Same, with other devices connected to the bridge and active |
| Interference (optional) | As Active | 500 | All paths with heavy 2.4 GHz Wi-Fi traffic nearby |

- Random gaps are essential: fixed gaps alias with the keyboard scan, the Bluetooth connection interval and the 1 ms USB poll, and give falsely tight results.
- Interleave paths where practical (W, D, B, W, D, B…) in blocks of ~200 samples, rather than one long run per path, so slow drift (temperature, battery, RF environment) affects all paths equally.
- Same keyboard position, distance (e.g. 1 m, line of sight) and orientation for D and B. Put the bridge where the PC's Bluetooth antenna effectively is (e.g. a front USB port near it), or record both positions.

### 7.3 Expected contributors (for interpreting results)

| Contributor | W | D | B |
| --- | --- | --- | --- |
| Relay turn-on | ✓ | ✓ | ✓ |
| Matrix scan + debounce | ✓ | ✓ | ✓ |
| Keyboard's Bluetooth report rate (90 Hz on K Pro, so up to ~11 ms) | | ✓ | ✓ |
| Sniff mode wake-up (idle runs) | | ✓ | ✓ |
| Radio and retransmissions | | ✓ | ✓ |
| Bridge processing | | | ✓ |
| USB poll at 1 ms | ✓ | ✓ (internal BT adapter is usually USB) | ✓ |
| Host HID stack | ✓ | ✓ (BlueZ + uhid) | ✓ |

The bridge controls sniff and link parameters for its own link, so the Idle run is where it may differ most from Direct, in either direction.

## 8. Record with every run

Date; host kernel and BlueZ versions; host Bluetooth adapter; bridge git hash and settings; K10 firmware and Bluetooth module versions; K10 battery level and whether charging; distance and positions; Wi-Fi activity; relay calibration results used.

## 9. Acceptance

- Calibration: t_on and t_off measured with 1000 samples; t_on jitter (SD) recorded.
- Each path: ≥ 1000 active samples per edge with miss rate reported; idle runs complete.
- Report: table of median / p95 / p99 / max per path and edge, CDF plot, B − D and B − W with confidence intervals, and the bridge's internal histogram.
- Initial target to evaluate against (decision): bridge median within 1 ms of Direct in Active runs, p99 no worse than Direct's, and zero misses.

## 10. Later options

- **Logic-analyser cross-check:** probe the relay output and the bridge's USB D+/D− (≥ 100 MS/s, sigrok full-speed USB decoder) to verify the host-script numbers for path B independently.
- **Synthetic keyboard (ESP32-S3):** the ESP32-S3 has native USB and BLE (but no Bluetooth Classic, nor does the C3). Firmware that acts as a keyboard over USB *and* BLE, timestamping its own "presses", gives a BLE equivalent of W / D / B with no relay or matrix in the path. Useful for M4 (BLE) and for loading the bridge with several devices.
- **Fallback if the relay disturbs the matrix:** a faster analog switch (e.g. a CD4066 / 74HC4066 channel). It needs a shared ground with the keyboard, which loses the relay's isolation, so for Bluetooth runs power the fixture from a battery or an isolated USB supply.
