# SECURITY: Hardening guide for the Bluetooth-to-USB bridge

Companion to SPEC.md. Requirements here are mandatory unless marked **(optional)** or **(decision)**. Where a BTstack function name is given, verify it against the BTstack headers bundled with the pinned pico-sdk before use; names drift between releases.

---

## 1. Why this matters more than usual

The bridge is a keyboard as far as the host is concerned. It works in BIOS and at the disk-encryption prompt, and it can wake a sleeping machine. Anyone who can make the bridge forward their reports can type on the host with no OS-level defence in the way. Anyone who can read the link can capture passwords and disk passphrases.

The bridge is also a Bluetooth *HID host* that stays connectable at all times (so keyboards can reconnect and wake the host). That is exactly the role attacked by CVE-2023-45866 (§3.1).

## 2. Threat model

### In scope

| Attacker | Goal |
| --- | --- |
| Radio-range attacker (no prior access), possibly with a directional antenna or modified controller | Inject keystrokes into the host via the bridge |
| | Pair a rogue device, or replace a bonded keyboard's bond |
| | Eavesdrop on keystrokes (passwords, disk passphrases) |
| | Man-in-the-middle a pairing or a reconnection |
| | Downgrade link security (short keys, legacy crypto) |
| | Crash or take over the bridge through malformed packets |
| | Deny service (stop typing, drain bonds, flood the host) |
| | Track the bridge or user via addresses |
| Malicious software on a host the bridge is plugged into | Use the config interface to pair a rogue device, forget bonds, change settings, or reflash the bridge |

### Out of scope

- Physical attacks: SWD access, glitching, decapping, swapping firmware by hand. Exception: **(optional)** protection of bond keys at rest in flash (§12).
- A compromised keyboard (malicious firmware on the keyboard itself).
- Host OS security beyond what the bridge presents over USB.

## 3. Attacks this guide is built around

| Attack | What it does | Primary mitigation here |
| --- | --- | --- |
| CVE-2023-45866 (HID host keystroke injection, 2023) | BlueZ HID hosts could accept an encrypted connection and keyboard reports from an **unauthenticated, unbonded** device without user interaction. Fixed by making bonded-only the default, because the HID spec requires Security Mode 4 | §4: bonded, encrypted, authenticated links only; no unsolicited pairing |
| BLUFFS, CVE-2023-24023 | Forces weak session keys on BR/EDR SSP and Secure Connections links, enabling impersonation and MitM across sessions. SIG mitigations: reject short keys, use Secure Connections Only Mode, remember that a bond used SC and require SC afterwards | §6: 16-byte keys, SC tracking per bond |
| KNOB, CVE-2019-9506 | Negotiates a 1-byte encryption key | §6: minimum key size |
| BIAS, CVE-2020-10135 | Impersonates a bonded device by downgrading to legacy authentication / role switching | §6: SC bonds must reconnect with SC |
| BLURtooth, CVE-2020-15802 | Cross-transport key derivation overwrites a BR/EDR key from LE (or vice versa) | §6: CTKD disabled |
| Legacy PIN pairing | Passive sniffing of a PIN pairing cracks the link key offline | §5.4 |
| Rogue pairing / pairing race | Attacker device pairs during the pairing window instead of the user's keyboard | §5 |
| Baseband/stack parser bugs (SweynTooth, BrakTooth class) | Crash or code execution from malformed packets | §9 and keeping BTstack and CYW43 firmware current (§11) |

## 4. Connection acceptance

**SEC-1** Only bonded devices may deliver HID reports. A connection from an address with no bond is refused, except for the device the user selected during an open pairing window (§5).

**SEC-2** HID reports are processed only after the link is encrypted **and** the bond's authentication has completed. Reports arriving earlier are dropped and counted.

**SEC-3** Set the Classic security level for the HID PSMs (0x11 control, 0x13 interrupt) to require encryption with a bonded key: Security Mode 4, level 2 minimum; level 4 in strict mode (§6.3). In BTstack: `gap_set_security_level()` and the per-service level on L2CAP registration.

**SEC-4** For incoming Classic HID connections (BTstack `HID_SUBEVENT_INCOMING_CONNECTION`), accept only if the address is bonded, then still enforce SEC-2.

**SEC-5** BLE: reconnect to bonded keyboards using the controller's filter accept list (auto-connection to known devices only). Do not connect to unbonded advertisers outside a pairing window.

