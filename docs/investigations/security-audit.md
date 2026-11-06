# Security audit against SECURITY.md

Date: 2026-11-05, firmware 0.9.0 (d95108f). SECURITY.md assumed its rules
would be built in from M3 on; M0-M9 were built without it, so this checks
each requirement against the code as it is. **From reading the code (ours
and BTstack's in the pinned pico-sdk); no attack has been tried on hardware.**

Status: **met**, **partial**, **gap**. Priority for gaps: **P1** an attacker
in radio range or on the host can type on the host or read keystrokes;
**P2** weakens a defence or the record of one; **P3** small or hygiene.

## P1 gaps

| # | SEC | Finding | Proposed fix |
| --- | --- | --- | --- |
| G1 | 8, 11, 12 | **Classic re-pairing of a bonded address.** `gap_set_bondable_mode(1)` and `gap_ssp_set_auto_accept(1)` are set for good (bt_gap.c). A device spoofing a bonded keyboard's address (sniffable) can answer the link-key request with "key missing" and start SSP; we accept, Just Works (it claims NoInputNoOutput). BTstack uses the new key for that connection (and stores it, since bondable), the address is in our bonds, so `pairing_accept_incoming` accepts the HID channels: keystroke injection, and the real keyboard's bond is replaced. Turning bondable off alone isn't enough: BTstack still completes general-bonding SSP for the session, it just doesn't store the key | Refuse pairing outside a window for that address: IO capability negative reply (and PIN negative reply) unless the pairing state machine has a window open for it; bondable only during the window; SSP auto-accept off, user confirmation answered by us (accept only the target). A core/ policy function `may_pair(window, addr)` with host tests |
| G2 | 11, 12 | **LE re-pairing.** `sm_handler` confirms any Just Works / numeric comparison and starts HIDS on `SM_EVENT_PAIRING_COMPLETE`, window or not. A device advertising with a bonded LE address is connected by the reconnect logic and can pair afresh | Decline SM pairing (`sm_bonding_decline`) unless a window is open for that address; on reconnect only re-encryption with the stored LTK is accepted |
| G3 | 33 | **Keystrokes in logs.** The first 3 Classic and 8 LE input reports of every connection are logged at INFO in all builds (bt_classic_hid.c, bt_le_hids.c), and the log stream goes to any host program that subscribes. The first keys after a keyboard reconnects (e.g. a password at a lock screen or disk prompt) end up there | Report logging only with `BRIDGE_DEBUG_LOG_REPORTS` (Debug builds), never keyboard reports at INFO; CI fails if a Release build has it |
| G4 | 18 | **No minimum key size** (KNOB). Neither `gap_set_required_encryption_key_size` nor `sm_set_encryption_key_size_range` is called | 16 bytes on both; check the four test devices still connect |
| G5 | 36 | **Host software can pair, forget, reconfigure, reboot to BOOTSEL** with no person present. A host program (or a website given WebHID access) can open a pairing window and pair a device the attacker controls | Decision: presence confirmation (BOOTSEL press within 10 s) for pair, forget, factory reset, security settings, BOOTSEL |
| G6 | 37 | **picotool reset interface on in Release** (`BRIDGE_ENABLE_RESET_IFACE` defaults ON): host software can reboot to BOOTSEL and flash anything | Decision: off in Release, or behind the presence check |
| G7 | 5.4 | **Fixed legacy PIN `0000`**, offered for any legacy pairing | Decision: random 6-digit PIN, only with a per-window opt-in, bond labelled weak |

## P2 gaps

| # | SEC | Finding | Proposed fix |
| --- | --- | --- | --- |
| G8 | 14 | Classic auth requirement is "MITM not required"; LE requests SC + bonding without MITM. Keyboards that could do passkey entry may end up with Just Works | Request MITM on both; devices that can't still fall back to Just Works (recorded, G9) |
| G9 | 16 | Bonds don't record what the pairing achieved (SC, MITM, key size, method, time); nothing shows a "weak pairing" | Store per bond; `LIST_DEVICES`, CLI and page show it (protocol change) |
| G10 | 19 | No Secure Connections downgrade check on reconnect (BLUFFS/BIAS) | Needs G9: an SC bond reconnecting without SC is disconnected and logged |
| G11 | 6.3 | No security modes | Decision: compatible (default) / strict |
| G12 | 7 | No backoff after failed authentication | Per-address exponential backoff plus a global cap; core/ with tests |
| G13 | 29 | Device names aren't sanitised: control characters reach logs and `bridgectl` output (terminal escape sequences). The web page is fine (textContent only) | Strip control characters when the name is stored (core/, tested) |
| G14 | 30 | No per-device rate limit | Cap forwarded reports per device (e.g. 1000/s), count the excess |
| G15 | 15 | Passkeys are logged at INFO (also streamed); the PAIRING_PASSKEY event already carries them | Log that a passkey was shown, not the number |
| G16 | 17 | No post-pairing quarantine / confirmation code | Decision (recommended by the guide; larger UX change) |
| G22 | 18, 19 | Encryption switched off on a live Classic link isn't acted on. Channels need an encrypted link to open (Met 2), but BTstack only clears its "encrypted" flag when an Encryption Change event reports encryption off: the HID channels stay open and reports keep being forwarded unencrypted. Secure Simple Pairing links aren't allowed to turn encryption off, but a legacy-paired device or a misbehaving controller could. LE can't switch encryption off without disconnecting | Disconnect a Classic HID link whose encryption goes off, and drop its reports until then; log it. Check in core/ that a report is only accepted from a link known to be encrypted |

## P3 gaps

| # | SEC | Finding | Proposed fix |
| --- | --- | --- | --- |
| G17 | 39 | `GET_INFO` doesn't report BTstack / cyw43 versions | Add them (protocol change) |
| G18 | 35 | No factory reset (forget all keeps settings) | `FORGET` all + settings reset, behind presence |
| G19 | 26 | Bridge uses its public address on LE (it only connects, never advertises; the address is visible to a sniffer of its connection requests) | Low value: Classic address is fixed anyway. Recommend skip, record |
| G20 | 24 | Scanning to reconnect: check active vs passive | Passive outside pairing |
| G21 | 21 | Unused BTstack parts: the linker drops unreferenced code, but nothing checks it | CI: check the Release map for RFCOMM/BNEP/AVDTP symbols |

## Met

| SEC | Evidence |
| --- | --- |
| 1, 4 | `pairing_accept_incoming` declines HID from unbonded addresses (except the pairing target) |
| 2 | Classic: hid_host registers its PSMs at security level 2, so the channels open only on an encrypted link. LE: HIDS starts only after pairing or re-encryption completes |
| 5 | LE reconnects through the filter accept list of bonded addresses |
| 9, 10 | Pairing window is time-limited, one device, a chosen target (core/pairing.c) |
| 13 | IO capability DisplayOnly (Classic and LE); NoInputNoOutput only for button pairing |
| 20 | `ENABLE_CROSS_TRANSPORT_KEY_DERIVATION` not defined |
| 23, 24 | Discoverable only during a window; never advertises |
| 25 | No Wi-Fi |
| 27 | Local name "BT HID Bridge" |
| 28 | Descriptor, report, touch, protocol and advertisement parsers in core/, fuzzed in CI |
| 31 | Fixed tables, no allocation from remote input |
| 32 | Watchdog on; pairing state is RAM-only, so a crash reboots with the window closed |
| 34 | No command, log or status field carries link keys or LTKs |
| 35 | Forget drops the link key / LE bond and our record |
| 38 | INJECT compiled only in Debug by default |

## Decisions (2026-11-05)

- G5: presence confirmation (BOOTSEL press within 10 s) for pair, forget,
  factory reset, security settings and reboot to BOOTSEL.
- G6: picotool reset interface off in Release builds.
- G7: legacy PIN only with a per-window opt-in, random 6-digit PIN, bond
  labelled weak.
- G11 (strict mode) and G16 (quarantine): deferred.
- G8 (request MITM, 2026-11-06): deferred, and questionable: none of the
  devices on hand can do passkey entry, so it would change nothing for them
  and risks pairing failures with devices that refuse MITM. Revisit with G9's
  data on what devices actually achieve.
- G22 (2026-11-06): added from the review of the audit; scheduled for M11.
- Scheduled: P1 gaps plus G13 and G15 in M10; the other P2 and P3 items in
  M11 (SPEC §9).

## What M11 did (2026-11-06)

| # | Outcome |
| --- | --- |
| G9 | LIST_DEVICES carries a security byte (Secure Connections, authenticated, legacy) and the key size, read from BTstack's key stores (Classic link key type, LE key flags), so existing bonds show it too. `bridgectl devices` and the page label weak pairings. **Pairing time is not recorded:** the bridge has no clock |
| G10 | Already done by BTstack: in Release builds (no `ENABLE_TESTING_SUPPORT`) it disconnects a Classic link whose bond came from Secure Connections but which encrypts with E0. The bridge now also logs it as a possible attack and counts it towards the backoff. LE: re-encryption always uses the stored key and fresh pairing needs a window (M10), so there is nothing to downgrade |
| G12 | core/auth_backoff.c: per address 2 s doubling to 5 min; ten failures in a minute from any addresses make the bridge drop every new connection for the rest of that minute. Counted: failed authentication, refused pairing (Classic and LE), failed LE re-encryption, encryption switched off, SC downgrade. Failures within 1 s are one attempt. Enforced at ACL / LE connection complete (disconnect at once); the pairing target is exempt |
| G14 | 1000 reports per second per Bluetooth device (hub.c), excess dropped and counted (GET_STATS `rate_limited`), logged once per second it happens. INJECT devices aren't limited (benchmarks) |
| G17 | GET_INFO has the BTstack, cyw43-driver and controller firmware versions |
| G18 | FACTORY_RESET command (bonds and settings), behind presence; `bridgectl factory-reset`, a button on the page |
| G19 | Skipped, as recommended |
| G20 | Already met: outside a pairing scan, LE reconnects use the controller's connect-from-accept-list, which never sends scan requests; active scanning only runs during a pairing scan (names come in scan responses) |
| G21 | CI fails if the Release image links RFCOMM, SPP, BNEP/PAN, AVDTP/A2DP/AVRCP, HFP/HSP, OBEX/GOEP/PBAP/MAP, SCO or mesh symbols. The ATT server that remains is the mandatory GAP/GATT one |
| G22 | A Classic Encryption Change reporting encryption off marks the connection insecure (its reports are dropped) and disconnects it (core/link_sec.c decides) |

## Bond keys at rest (§12)

**Decision (2026-11-05):** Tier 1 (encrypt the TLV store with a key in OTP)
accepted, **not to be implemented for now**. Tier 2 not planned.

## Testing the P1 fixes on hardware

G1 and G2 can only really be shown with a second device that spoofs a bonded
keyboard's address and tries to re-pair: e.g. a spare Pico W running a small
BTstack HID-device program with a set address, or a Linux machine whose
controller allows a public-address change. Without one, the fixes are tested
in core/ (policy) and on hardware only for "nothing broke" (pairing,
reconnects, the four test devices).
