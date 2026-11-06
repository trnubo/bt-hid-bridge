"""bridgectl: command-line control of the BT HID bridge over its config interface."""
from __future__ import annotations

import argparse
import json
import sys

from . import bt_cmds, keys, proto, stats_cmds
from .client import Client, DeviceError, TimeoutError_
from .events import event_stream

PROTOCOLS = {0: "boot", 1: "report"}
LED_NAMES = ["num", "caps", "scroll", "compose", "kana"]


def _out(args, text: str, data) -> None:
    print(json.dumps(data, indent=2) if args.json else text)


def cmd_info(c: Client, args) -> int:
    i = c.get_info()
    v = ".".join(map(str, i.fw_version))
    bts = ".".join(map(str, i.btstack))
    cyw = ".".join(map(str, i.cyw43))
    ctrl = (f"controller rev 0x{i.ctrl_hci_revision:04x} lmp 0x{i.ctrl_lmp_subversion:04x}"
            if i.ctrl_hci_revision or i.ctrl_lmp_subversion else "controller unknown")
    data = {"protocol": i.protocol_version, "firmware": v, "git": i.git,
            "board": i.board, "build_flags": i.flag_names, "btstack": bts, "cyw43": cyw,
            "controller_hci_revision": i.ctrl_hci_revision,
            "controller_lmp_subversion": i.ctrl_lmp_subversion}
    _out(args, f"firmware  {v} ({i.git})\nboard     {i.board}\n"
               f"protocol  {i.protocol_version}\nbuild     {', '.join(i.flag_names) or '-'}\n"
               f"bt stack  BTstack {bts}, cyw43 {cyw}, {ctrl}",
         data)
    if i.protocol_version != proto.PROTOCOL_VERSION:
        print(f"warning: device speaks protocol {i.protocol_version}, "
              f"bridgectl {proto.PROTOCOL_VERSION}", file=sys.stderr)
    return 0


def _flags(st: proto.Status) -> dict:
    return {"mounted": bool(st.flags & proto.STATUS_MOUNTED),
            "suspended": bool(st.flags & proto.STATUS_SUSPENDED),
            "wakeup_enabled": bool(st.flags & proto.STATUS_WAKEUP_ENABLED),
            "log_subscribed": bool(st.flags & proto.STATUS_LOG_SUBSCRIBED)}


def cmd_status(c: Client, args) -> int:
    st = c.get_status()
    flags = _flags(st)
    leds = [n for b, n in enumerate(LED_NAMES) if st.leds & (1 << b)]
    data = {**flags,
            "bluetooth": proto.BT_STATES[st.counters["bt_state"]] if st.counters["bt_state"] < 4 else None,
            "pairing": proto.PAIRING_STATES[st.counters["pairing_state"]]
            if st.counters["pairing_state"] < 3 else None,
            "protocol_if0": PROTOCOLS.get(st.protocol_if0, st.protocol_if0),
            "protocol_if1": PROTOCOLS.get(st.protocol_if1, st.protocol_if1),
            "leds": leds, "reset_reason": st.reset_reason_name, **st.counters}
    lines = [f"usb       {'mounted' if flags['mounted'] else 'not mounted'}"
             f"{', suspended' if flags['suspended'] else ''}"
             f", remote wakeup {'enabled' if flags['wakeup_enabled'] else 'disabled'} by host",
             f"protocol  if0 {data['protocol_if0']}, if1 {data['protocol_if1']}",
             f"leds      {', '.join(leds) or '-'}",
             f"reset     {st.reset_reason_name} (chip 0x{st.counters['reset_chip_raw']:08x},"
             f" wd 0x{st.counters['reset_wd_raw']:x})",
             f"uptime    {st.counters['uptime_s']} s",
             f"bluetooth {proto.BT_STATES[st.counters['bt_state']] if st.counters['bt_state'] < 4 else '?'}"
             f", {proto.PAIRING_STATES[st.counters['pairing_state']] if st.counters['pairing_state'] < 3 else '?'}"]
    for k in proto.STATUS_WORDS[1:8] + ["wakeups", "boot_protocol_sets", "devices"]:
        lines.append(f"{k:<17} {st.counters[k]}")
    _out(args, "\n".join(lines), data)
    return 0