**SEC-6** Address match alone never authorises anything: addresses can be spoofed. Authorisation comes from successful encryption with the stored key.

**SEC-7** A device that fails authentication is disconnected, logged, and subject to exponential backoff before its next attempt is accepted (per address, and a global cap on failures per minute).

## 5. Pairing

### 5.1 Pairing window

**SEC-8** The bridge is **not bondable and not discoverable** by default. Pairing happens only in a window the user opens explicitly from the config interface (bridgectl or the web page) or the button.

**SEC-9** The window is time-limited (default 60 s), pairs **one** device, and closes immediately on success, failure, cancel or timeout.

**SEC-10** The user selects the target device from scan results (name, address, RSSI, Classic/BLE). Only that address may pair during the window. A pairing request from any other address is rejected.

**SEC-11** Outside a window, reject all pairing requests, **including from addresses that already have a bond**. Never silently replace an existing bond. (A spoofed address re-pairing would otherwise take over a trusted keyboard slot.) Replacing a keyboard's bond requires forgetting it first.

**SEC-12** BTstack: `gap_set_bondable_mode()` and `gap_discoverable_control()` toggled only by the pairing-window state machine; reject SSP IO capability requests and SM pairing requests outside the window.

### 5.2 IO capabilities and methods

**SEC-13** Advertise IO capability **DisplayOnly** (Classic SSP and BLE SM). Keyboards that can type then get **passkey entry**, which is MitM-protected: the code is shown in the config UI and typed on the keyboard. Devices with no input fall back to Just Works.

**SEC-14** Request bonding, MitM protection and Secure Connections in authentication requirements (`gap_ssp_set_authentication_requirement`, `sm_set_authentication_requirements` with SC | MITM | bonding). The device may still negotiate lower; record what was actually achieved (§5.3).

**SEC-15** Show the passkey only during the pairing it belongs to. Never log it at release log level and never store it.

### 5.3 Record what each bond is worth

**SEC-16** Store per bond: transport (Classic/LE), Secure Connections yes/no, authenticated (MitM) yes/no, encryption key size, pairing method, pairing time. Expose these in `LIST_DEVICES` and the UI, with a clear "weak pairing" label for unauthenticated or legacy bonds.

#### What the pairing labels mean (as implemented, M11)

Two separate questions, each with its own label in `bridgectl devices` and
on the page:

- **Pairing**: how the key was agreed. Could someone who *recorded* the
  pairing work out the key (passive eavesdropping)? Could someone *relaying*
  between the device and the bridge while they paired end up with keys to
  both (man in the middle)?
- **Encryption**: how the traffic is protected afterwards: the cipher and
  the key length.

| Pairing label | Recording the pairing | Man in the middle while pairing | Cases |
| --- | --- | --- | --- |
| **strong pairing** | doesn't give the key | detected (a number is compared) | passkey or numeric comparison, with Secure Connections (Classic or LE) or Classic Simple Pairing (P-192) |
| **unauthenticated pairing** | doesn't give the key (elliptic-curve key exchange) | not detected | Just Works: Classic Simple Pairing or Secure Connections, LE Secure Connections |
| **weak pairing** | gives the key | not detected | LE legacy pairing (Just Works uses a temporary key of 0; a 6-digit passkey is guessed in moments from the recording); Classic legacy PIN |

| Encryption label | Cases |
| --- | --- |
| **128-bit AES-CCM: strong** | every LE link; Classic links of Secure Connections bonds |
| **128-bit E0: OK** | Classic links without Secure Connections. E0 is the older Bluetooth cipher; its known weaknesses are academic at 128 bits. The practical attack, forcing a short key (KNOB), is refused (SEC-18) |

Keys are 16 bytes, i.e. 128 bits; the bridge refuses anything shorter. For a
Classic device that isn't connected the size shows as "128-bit (required)":
it is only known per link.

The two labels are linked one way: if the pairing was **weak** and someone
recorded it, they have the key, and strong encryption no longer protects
that device's traffic. Forgetting and pairing the device again (somewhere
nobody is recording) makes a new key and ends that. An **unauthenticated**
pairing is only exposed to an attacker who was actively interfering at the
moment of pairing; once bonded, that window is closed until the next pairing.
Either way, since M10 an attacker can't pair afresh with the bridge or take
over a bonded device's slot without an open pairing window and a button
press.

