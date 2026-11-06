"""bridgectl scan / pair / forget / devices."""
from __future__ import annotations

from . import proto
from .events import event_stream

PAIR_TIMEOUT_S = 75  # firmware gives up after 60 s


def _addr(frame_payload: bytes) -> bytes:
    return bytes(frame_payload[:6])


def cmd_scan(c, args) -> int:
    c.scan_start(args.seconds)
    print(f"Scanning {args.seconds} s for keyboards and mice in pairing mode...")
    found = 0
    for frame in event_stream(c, timeout=args.seconds + 5):
        if frame.cmd == proto.EVT_SCAN_RESULT:
            r = proto.decode_scan_result(frame.payload)
            rssi = f"{r.rssi:4d} dBm" if r.rssi is not None else "   ? dBm"
            bus = "BLE" if proto.is_le(r.atype) else "BR/EDR"
            print(f"{proto.format_addr(r.addr)}  {rssi}  {bus:<6} {r.kind:<14} "
                  f"{r.name or '(no name)'}", flush=True)
            found += 1
        elif frame.cmd == proto.EVT_DEVICE_STATE:
            if proto.decode_device_state(frame.payload).state == 7:
                break
    else:
        c.scan_stop()
    print(f"{found} found." + (" Pair with: bridgectl pair <address>" if found else ""))
    return 0


def _pair_event(frame, addr: bytes):
    """-> (exit code or None to keep waiting, message or None)."""
    p = frame.payload
    if frame.cmd == proto.EVT_PAIRING_PASSKEY and _addr(p) == addr:
        _, passkey = proto.decode_passkey(p)
        return None, f"On the keyboard, type  {passkey:06d}  then press Enter."
    if frame.cmd == proto.EVT_PAIRING_PIN and _addr(p) == addr:
        _, pin = proto.decode_pin(p)
        return None, f"On the keyboard, type  {pin}  then press Enter."
    if frame.cmd == proto.EVT_DEVICE_STATE and _addr(p) == addr:
        st = proto.decode_device_state(p)
        if st.state_name == "connected":
            return 0, f"Connected (slot {st.slot}). Paired and ready."
        if st.state_name == "failed":
            return 1, f"Pairing failed (status 0x{st.status:02x})."
        if st.state_name == "paired":
            return None, "Paired."
    return None, None


def cmd_pair(c, args) -> int:
    addr = proto.parse_addr(args.address)
    atype = proto.ATYPE_BY_NAME[args.type] if args.type else None
    if args.allow_legacy:
        print("Legacy PIN pairing allowed: weaker than modern pairing (anyone recording the\n"
              "radio during pairing can break the key). Only for keyboards older than\n"
              "Bluetooth 2.1.")
    c.pair(addr, atype, args.allow_legacy)
    print(f"Pairing with {proto.format_addr(addr)} (keyboard must be in pairing mode)...")
    paired = False
    for frame in event_stream(c, timeout=PAIR_TIMEOUT_S):
        # A BLE keyboard advertising with a private address connects under
        # its identity address once paired, so after "paired" any connect
        # event is ours.
        target = addr
        if paired and frame.cmd == proto.EVT_DEVICE_STATE:
            target = _addr(frame.payload)
        code, msg = _pair_event(frame, target)
        if msg == "Paired.":
            paired = True
        if msg:
            print(msg, flush=True)
        if code is not None:
            return code
    print("No result (timed out or interrupted). Check `bridgectl devices`.")
    return 1


def cmd_forget(c, args) -> int:
    if args.all:
        c.forget(proto.FORGET_ALL)
        print("Forgot all devices.")
    elif args.address:
        c.forget(proto.parse_addr(args.address))
        print(f"Forgot {args.address.upper()}.")
    else:
        print("error: give an address or --all")
        return 2
    return 0


def _ago(s: int) -> str:
    if s < 120:
        return f"{s} s"
    if s < 7200:
        return f"{s // 60} min"
    return f"{s // 3600} h"


def battery_text(e) -> str:
    """'battery 51%', with charging / low / how old, or '' if never reported."""
    if e.battery is None:
        return "battery unknown" if e.connected else ""
    parts = [f"battery {e.battery}%"]
    if e.charging:
        parts.append("charging")
    elif e.battery <= 15:
        parts.append("LOW")
    if e.battery_age_s is not None and (not e.connected or e.battery_age_s >= 600):
        parts.append(f"reported {_ago(e.battery_age_s)} ago")
    return ", ".join(parts)