def cmd_settings(c: Client, args) -> int:
    s = c.get_settings()
    _out(args, "\n".join(f"{k:<24} {v}" for k, v in s.items()), s)
    return 0


def _parse_value(name: str, raw: str) -> int:
    if name == "log_level" and raw in proto.LOG_LEVELS:
        return proto.LOG_LEVELS.index(raw)
    if raw.lower() in ("on", "true"):
        return 1
    if raw.lower() in ("off", "false"):
        return 0
    return int(raw, 0)


def cmd_set(c: Client, args) -> int:
    value = c.set_setting(args.name, _parse_value(args.name, args.value))
    print(f"{args.name} = {value}")
    return 0


def _ask_for_button(cmd: int, timeout_s: int) -> None:
    print(f"Press the BOOTSEL button on the bridge to confirm (within {timeout_s} s)...",
          flush=True)


def cmd_factory_reset(c: Client, args) -> int:
    c.factory_reset()
    print("Factory reset: every device forgotten, settings back to defaults; rebooting.")
    return 0


def cmd_reboot(c: Client, args) -> int:
    c.reboot(bootsel=args.command == "bootsel")
    print("rebooting" + (" into BOOTSEL" if args.command == "bootsel" else ""))
    return 0


def cmd_logs(c: Client, args) -> int:
    if args.level:
        c.set_setting("log_level", proto.LOG_LEVELS.index(args.level))
    c.subscribe_logs(True)
    asm = proto.LogAssembler()
    try:
        for frame in event_stream(c):
            lost_before = asm.lost
            done = asm.feed(frame)
            if asm.lost != lost_before:
                print(f"[{asm.lost - lost_before} log events lost]", flush=True)
            if done:
                print(done[1], flush=True)
    except Exception as e:
        if type(e).__name__ != "TransportError":
            raise
        print(f"[{e}]", flush=True)  # e.g. the bridge rebooted: not an error
        return 0
    # The subscription is device-wide, so leave it on: turning it off would
    # also stop the web page or another `logs` running alongside. The bridge
    # clears it on USB reset, and unread log events cost nothing.
    return 0


def cmd_inject(c: Client, args) -> int:
    op = args.op
    if op == "connect":
        print(c.inject_connect())
    elif op == "get":
        kind, leds = c.inject_get(args.slot)
        print(f"slot {args.slot}: {kind}, leds 0x{leds:02x}")
    elif op == "key":
        c.inject(proto.inject_keyboard(args.slot, keys.modifier_mask(args.mods),
                                       [keys.key_usage(k) for k in args.keys]))
    elif op == "consumer":
        c.inject(proto.inject_consumer(args.slot, keys.consumer_usage(args.usage)))
    elif op == "mouse":
        c.inject(proto.inject_mouse(args.slot, args.buttons, args.dx, args.dy,
                                    args.wheel, args.pan))
    elif op == "disconnect":
        c.inject(proto.inject_disconnect(args.slot))
    elif op == "schedule":
        c.inject(proto.inject_schedule(args.slot, args.delay, keys.modifier_mask(args.mods),
                                       keys.key_usage(args.key)))
        print(f"slot {args.slot} will press {args.key} in {args.delay} s")
    return 0


