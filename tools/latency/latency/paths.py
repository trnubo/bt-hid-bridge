"""The three paths of LATENCY.md: how to find each one's input devices and
what to tell the user when switching to it."""
from __future__ import annotations

from dataclasses import dataclass

from . import inputdev

BRIDGE_VID, BRIDGE_PID = 0x2E8A, 0xFF01


@dataclass
class Path:
    code: str
    title: str
    switch_to: str  # instructions shown before a block on this path


PATHS = {
    "W": Path("W", "wired", "Set the K10's mode switch to Cable and plug its USB cable into this PC."),
    "D": Path("D", "direct Bluetooth", "Set the K10 to Bluetooth, host slot 1 (Fn+1, paired to this PC); "
                                       "unplug its USB cable."),
    "B": Path("B", "bridge", "Set the K10 to Bluetooth, host slot 2 (Fn+2, paired to the bridge); "
                             "unplug its USB cable. The bridge must be plugged into this PC."),
}


def find_nodes(code: str, devs: list, kbd_name: str = "K10",
               bridge: tuple = (BRIDGE_VID, BRIDGE_PID)) -> list:
    """Event nodes carrying the test key on path `code`."""
    if code == "W":
        sel = inputdev.select_devices(devs, name=kbd_name, bus=inputdev.BUS_USB)
    elif code == "D":
        sel = inputdev.select_devices(devs, name=kbd_name, bus=inputdev.BUS_BLUETOOTH)
    elif code == "B":
        sel = inputdev.select_devices(devs, bus=inputdev.BUS_USB, vid=bridge[0], pid=bridge[1])
    else:
        raise ValueError(f"unknown path {code!r} (W, D or B)")
    return [d.node for d in sel]
