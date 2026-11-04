"""Keyboard usage names (HID Usage Tables, page 0x07) for `bridgectl inject`."""
from __future__ import annotations

MODIFIERS = {"lctrl": 0x01, "lshift": 0x02, "lalt": 0x04, "lgui": 0x08,
             "rctrl": 0x10, "rshift": 0x20, "ralt": 0x40, "rgui": 0x80}

KEYS = {
    **{chr(ord("a") + i): 0x04 + i for i in range(26)},
    **{str(i): 0x1E + (i - 1) for i in range(1, 10)}, "0": 0x27,
    "enter": 0x28, "esc": 0x29, "backspace": 0x2A, "tab": 0x2B, "space": 0x2C,
    "minus": 0x2D, "equal": 0x2E, "capslock": 0x39,
    **{f"f{i}": 0x3A + (i - 1) for i in range(1, 13)},
    **{f"f{i}": 0x68 + (i - 13) for i in range(13, 25)},
    "printscreen": 0x46, "scrolllock": 0x47, "pause": 0x48, "insert": 0x49,
    "home": 0x4A, "pageup": 0x4B, "delete": 0x4C, "end": 0x4D, "pagedown": 0x4E,
    "right": 0x4F, "left": 0x50, "down": 0x51, "up": 0x52, "numlock": 0x53,
    "int1": 0x87, "lang1": 0x90,
}

CONSUMER = {"volup": 0xE9, "voldown": 0xEA, "mute": 0xE2, "playpause": 0xCD,
            "next": 0xB5, "prev": 0xB6, "stop": 0xB7}


def _number(name: str) -> int | None:
    try:
        return int(name, 0)
    except ValueError:
        return None


def key_usage(name: str) -> int:
    n = _number(name)
    if n is not None:
        return n
    try:
        return KEYS[name.lower()]
    except KeyError:
        raise ValueError(f"unknown key {name!r} (use a name like 'a', 'f13' or a number)")


def modifier_mask(names: str) -> int:
    """'lshift+lctrl' or '0x03' -> bit mask."""
    if not names:
        return 0
    n = _number(names)
    if n is not None:
        return n
    mask = 0
    for part in names.lower().split("+"):
        if part not in MODIFIERS:
            raise ValueError(f"unknown modifier {part!r} ({', '.join(MODIFIERS)})")
        mask |= MODIFIERS[part]
    return mask


def consumer_usage(name: str) -> int:
    n = _number(name)
    if n is not None:
        return n
    try:
        return CONSUMER[name.lower()]
    except KeyError:
        raise ValueError(f"unknown consumer key {name!r} ({', '.join(CONSUMER)})")