def cmd_selftest(c: Client, args) -> int:
    from .evdev_grab import Grab, GrabError, find_event_nodes
    from .selftest import Failure, Selftest
    from .transport import PID, VID, open_keyboard_readers

    readers = open_keyboard_readers(args.serial)
    try:
        # Keep the injected input away from the desktop for the whole run.
        with Grab(find_event_nodes(VID, PID, args.serial)):
            return 0 if Selftest(c, readers).run() else 1
    except (Failure, GrabError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1


def _add_inject_parser(sub) -> None:
    pi = sub.add_parser("inject", help="virtual devices (debug firmware only)")
    ops = pi.add_subparsers(dest="op", required=True)
    ops.add_parser("connect", help="create a virtual device; prints its slot")
    for name, help_text in (("get", "kind and LED state of a slot"),
                            ("disconnect", "remove a virtual device (releases its keys)")):
        ops.add_parser(name, help=help_text).add_argument("slot", type=int)
    pk = ops.add_parser("key", help="set the keys held (none = release all)")
    pk.add_argument("slot", type=int)
    pk.add_argument("keys", nargs="*", help="names (a, f13, enter) or usage numbers")
    pk.add_argument("--mods", default="", help="e.g. lshift+lctrl or 0x02")
    pc = ops.add_parser("consumer", help="media key (0 = release)")
    pc.add_argument("slot", type=int)
    pc.add_argument("usage", help=f"{', '.join(keys.CONSUMER)} or a number")
    pm = ops.add_parser("mouse", help="buttons and relative motion")
    pm.add_argument("slot", type=int)
    for opt in ("buttons", "dx", "dy", "wheel", "pan"):
        pm.add_argument(f"--{opt}", type=int, default=0)
    ps = ops.add_parser("schedule", help="press a key after a delay (wakeup tests)")
    ps.add_argument("slot", type=int)
    ps.add_argument("delay", type=int, help="seconds, 1..255")
    ps.add_argument("key")
    ps.add_argument("--mods", default="")
    pi.set_defaults(fn=cmd_inject)


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(prog="bridgectl", description=__doc__)
    p.add_argument("--serial", help="USB serial number, when several bridges are attached")
    p.add_argument("--json", action="store_true", help="machine-readable output")
    sub = p.add_subparsers(dest="command", required=True)
    sub.add_parser("info", help="firmware version, board, protocol").set_defaults(fn=cmd_info)
    sub.add_parser("status", help="USB state, LEDs, counters").set_defaults(fn=cmd_status)
    sub.add_parser("settings", help="list settings").set_defaults(fn=cmd_settings)
    ps = sub.add_parser("set", help="change a setting (saved to flash)")
    ps.add_argument("name", choices=list(proto.SETTINGS_BY_NAME))
    ps.add_argument("value", help="number, on/off, or a log level name")
    ps.set_defaults(fn=cmd_set)
    pl = sub.add_parser("logs", help="stream log lines (Ctrl-C to stop)")
    pl.add_argument("--level", choices=proto.LOG_LEVELS[:4], help="also set log_level")
    pl.set_defaults(fn=cmd_logs)
    sub.add_parser("reboot", help="restart the firmware").set_defaults(fn=cmd_reboot)
    sub.add_parser("bootsel", help="restart into the UF2 bootloader").set_defaults(fn=cmd_reboot)
    sub.add_parser("factory-reset", help="forget every device and reset all settings "
                   "(press the bridge's button to confirm)").set_defaults(fn=cmd_factory_reset)
    bt_cmds.add_parsers(sub)
    stats_cmds.add_parsers(sub)
    _add_inject_parser(sub)
    sub.add_parser("selftest", help="check the keyboard pipeline end to end (debug "
                   "firmware; input is grabbed so it never reaches the desktop)"
                   ).set_defaults(fn=cmd_selftest)
    return p


def main(argv=None, transport=None) -> int:
    args = build_parser().parse_args(argv)
    try:
        if transport is None:
            from .transport import HidTransport
            transport = HidTransport(serial=args.serial)
        c = Client(transport)
        c.on_presence = _ask_for_button
        return args.fn(c, args)
    except (DeviceError, TimeoutError_, proto.DecodeError, ValueError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    except Exception as e:  # transport errors, missing hidapi
        if type(e).__name__ in ("TransportError", "ModuleNotFoundError"):
            print(f"error: {e}", file=sys.stderr)
            return 2
        raise
