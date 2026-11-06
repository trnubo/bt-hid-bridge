"""Selftest logic against a small Python model of the bridge pipeline."""
from collections import deque

from bridgectl import proto
from bridgectl.client import Client
from bridgectl.proto import Frame
from bridgectl.selftest import Selftest


class FakeBridge:
    """Config transport plus hidraw readers for interfaces 0 and 1."""

    def __init__(self, release_on_disconnect=True):
        self.release_on_disconnect = release_on_disconnect
        self.out = deque()
        self.iface = {0: deque(), 1: deque()}
        self.slots = {}
        self.force_6kro = 0
        self.leds = 0
        self.sent = {0: bytes(8), 1: bytes([1]) + bytes(17)}
        self.dropped = 0

    # pipeline model ---------------------------------------------------------
    def _merged(self):
        mods, keys = 0, set()
        for s in self.slots.values():
            mods |= s["mods"]
            keys |= s["keys"]
        return mods, keys

    def _route(self):
        mods, keys = self._merged()
        boot = bool(self.force_6kro)
        k = sorted(keys)
        boot_rep = bytes([mods, 0] + ([1] * 6 if len(k) > 6 else k + [0] * (6 - len(k))))
        bitmap = bytearray(16)
        for key in keys:
            bitmap[key >> 3] |= 1 << (key & 7)
        nkro_rep = bytes([1, mods]) + bytes(bitmap)
        want = {0: boot_rep if boot else bytes(8),
                1: nkro_rep if not boot else bytes([1]) + bytes(17)}
        for i in (0, 1):
            if want[i] != self.sent[i]:
                self.iface[i].append(want[i])
                self.sent[i] = want[i]

    def _inject(self, p):
        op = p[0]
        if op == proto.INJECT_CONNECT:
            slot = next(i for i in range(4) if i not in self.slots)
            self.slots[slot] = {"mods": 0, "keys": set(), "leds": self.leds}
            return bytes([slot])
        slot = p[1]
        if op == proto.INJECT_GET:
            s = self.slots.get(slot)
            return bytes([1 if s else 0, s["leds"] if s else 0])
        if op == proto.INJECT_KEYBOARD:
            self.slots[slot].update(mods=p[2], keys=set(p[3:]))
        elif op == proto.INJECT_DISCONNECT:
            if self.release_on_disconnect:
                del self.slots[slot]
            else:  # the slot frees up, but its keys stay in the merge
                self.slots[slot + 100] = self.slots.pop(slot)
        elif op == proto.INJECT_CONSUMER:
            self.iface[1].append(bytes([2]) + p[2:4])
        elif op == proto.INJECT_MOUSE:
            self.iface[1].append(bytes([3]) + p[2:7] + bytes(2))
        self._route()
        return b""

    def _reply(self, req):
        if req.cmd == proto.CMD_GET_INFO:
            return (bytes([2, 0, 2, 0]) + (3).to_bytes(2, "little") + bytes(20) +
                    b"pico2_w".ljust(16, b"\0") + bytes(10))
        if req.cmd == proto.CMD_GET_STATUS:
            words = [0] * 12
            words[3] = self.dropped
            return (bytes([0x01, 1, 1, self.leds, 6, 0]) +
                    b"".join(w.to_bytes(4, "little") for w in words) +
                    bytes([len(self.slots), 2, 0]))
        if req.cmd == proto.CMD_SET_SETTING:
            self.force_6kro = req.payload[2]
            self._route()
            return req.payload
        if req.cmd == proto.CMD_INJECT:
            return self._inject(req.payload)
        raise AssertionError(f"unexpected cmd {req.cmd}")

    # config transport ------------------------------------------------------
    def write(self, data):
        req = Frame.decode(data)
        self.out.append(Frame(proto.TYPE_RESPONSE, req.cmd, req.seq, 0,
                              self._reply(req)).encode())

    def read(self, timeout_ms):
        return self.out.popleft() if self.out else None

    # hidraw readers --------------------------------------------------------
    def reader(self, i):
        bridge = self

        class Reader:
            def read(self, timeout_ms):
                return bridge.iface[i].popleft() if bridge.iface[i] else None

            def write(self, data):
                assert i == 0 and data[0] == 0
                bridge.leds = data[1]
                for s in bridge.slots.values():
                    s["leds"] = data[1]

        return Reader()


def run_selftest(bridge):
    lines = []
    ok = Selftest(Client(bridge), {0: bridge.reader(0), 1: bridge.reader(1)},
                  out=lines.append, timeout=0.05).run()
    return ok, lines


def test_all_cases_pass_on_a_correct_pipeline():
    bridge = FakeBridge()
    ok, lines = run_selftest(bridge)
    assert ok, lines
    assert lines[-1] == f"{len(Selftest.CASES)}/{len(Selftest.CASES)} passed"
    assert bridge.slots == {} and bridge.force_6kro == 0


def test_stuck_key_bug_is_caught():
    ok, lines = run_selftest(FakeBridge(release_on_disconnect=False))
    assert not ok
    assert any(line.startswith("FAIL  disconnect_releases_held_key") for line in lines)


def test_refuses_firmware_without_inject():
    bridge = FakeBridge()
    reply = bridge._reply

    def no_inject(req):
        data = reply(req)
        if req.cmd == proto.CMD_GET_INFO:
            data = data[:4] + (1).to_bytes(2, "little") + data[6:]
        return data

    bridge._reply = no_inject
    try:
        run_selftest(bridge)
    except Exception as e:
        assert "Debug build" in str(e)
    else:
        raise AssertionError("expected a failure")
