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
            print(f"{proto.format_addr(r.addr)}  {rssi}  {proto.cod_kind(r.cod):<14} "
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
    c.pair(addr)
    print(f"Pairing with {proto.format_addr(addr)} (keyboard must be in pairing mode)...")
    for frame in event_stream(c, timeout=PAIR_TIMEOUT_S):
        code, msg = _pair_event(frame, addr)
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


def cmd_devices(c, args) -> int:
    entries = c.list_devices()
    if args.json:
        import json
        print(json.dumps([{"address": proto.format_addr(e.addr), "name": e.name,
                           "kind": proto.cod_kind(e.cod), "connected": e.connected,
                           "slot": e.slot} for e in entries], indent=2))
        return 0
    if not entries:
        print("No paired devices. Use `bridgectl scan` then `bridgectl pair <address>`.")
    for e in entries:
        state = f"connected (slot {e.slot})" if e.connected else "not connected"
        print(f"{proto.format_addr(e.addr)}  {state:<21} {proto.cod_kind(e.cod):<14} "
              f"{e.name or '(no name)'}")
    return 0


def add_parsers(sub) -> None:
    ps = sub.add_parser("scan", help="find Bluetooth keyboards/mice in pairing mode")
    ps.add_argument("--seconds", type=int, default=10, help="1..60 (default 10)")
    ps.set_defaults(fn=cmd_scan)
    pp = sub.add_parser("pair", help="pair and connect (shows any passkey to type)")
    pp.add_argument("address", help="AA:BB:CC:DD:EE:FF from `scan`")
    pp.set_defaults(fn=cmd_pair)
    pf = sub.add_parser("forget", help="remove a paired device")
    pf.add_argument("address", nargs="?")
    pf.add_argument("--all", action="store_true", help="forget every device")
    pf.set_defaults(fn=cmd_forget)
    sub.add_parser("devices", help="paired devices and their state").set_defaults(fn=cmd_devices)
