# Latency results, 2026-11-09

Raw data from the first latency session (method: [LATENCY.md](../../../LATENCY.md);
summary: the main [README](../../../README.md#latency)). Re-analyse with:

    latency analyse docs/latency/2026-11-09/W-wired.csv docs/latency/2026-11-09/D-direct-bt.csv docs/latency/2026-11-09/B-bridge.csv

| File | Run |
| --- | --- |
| `cal-key-2026-11-09.*` | Relay calibration, 1000 cycles: turn-on median 48 µs, turn-off 206 µs, no timeouts (subtracted from every sample) |
| `W-wired.*` | K10 Pro over USB-C straight into the laptop |
| `D-direct-bt.*` | K10 Pro (host slot 1) over the laptop's own Bluetooth (BlueZ 5.86) |
| `B-bridge.*` | K10 Pro (host slot 2) through the bridge, the only device connected |
| `B-bridge-mouse-active.*` | As `B-bridge`, with the Dell Mouse (BLE) also on the bridge and kept moving (about 125 reports/s) |

Each run: 1000 presses, active mode (gaps 150–400 ms, holds 40–100 ms), key
F16, runs back to back (not interleaved). Each `.json` holds the conditions:
kernel, BlueZ, bridge firmware, rig version, calibration.

Setup: Fedora 44, kernel 6.19.10, Dell XPS 13 9370. Rig: the former dev Pico
2 W, rig firmware 0.1.0 with pins GP22/GP20/GP21 (it reports `aa021d5`, a hash
left over from when its build directory was configured). Bridge: a fresh Pico
2 W, Release firmware 0.11.0 at `6c1a68d` (the `git` field in the bridge
runs' `.json` is authoritative; the free-text note in `B-bridge.json` names a
later commit by mistake), plugged in through a VL820 USB hub. That UF2 came from a build directory
configured before M10, whose cached options kept the picotool reset
interface on (`build_flags: reset-iface`); otherwise it was a Release build.
The reset interface is idle USB plumbing and doesn't touch the input path.

Bridge stats over the runs: `dropped 0`, `rate limited 0`, keyboard queue
max 0 both times. Main loop 5% busy (longest pass 2.4 ms) with the K10 alone;
22% busy (longest pass 5.6 ms) with the mouse active.