The devices on hand (2026-11-06): Magic Keyboard, Magic Mouse 2 and Keychron
K10 Pro support neither Classic Secure Connections nor a way to compare
numbers, so they show unauthenticated pairing and E0 encryption; the Dell mouse pairs with LE
legacy pairing, so it shows weak pairing with AES-CCM encryption (low impact:
pointer movement, not keystrokes). The bridge itself supports Secure
Connections on both transports (docs/hw-tests/M11.md). Practical advice:
pair in private; a keyboard with Secure Connections and passkey entry gets
strong pairing.

### 5.4 Legacy PIN pairing (decision)

Legacy PIN pairing (pre-2.1 keyboards) is crackable by anyone who sniffs the pairing. Recommended handling:

- Allowed only when the user ticks "allow legacy pairing" for **this** pairing window, with a warning.
- Never with a fixed PIN like `0000`: generate a random PIN (at least 6 digits) and show it in the UI for the user to type on the keyboard.
- The bond is labelled weak (SEC-16) and refused entirely in strict mode.

### 5.5 Post-pairing confirmation (recommended)

**SEC-17** After pairing, the new device is in **quarantine**: its reports are not forwarded to the host. The UI shows a short random code; the user types it on the new keyboard; the bridge checks the code from that device's reports and only then marks the bond trusted. This proves the bond belongs to the keyboard in the user's hands (it defeats pairing races and Just Works pairings with the wrong device). Mice: confirm by clicking a button sequence instead, or by explicit approval in the UI.

## 6. Link security and downgrade resistance

### 6.1 Key strength

