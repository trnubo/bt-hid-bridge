# M8 investigations: renaming Apple devices, Magic Mouse gestures

Findings and recommendations, for a decision before building (SPEC M8).
Date: 2026-11-05.

## 1. Renaming Apple devices

Apple keyboards and mice keep the name the last Mac gave them
("variley's Magic Keyboard"); the bridge reads it with a Remote Name Request
and stores it in the bond record.

**What macOS does.** System Settings → Bluetooth → (i) → Name writes a new
name *into the device*, which then reports it to every host. Apple's support
page says some accessories don't support custom names. How the Mac writes it
is not documented, and I found no public reverse engineering of it.

**What the devices expose.** Both Apple descriptors logged in M6 (Magic
Keyboard A1644, Magic Mouse 2) have a 64-byte vendor *feature* report,
ID 0x55 on page 0xFF02. It is the obvious candidate for Apple's configuration
channel (the FreeBSD thread below also notes the Magic Mouse needs a vendor
feature report before it sends touch data), but nothing public ties it to
the name, and writing undocumented feature reports to someone's keyboard
risks leaving it in an odd state.

**Recommendation: an alias on the bridge.**
- A `RENAME [addr][name]` command (protocol v8) sets the bond's name and
  marks it user-set, so a later Remote Name Request doesn't overwrite it;
  persisted with the bond. `bridgectl rename ADDR NAME`; an edit button on
  the web page. Applies to every device, not only Apple's. Small: bonds blob
  gains a flag, one command, CLI and web.
- The device itself keeps its old name (another host still sees
  "variley's ..."); renaming it for real is a job for a Mac, or an iPhone/iPad
  (iOS can't rename either), so the bridge only renames what it shows.
- Optional, low-risk probe: in a debug session, *read* feature report 0x55
  (GET_REPORT, no write) from both devices and log it. If the name appears
  in it, writing it could be investigated further; until then, no writes.

**Decision (2026-11-05): not built.** A bridge-side alias is cosmetic. If it
is built later, the CLI and web page must say plainly that the name applies
only to this bridge and this pairing: it lives in the bond record, so it is
lost when the device is forgotten or re-paired, and the device keeps its own
name everywhere else.

## 2. Magic Mouse gestures (scrolling)

Source: Linux `drivers/hid/hid-magicmouse.c` (master), read for this note.

**Enable.** The Magic Mouse 2 (Lightning and USB-C) enters multitouch mode
on a Feature SET_REPORT with report ID 0xF1, payload `02 01`
(first-generation Magic Mouse: ID 0xD7, payload `01`). Linux sends it at
connect over Bluetooth; if the mouse answers "invalid report id" (-EIO) it
retries once after 500 ms. On the bridge: `hid_host_send_set_report(cid,
HID_REPORT_TYPE_FEATURE, 0xF1, {02 01})` once the connection is up.

**Report 0x12 in multitouch mode.** Length 8 (no touches) or 14 + 8 × N
(N up to 15):
- byte 1: buttons (bit 0 left, bit 1 right); bytes 2-3 X, 4-5 Y (signed 16,
  as now: the M6 descriptor describes these, so pointing keeps working);
  bytes 6-13 unused / timestamp.
- each touch, 8 bytes: x = signed 12 bits (byte 0 + low nibble of byte 1),
  y = signed 12 bits (high nibble of byte 1 + byte 2, negated), touch
  major/minor (bytes 3, 4), size (byte 5, 6 bits), id (4 bits across bytes 5-6),
  orientation (byte 6), state (byte 7 & 0xF0: 0x30 start, 0x40 drag).

**Scrolling (Linux's algorithm).** Each dragging touch is compared with an
anchor set when it started; every (64 − speed) × accel units of movement
(224 with the defaults) is one wheel detent, vertical → wheel, horizontal →
pan. With high-resolution scrolling, a 90-unit threshold starts it and every
22 units is 1/10 detent (wheel resolution multiplier 120). Linux also
derives a middle click from where a single firm touch is (|x| < 350) when
the mouse clicks.

**Fit on the bridge.**
- The USB mouse already has wheel and AC Pan (8-bit, one detent per unit).
  Low-resolution scrolling needs no USB change: the bridge sums detents into
  the existing report.
- Smooth scrolling needs high-resolution scroll: a Resolution Multiplier
  feature in the USB descriptor (hosts set it; Linux and Windows support it),
  which is the "Deferred" item in SPEC §2. A bigger change: descriptor,
  hub/router and every mouse source.
- No momentum: neither Linux's driver nor a USB mouse report has inertia; on
  a Mac the OS adds it. Kinetic scrolling would have to be synthesised by the
  bridge (repeat decaying wheel steps after the finger lifts) - possible, but
  it's guessing what the user wants; not recommended at first.
- Detection: report 0x12 with this descriptor (fingerprint: mouse report
  0x12 + vendor feature 0x55 + battery 0x90), so no Apple-only lookup tables;
  the multitouch parser lives in core/ (pure, fuzzed: it reads radio bytes).
- Cost: enable request + retry in the Classic adapter; touch parser and
  scroll state machine in core/ with host tests (recorded reports from the
  mouse make good fixtures); a speed setting; a tuning session on hardware.
  Roughly a milestone's worth of work for phase 1.

**Recommendation.**
- Phase 1 (worth doing): enable multitouch, vertical and horizontal scrolling
  with Linux's algorithm at low resolution, a `magic_mouse_scroll` setting
  (off / speed), middle click from touch position as an option. Keeps
  pointer and clicks exactly as now if the enable fails.
- Phase 2 (later, with the Deferred hi-res item): high-resolution wheel via
  the Resolution Multiplier, which also benefits other mice.
- **Decision (2026-11-05): phase 1 becomes milestone M9.**
- Not planned: momentum, swipe/pinch gestures (no USB mouse equivalent; a
  host would need a touchpad interface, which is out of scope).

## Sources
- [Apple: Change the name of a Bluetooth accessory](https://support.apple.com/en-au/101407)
- [Apple Community: Unable to rename Magic Keyboard name](https://discussions.apple.com/thread/7964849)
- [FreeBSD bluetooth list: Apple Magic Mouse (descriptor with feature 0x55, initialisation report)](https://lists.freebsd.org/pipermail/freebsd-bluetooth/2015-September/002000.html)
- [Linux hid-magicmouse.c](https://raw.githubusercontent.com/torvalds/linux/master/drivers/hid/hid-magicmouse.c)
- [Phoronix: Linux patches for Apple Magic Keyboard/Mouse battery over Bluetooth](https://www.phoronix.com/news/Apple-Magic-Bluetooth-Battery)
- [Linux input list: HID: magicmouse: Magic Mouse 2 USB battery capacity](https://www.spinics.net/lists/linux-input/msg73217.html)
- [magic-mouse-enhancer (Windows; enable reports F1 02 01 / D7 01)](https://github.com/saulatalibaig/magic-mouse-enhancer/tree/main)