def cmd_devices(c, args) -> int:
    entries = c.list_devices()
    if args.json:
        import json
        print(json.dumps([{"address": proto.format_addr(e.addr), "type": proto.atype_name(e.atype),
                           "name": e.name, "kind": e.kind, "connected": e.connected,
                           "slot": e.slot, "protocol": e.protocol or None,
                           "provides": e.caps, "battery": e.battery,
                           "battery_age_s": e.battery_age_s, "charging": e.charging,
                           "security": security_data(e), "magic_mouse": mm_text(e) or None}
                          for e in entries], indent=2))
        return 0
    if not entries:
        print("No paired devices. Use `bridgectl scan` then `bridgectl pair <address>`.")
    for e in entries:
        state = f"connected (slot {e.slot})" if e.connected else "not connected"
        bus = "BLE" if proto.is_le(e.atype) else "BR/EDR"
        print(f"{proto.format_addr(e.addr)}  {state:<21} {bus:<6} {e.kind:<14} "
              f"{e.name or '(no name)'}")
        if e.connected:
            what = f" ({', '.join(e.caps)})" if e.caps else ""
            print(f"{'':19}{e.protocol} protocol{what}")
        for line in (security_text(e), battery_text(e), mm_text(e)):
            if line:
                print(f"{'':19}{line}")
    return 0


def _method(e) -> str:
    if e.security & proto.SEC_LEGACY:
        return "legacy PIN"
    return "passkey" if e.security & proto.SEC_AUTHENTICATED else "Just Works"


def security_text(e) -> str:
    """How the pairing was made (SECURITY.md SEC-16); weak ones say so."""
    if not e.security & proto.SEC_KNOWN:
        return "pairing   unknown (no key stored?)"
    sc = "Secure Connections" if e.security & proto.SEC_SC else "no Secure Connections"
    key = f", {e.key_size}-byte key" if e.key_size else ""
    weak = "  WEAK: " + ("legacy PIN pairing" if e.security & proto.SEC_LEGACY
                         else "unauthenticated, no passkey was compared") if e.weak else ""
    return f"pairing   {_method(e)}, {sc}{key}{weak}"


def security_data(e) -> dict | None:
    if not e.security & proto.SEC_KNOWN:
        return None
    return {"method": _method(e), "secure_connections": bool(e.security & proto.SEC_SC),
            "authenticated": bool(e.security & proto.SEC_AUTHENTICATED),
            "key_size": e.key_size or None, "weak": e.weak}


def mm_text(e) -> str:
    """Magic Mouse 2 multitouch (scrolling) state, '' for other devices."""
    state = proto.MM_STATES.get(e.mm & 0x0F, f"state {e.mm & 0x0F}")
    if not state:
        return ""
    seen = ", touch reports arriving" if e.mm & proto.MM_REPORTS else ", no touch reports yet"
    return f"multitouch {state}{seen if state == 'on' else ''}"


def add_parsers(sub) -> None:
    ps = sub.add_parser("scan", help="find Bluetooth keyboards/mice in pairing mode")
    ps.add_argument("--seconds", type=int, default=10, help="1..60 (default 10)")
    ps.set_defaults(fn=cmd_scan)
    pp = sub.add_parser("pair", help="pair and connect (shows any passkey to type)")
    pp.add_argument("address", help="AA:BB:CC:DD:EE:FF from `scan`")
    pp.add_argument("--type", choices=list(proto.ATYPE_BY_NAME),
                    help="address type (default: as seen by the last scan, else classic)")
    pp.add_argument("--allow-legacy", action="store_true",
                    help="allow legacy PIN pairing (pre-2.1 keyboards; weak)")
    pp.set_defaults(fn=cmd_pair)
    pf = sub.add_parser("forget", help="remove a paired device")
    pf.add_argument("address", nargs="?")
    pf.add_argument("--all", action="store_true", help="forget every device")
    pf.set_defaults(fn=cmd_forget)
    sub.add_parser("devices", help="paired devices and their state").set_defaults(fn=cmd_devices)