**SEC-18** Require a 16-byte encryption key on Classic and LE. Classic: reject service-level connections if the negotiated key size is below 16 (`gap_set_required_encryption_key_size(16)` or equivalent, plus an explicit check on the encryption-change event). LE: `sm_set_encryption_key_size_range(16, 16)`. If a real keyboard turns out to need less, log it and raise the issue rather than lowering the global floor (the SIG's absolute floor for BLUFFS is 7 bytes).

### 6.2 Secure Connections tracking (BLUFFS / BIAS)

**SEC-19** If a bond was created with Secure Connections, every later encryption setup for that bond must also use Secure Connections with mutual authentication. A reconnection that negotiates legacy encryption or authentication for an SC bond is disconnected and logged as a possible attack. This is the SIG's own recommendation for BLUFFS.

### 6.3 Security modes (decision)

Two modes, selectable in settings:

| | Compatible (proposed default) | Strict |
| --- | --- | --- |
| Secure Connections | Preferred; legacy SSP allowed | Required (Secure Connections Only Mode: `gap_set_secure_connections_only_mode`, `sm_set_secure_connections_only_mode`) |
| MitM-protected pairing | Preferred | Required (Just Works refused) |
| Legacy PIN | Per-window opt-in (§5.4) | Refused |
| Key size | 16 bytes | 16 bytes |
| Classic security level | Mode 4 level 2+ | Mode 4 level 4 |

Bonds that don't meet strict requirements are kept but disabled while strict mode is on.

### 6.4 Cross-transport key derivation

**SEC-20** Keep CTKD disabled (`ENABLE_CROSS_TRANSPORT_KEY_DERIVATION` must not be defined). Classic and LE bonds for the same device are created and deleted independently.

## 7. Attack surface reduction

**SEC-21** Compile in only what the bridge uses: HID host (Classic), HIDS client and Battery Service client (LE), SDP client, GAP/GATT mandatory services, SM. Leave out RFCOMM, SPP, BNEP/PAN, AVDTP/A2DP, HFP, OBEX and any GATT server services beyond the mandatory ones. Check `btstack_config.h` and CMake link lists in CI.

**SEC-22** Do not publish SDP records the bridge doesn't need. As a HID *host* it needs none for keyboards to reconnect beyond what BTstack requires.

**SEC-23** Classic page scan stays on (required for reconnect and wake). Inquiry scan (discoverable) is off except during a pairing window. This leaves the bridge connectable to anyone; §4 is what makes that safe.

**SEC-24** BLE: the bridge never advertises. It scans only to reconnect bonded devices via the filter accept list, or during a pairing window. Use passive scanning outside pairing.

**SEC-25** Wi-Fi is never started (already a SPEC decision; it also removes a whole stack from the attack surface).

## 8. Privacy

**SEC-26** LE: use a resolvable private address for the bridge (`gap_random_address_set_mode(GAP_RANDOM_ADDRESS_RESOLVABLE)`) and distribute the bridge's IRK during bonding; resolve keyboards' private addresses using their IRKs.

**SEC-27** Classic addresses are fixed; accept that. Use a neutral local name (e.g. "BT HID Bridge"), never anything identifying the user, host or location.

## 9. Robustness against malformed input

**SEC-28** Everything from the radio is hostile: HID reports, report descriptors (SDP), GATT report maps, battery values, device names. Every parser lives in core/, bounds-checks lengths before reading, caps sizes (e.g. report descriptor ≤ 1 KB, name ≤ 64 bytes), and is fuzzed (SPEC §8.1).

**SEC-29** Truncate and sanitise device names before showing them in the UI or logs (strip control characters; escape in the web page).

**SEC-30** Per-device rate limit on forwarded reports (e.g. 1000/s) with counters, so a misbehaving bonded device can't flood the host or starve other devices.

**SEC-31** Bounded resources: fixed connection slots, fixed pending-connection count, no allocation driven by remote input. A remote device must not be able to exhaust bond storage: bonds are only created through the pairing window.

**SEC-32** Watchdog stays enabled; a crash reboots into a safe state (pairing window closed, bonds intact).

## 10. Secrets and data handling

**SEC-33** Release builds never log key report contents, keycodes, or anything derived from keystrokes. Report logging exists only in debug builds behind `BRIDGE_DEBUG_LOG_REPORTS`. CI fails if a release build has it (or `BRIDGE_ENABLE_INJECT`) enabled.

**SEC-34** Link keys, LTKs, IRKs and CSRKs never leave the device: no config command reads them, no log prints them, no status field includes them.

**SEC-35** "Forget device" deletes the device's keys from BTstack's storage (`gap_delete_bonding` / `gap_drop_link_key_for_bd_addr` and the LE device DB entry) and the app's metadata. "Factory reset" wipes all bonds and settings.

## 11. Config interface and firmware updates (host-side attacker)

Any software on the host can talk to the config interface, and any website the user grants WebHID access to can too. Security-sensitive operations need proof that a person is present at the bridge.

**SEC-36 (decision)** Require **physical presence confirmation** for: opening a pairing window, forgetting devices, factory reset, changing security mode, and rebooting into BOOTSEL. Proposed method: press the Pico's BOOTSEL button within 10 s of the request (the firmware reads it as a user-presence button). Read-only commands (`GET_INFO`, `GET_STATUS`, `LIST_DEVICES`, logs at release level) need no confirmation.

**SEC-37** The picotool reset interface (SPEC §5.7) lets any host software reboot the bridge into BOOTSEL and load arbitrary firmware, which could then forward or record keystrokes. Keep it in development builds; in release builds either disable it (`BRIDGE_ENABLE_RESET_IFACE=OFF`) or route it through the same presence check (decision).

**SEC-38** `INJECT` is debug-only (already in SPEC) and must be absent from release builds (SEC-33).

**SEC-39** Keep BTstack, cyw43-driver and the CYW43439 Bluetooth firmware blob current. Pin versions, report them in `GET_INFO`, and review the Bluetooth SIG's security notices and BTstack release notes when updating the pico-sdk.

## 12. Bond keys at rest (optional)

Bond keys are stored in flash, which is an external QSPI chip on the Pico 2 W: anyone with the board can dump it (BOOTSEL + picotool, or a clip on the chip) and recover the link keys. With the keys an attacker can decrypt sniffed traffic or impersonate a keyboard.

The RP2350 can help, but only partly, and the steps are irreversible (OTP fuses). Do this last, on a spare board first.

**Tier 1, moderate effort: encrypt bonds with a key in OTP**

- On first boot, generate a random 256-bit key with the hardware TRNG and program it into one OTP page.
- Lock that page so the USB bootloader (picotool) and Non-secure code cannot read it, leaving Secure read access for our firmware. OTP page locks have separate bootloader, Non-secure and Secure levels, and once locked, `picotool otp get` on that page fails permanently.
- Wrap BTstack's TLV storage interface (`btstack_tlv_t`) with an implementation that encrypts each value with AES-GCM (mbedtls in pico-sdk) under that key, with the tag as key ID and a per-write nonce.
- Defeats: dumping the flash chip or reading flash via picotool.
- Does not defeat: an attacker loading their own firmware (it runs Secure and can read the OTP key), SWD access, or glitching. A practical attack against the RP2350's OTP protection was presented at WOOT'25.

**Tier 2, high effort: secure boot and debug lockdown**

- Enable RP2350 secure boot (only signed images run) and disable debug in OTP.
- Every build must then be signed (`picotool seal --sign`), which changes the development loop, and a lost signing key bricks updates.
- Closes the "load your own firmware" gap from Tier 1.

Recommendation: Tier 1 only, as a final optional milestone, if the user wants it. Skip Tier 2 for this project.

**Decision (2026-11-05):** Tier 1 accepted, not to be implemented for now. Tier 2 not planned.

## 13. Testing

### Workstation

- core/ holds the security policy as pure functions: `may_accept_connection(bond, link_state)`, `may_forward_report(device)`, pairing-window state machine, downgrade checks (SC bond reconnecting without SC), quarantine and confirmation-code checks, backoff. Each has host tests covering accept and reject paths.
- Fuzz every parser (SEC-28).
- CI checks: release build has no INJECT, no report logging, CTKD undefined, unused BTstack features absent, reset interface per the SEC-37 decision.

### Device (real attacks, run deliberately)

| Test | How |
| --- | --- |
| Unbonded HID injection (CVE-2023-45866 style) | From a Linux machine, emulate a Bluetooth HID keyboard (e.g. Marc Newlin's public proof-of-concept tooling, or BlueZ with a HID profile) and connect to the bridge without pairing. Expect: refused, nothing typed on the host |
| Pairing outside the window | Attempt to pair from a phone/laptop when no window is open. Expect: rejected |
| Spoofed bonded address | Change a test controller's address to a bonded keyboard's and connect / attempt to pair. Expect: authentication fails or pairing rejected; bond unchanged |
| Pairing race | Open a window for keyboard A; have device B try to pair. Expect: B rejected |
| Key size and SC | Use a Linux test machine with `btmon` as the peer, or the HCI log from the bridge, to confirm 16-byte keys and SC in use; try a peer limited to shorter keys and confirm rejection |
| Downgrade on reconnect | Bond with SC, then reconnect from a peer configured for legacy encryption. Expect: disconnect + log |
| Malformed traffic | Send oversized/garbage reports and descriptors from an emulated device (bonded test device). Expect: no crash, counters increase |
| Release build audit | Confirm no keystroke content in logs while typing; config interface cannot read keys |

Record results in `docs/hw-tests/` per SPEC §8.4.

## 14. Milestone placement

Written before the firmware existed; M0-M9 were built without this guide. What is met and what is missing is in docs/investigations/security-audit.md; the remaining work is scheduled from there (SPEC §9).

| Milestone | Security work |
| --- | --- |
| M3 (first Classic keyboard) | SEC-1–16, 18–25, 28–35. Policy is built in from the first Bluetooth code, not retrofitted |
| M4 (BLE + multiple) | LE side of the above, SEC-26, filter accept list, per-device rate limits |
| M5 (hardening) | Run the §13 device attack tests; backoff tuning |
| M7 (WebHID + controls) | SEC-17 confirmation UI, SEC-36 presence confirmation, SEC-37 decision |
| M8 (optional) | §12 Tier 1 |

## 15. References

- CVE-2023-45866 (Bluetooth HID host keystroke injection, Marc Newlin, 2023) — Ubuntu and Debian advisories; BlueZ fix changing `ClassicBondedOnly` default
- CVE-2023-24023 BLUFFS — Daniele Antonioli (EURECOM), ACM CCS 2023; Bluetooth SIG statement on BLUFFS
- CVE-2019-9506 KNOB; CVE-2020-10135 BIAS; CVE-2020-15802 BLURtooth — Bluetooth SIG security notices
- Bluetooth HID Profile specification (Security Mode 4 requirement for HID hosts)
- BTstack documentation: GAP, SM, HID host, TLV
- RP2350 datasheet: OTP, page locks, secure boot; pico-sdk `picotool seal`
- "Hacking the RP2350" (WOOT'25) — limits of OTP protection
