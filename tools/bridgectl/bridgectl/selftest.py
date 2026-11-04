"""`bridgectl selftest`: drive the keyboard pipeline with INJECT and check the
HID reports the host actually receives on interfaces 0 and 1 (via hidraw).

The injected input is real. `bridgectl selftest` holds an exclusive evdev grab
on the bridge's input devices while this runs (evdev_grab.py), so none of it
reaches the desktop; hidraw still sees every report.
"""
from __future__ import annotations

import time

from . import proto

F13 = 0x68
LSHIFT = 0x02
CONSUMER_NOOP = 0x0001


def nkro(mods=0, keys=()) -> bytes:
    bitmap = bytearray(16)
    for k in keys:
        bitmap[k >> 3] |= 1 << (k & 7)
    return bytes([1, mods]) + bytes(bitmap)


def boot(mods=0, keys=()) -> bytes:
    keys = list(keys)
    if len(keys) > 6:
        keys = [1] * 6
    return bytes([mods, 0] + keys + [0] * (6 - len(keys)))


def consumer(usage=0) -> bytes:
    return bytes([2]) + usage.to_bytes(2, "little")


def mouse(buttons=0, dx=0, dy=0) -> bytes:
    return (bytes([3, buttons]) + dx.to_bytes(2, "little", signed=True) +
            dy.to_bytes(2, "little", signed=True) + bytes(2))


class Failure(AssertionError):
    pass


class Selftest:
    def __init__(self, client, readers: dict, out=print, timeout: float = 0.5):
        self.c = client
        self.r = readers  # {0: reader, 1: reader}: read(timeout_ms), write(bytes)
        self.out = out
        self.timeout = timeout
        self.slots: list = []

    # -- helpers -----------------------------------------------------------
    def flush(self):
        for reader in self.r.values():
            while reader.read(20) is not None:
                pass

    def expect(self, iface: int, want: bytes):
        seen = []
        deadline = time.monotonic() + self.timeout
        while time.monotonic() < deadline:
            data = self.r[iface].read(50)
            if data is None:
                continue
            if data == want:
                return
            seen.append(data.hex(" "))
        raise Failure(f"interface {iface}: expected {want.hex(' ')}, got {seen or 'nothing'}")

    def expect_silent(self, iface: int, window: float = 0.15):
        deadline = time.monotonic() + window
        while time.monotonic() < deadline:
            data = self.r[iface].read(20)
            if data is not None:
                raise Failure(f"interface {iface}: unexpected report {data.hex(' ')}")

    def connect(self) -> int:
        slot = self.c.inject_connect()
        self.slots.append(slot)
        return slot

    def disconnect(self, slot: int):
        self.c.inject(proto.inject_disconnect(slot))
        self.slots.remove(slot)

    def keys(self, slot: int, mods: int = 0, keys=()):
        self.c.inject(proto.inject_keyboard(slot, mods, keys))

    # -- cases ---------------------------------------------------------------
    def case_nkro_key_and_modifier(self):
        s = self.connect()
        self.keys(s, LSHIFT, [F13])
        self.expect(1, nkro(LSHIFT, [F13]))
        self.keys(s)
        self.expect(1, nkro())
        self.expect_silent(0)

    def case_nkro_many_keys(self):
        s = self.connect()
        many = list(range(F13, F13 + 10))
        self.keys(s, 0, many)
        self.expect(1, nkro(0, many))
        self.keys(s)
        self.expect(1, nkro())

    def case_merge_two_devices(self):
        a, b = self.connect(), self.connect()
        self.keys(a, 0, [F13])
        self.expect(1, nkro(0, [F13]))
        self.keys(b, 0, [F13 + 1])
        self.expect(1, nkro(0, [F13, F13 + 1]))
        self.keys(a)
        self.expect(1, nkro(0, [F13 + 1]))
        self.keys(b)
        self.expect(1, nkro())

    def case_disconnect_releases_held_key(self):
        s = self.connect()
        self.keys(s, 0, [F13 + 2])
        self.expect(1, nkro(0, [F13 + 2]))
        self.disconnect(s)
        self.expect(1, nkro())

    def case_force_6kro_routes_to_interface_0(self):
        self.c.set_setting("force_6kro", 1)
        try:
            s = self.connect()
            self.keys(s, 0, [F13])
            self.expect(0, boot(0, [F13]))
            seven = list(range(F13, F13 + 7))
            self.keys(s, 0, seven)
            self.expect(0, boot(0, seven))  # ErrorRollOver
            self.keys(s)
            self.expect(0, boot())
            self.expect_silent(1)
        finally:
            self.c.set_setting("force_6kro", 0)

    def case_consumer(self):
        s = self.connect()
        self.c.inject(proto.inject_consumer(s, CONSUMER_NOOP))
        self.expect(1, consumer(CONSUMER_NOOP))
        self.c.inject(proto.inject_consumer(s, 0))
        self.expect(1, consumer(0))

    def case_mouse_motion(self):
        s = self.connect()
        self.c.inject(proto.inject_mouse(s, 0, 3, -2))
        self.expect(1, mouse(0, 3, -2))
        self.c.inject(proto.inject_mouse(s, 0, -3, 2))
        self.expect(1, mouse(0, -3, 2))

    def case_led_fan_out_and_push_on_connect(self):
        before = self.c.get_status().leds
        a = self.connect()
        try:
            want = before ^ 0x04  # flip Scroll Lock only
            self.r[0].write(bytes([0, want]))
            time.sleep(0.05)
            assert_eq(self.c.inject_get(a), ("virtual", want), "fan-out to slot")
            b = self.connect()
            assert_eq(self.c.inject_get(b), ("virtual", want), "push on connect")
        finally:
            self.r[0].write(bytes([0, before]))

    CASES = [
        "nkro_key_and_modifier", "nkro_many_keys", "merge_two_devices",
        "disconnect_releases_held_key", "force_6kro_routes_to_interface_0",
        "consumer", "mouse_motion", "led_fan_out_and_push_on_connect",
    ]

    # -- driver --------------------------------------------------------------
    def preflight(self):
        info = self.c.get_info()
        if "inject" not in info.flag_names:
            raise Failure("firmware has no INJECT: flash a Debug build "
                          "(or -DBRIDGE_ENABLE_INJECT=ON)")
        st = self.c.get_status()
        if not st.flags & proto.STATUS_MOUNTED or st.flags & proto.STATUS_SUSPENDED:
            raise Failure("bridge is not mounted and awake")
        for slot in range(8):  # leftovers from an interrupted run
            try:
                if self.c.inject_get(slot)[0] == "virtual":
                    self.c.inject(proto.inject_disconnect(slot))
            except Exception:
                break
        self.c.set_setting("force_6kro", 0)

    def cleanup(self):
        for slot in list(self.slots):
            self.disconnect(slot)

    def run(self) -> bool:
        self.preflight()
        dropped = self.c.get_status().counters["reports_dropped"]
        failed = 0
        for name in self.CASES:
            self.flush()
            try:
                getattr(self, "case_" + name)()
                self.out(f"PASS  {name}")
            except Failure as e:
                failed += 1
                self.out(f"FAIL  {name}: {e}")
            finally:
                self.cleanup()
        counters = self.c.get_status().counters
        if counters["reports_dropped"] != dropped:
            failed += 1
            self.out(f"FAIL  reports_dropped rose to {counters['reports_dropped']}")
        self.out(f"{len(self.CASES) - failed}/{len(self.CASES)} passed")
        return failed == 0


def assert_eq(got, want, what):
    if got != want:
        raise Failure(f"{what}: expected {want}, got {got}")
