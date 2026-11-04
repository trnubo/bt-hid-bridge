"""bridgectl: command-line control of the BT HID bridge over its config interface."""
from __future__ import annotations

import argparse
import json
import signal
import sys

from . import proto
from .client import Client, DeviceError, TimeoutError_

PROTOCOLS = {0: "boot", 1: "report"}
LED_NAMES = ["num", "caps", "scroll", "compose", "kana"]


def _out(args, text: str, data) -> None:
    print(json.dumps(data, indent=2) if args.json else text)


def cmd_info(c: Client, args) -> int:
    i = c.get_info()
    v = ".".join(map(str, i.fw_version))
    data = {"protocol": i.protocol_version, "firmware": v, "git": i.git,
            "board": i.board, "build_flags": i.flag_names}
    _out(args, f"firmware  {v} ({i.git})\nboard     {i.board}\n"
               f"protocol  {i.protocol_version}\nbuild     {', '.join(i.flag_names) or '-'}",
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
             f"uptime    {st.counters['uptime_s']} s"]
    for k in proto.STATUS_WORDS[1:8]:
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


def cmd_reboot(c: Client, args) -> int:
    c.reboot(bootsel=args.command == "bootsel")
    print("rebooting" + (" into BOOTSEL" if args.command == "bootsel" else ""))
    return 0


def cmd_logs(c: Client, args) -> int:
    if args.level:
        c.set_setting("log_level", proto.LOG_LEVELS.index(args.level))
    c.subscribe_logs(True)
    asm = proto.LogAssembler()
    # A SIGINT that lands inside hidapi's blocking read surfaces as
    # OSError("read error") before Python's handler runs. Where possible, keep
    # SIGINT blocked and poll for it between short reads instead.
    sigmask = hasattr(signal, "pthread_sigmask")
    if sigmask:
        signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGINT})
    try:
        while True:
            if sigmask and signal.SIGINT in signal.sigpending():
                signal.sigwait({signal.SIGINT})  # consume it
                break
            frame = c.next_event(timeout=0.2)
            if frame is None or frame.cmd != proto.EVT_LOG:
                continue
            lost_before = asm.lost
            done = asm.feed(frame)
            if asm.lost != lost_before:
                print(f"[{asm.lost - lost_before} log events lost]", flush=True)
            if done:
                print(done[1], flush=True)
    except KeyboardInterrupt:
        pass
    finally:
        if sigmask:
            signal.pthread_sigmask(signal.SIG_UNBLOCK, {signal.SIGINT})
    # The subscription is device-wide: this also stops other `logs` clients.
    try:
        c.subscribe_logs(False)
    except (DeviceError, TimeoutError_, OSError):
        pass
    return 0


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(prog="bridgectl", description=__doc__)
    p.add_argument("--serial", help="USB serial number, when several bridges are attached")
    p.add_argument("--json", action="store_true", help="machine-readable output")
    sub = p.add_subparsers(dest="command", required=True)
    sub.add_parser("info", help="firmware version, board, protocol").set_defaults(fn=cmd_info)
    sub.add_parser("status", help="USB state, LEDs, counters").set_defaults(fn=cmd_status)
    sub.add_parser("settings", help="list settings").set_defaults(fn=cmd_settings)
    ps = sub.add_parser("set", help="change a setting (RAM only until M3)")
    ps.add_argument("name", choices=list(proto.SETTINGS_BY_NAME))
    ps.add_argument("value", help="number, on/off, or a log level name")
    ps.set_defaults(fn=cmd_set)
    pl = sub.add_parser("logs", help="stream log lines (Ctrl-C to stop)")
    pl.add_argument("--level", choices=proto.LOG_LEVELS[:4], help="also set log_level")
    pl.set_defaults(fn=cmd_logs)
    sub.add_parser("reboot", help="restart the firmware").set_defaults(fn=cmd_reboot)
    sub.add_parser("bootsel", help="restart into the UF2 bootloader").set_defaults(fn=cmd_reboot)
    return p


def main(argv=None, transport=None) -> int:
    args = build_parser().parse_args(argv)
    try:
        if transport is None:
            from .transport import HidTransport
            transport = HidTransport(serial=args.serial)
        return args.fn(Client(transport), args)
    except (DeviceError, TimeoutError_, proto.DecodeError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    except Exception as e:  # transport errors, missing hidapi
        if type(e).__name__ in ("TransportError", "ModuleNotFoundError"):
            print(f"error: {e}", file=sys.stderr)
            return 2
        raise
