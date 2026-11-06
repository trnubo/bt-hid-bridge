"""CLI commands against a fake device that speaks the protocol."""
import json
from collections import deque

import pytest

from bridgectl import proto
from bridgectl.cli import main
from bridgectl.client import Client, DeviceError, TimeoutError_
from bridgectl.proto import Frame

SETTING_LIMITS = {1: (1, 0, 1), 2: (2, 500, 32000), 3: (2, 500, 32000), 4: (1, 0, 4),
                  5: (1, 0, 4), 6: (1, 0, 1)}


class FakeDevice:
    """Minimal firmware model: replies to requests, emits log events."""

    def __init__(self):
        self.settings = {1: 0, 2: 2000, 3: 2000, 4: 1, 5: 0, 6: 1}
        self.subscribed = False
        self.battery = {}  # addr -> (level, age lo, age hi)
        self.security = {}  # addr -> (security, key size, magic mouse)
        self.rebooted = None
        self.out = deque()
        self.event_seq = 0
        self.silent = False
        self.log_script = []  # (text, more, skip_seq) events emitted on subscribe
        self.injected = []
        self.scan_results = []
        self.bonds = []
        self.forgotten = []
        self.pair_script = lambda addr: []
        self.pair_requests = []
        self.pending_events = []
        self.dropped = 0
        self.stats_resets = 0
        self.slot_reports = [(2, 100), (3, 50), (0, 0), (0, 0)]
        self.presence = None  # None: answered at once; "press" or "deny" (M10)

    def _event(self, payload, skip=0):
        self.event_seq = (self.event_seq + skip) & 0xFF
        self.out.append(Frame(proto.TYPE_EVENT, proto.EVT_LOG, self.event_seq, 0,
                              payload).encode())
        self.event_seq = (self.event_seq + 1) & 0xFF

    def _settings_payload(self, ids):
        return b"".join(bytes([i, SETTING_LIMITS[i][0]]) +
                        self.settings[i].to_bytes(SETTING_LIMITS[i][0], "little") for i in ids)

    def _handle(self, req):
        if req.cmd == proto.CMD_GET_INFO:
            return 0, (bytes([1, 0, 1, 0]) + (5).to_bytes(2, "little") +
                       b"abc123".ljust(20, b"\0") + b"pico2_w".ljust(16, b"\0") +
                       bytes([1, 6, 2, 1, 1, 0]) + (0x1234).to_bytes(2, "little") +
                       (0x2257).to_bytes(2, "little"))
        if req.cmd == proto.CMD_GET_STATUS:
            words = list(range(1, 13))
            words[3] = self.dropped
            return 0, (bytes([0x0D, 0, 1, 0x02, 6, 0]) +
                       b"".join(n.to_bytes(4, "little") for n in words) + bytes([2, 2, 0]))
        if req.cmd == proto.CMD_GET_STATS:
            if bytes(req.payload) == b"\x01":
                self.stats_resets += 1
            body = (10000).to_bytes(4, "little") + (200000).to_bytes(4, "little")
            body += (1500).to_bytes(4, "little") + (7).to_bytes(4, "little") + bytes([1, 12, 4])
            body += (0).to_bytes(4, "little")  # rate_limited
            body += b"".join(bytes([k]) + r.to_bytes(4, "little") for k, r in self.slot_reports)
            return 0, body
        if req.cmd == proto.CMD_SCAN_START:
            for r in self.scan_results:
                self._evt(proto.EVT_SCAN_RESULT, r)
            self._evt(proto.EVT_DEVICE_STATE, bytes(6) + bytes([7, 0, 255]))
            return 0, b""
        if req.cmd == proto.CMD_PAIR:
            self.pair_requests.append(bytes(req.payload))
            addr = bytes(req.payload[:6])
            for evt, payload in self.pair_script(addr):
                self._evt(evt, payload)
            return 0, b""
        if req.cmd == proto.CMD_FORGET:
            self.forgotten.append(bytes(req.payload))
            return 0, b""
        if req.cmd == proto.CMD_LIST_DEVICES:
            i = req.payload[0]
            if i >= len(self.bonds):
                return 0, bytes([len(self.bonds), i])
            addr, name, connected = self.bonds[i][:3]
            atype, cls = self.bonds[i][3:] if len(self.bonds[i]) > 3 else (0, 0x2540)
            return 0, (bytes([len(self.bonds), i]) + addr + bytes([atype]) +
                       cls.to_bytes(3, "little") +
                       bytes([int(connected), 1 if connected else 255]) +
                       bytes(self.battery.get(addr, (255, 0xFF, 0xFF))) +
                       bytes(self.security.get(addr, (0, 0, 0))) + name.encode())
        if req.cmd == proto.CMD_INJECT:
            self.injected.append(bytes(req.payload))
            if req.payload[0] == proto.INJECT_CONNECT:
                return 0, bytes([3])
            if req.payload[0] == proto.INJECT_GET:
                return 0, bytes([1, 0x02])
            return 0, b""
        if req.cmd == proto.CMD_GET_SETTINGS:
            return 0, self._settings_payload(sorted(self.settings))
        if req.cmd == proto.CMD_SET_SETTING:
            sid, size = req.payload[0], req.payload[1]
            if sid not in SETTING_LIMITS:
                return 4, b""
            value = int.from_bytes(req.payload[2:2 + size], "little")
            _, lo, hi = SETTING_LIMITS[sid]
            if not lo <= value <= hi:
                return 3, b""
            self.settings[sid] = value
            return 0, self._settings_payload([sid])
        if req.cmd == proto.CMD_LOG_SUBSCRIBE:
            self.subscribed = bool(req.payload[0])
            return 0, b""
        if req.cmd in (proto.CMD_REBOOT, proto.CMD_REBOOT_BOOTSEL):
            self.rebooted = "bootsel" if req.cmd == proto.CMD_REBOOT_BOOTSEL else "normal"
            return 0, b""
        if req.cmd == proto.CMD_FACTORY_RESET:
            self.rebooted = "factory reset"
            return 0, b""
        return 1, b""

    def _evt(self, evt, payload):
        self.pending_events.append(Frame(proto.TYPE_EVENT, evt, self.event_seq, 0,
                                         payload).encode())
        self.event_seq = (self.event_seq + 1) & 0xFF

    def write(self, data):
        req = Frame.decode(data)
        if self.silent:
            return
        if self.presence and req.cmd in proto.PRESENCE_CMDS:
            self.out.append(Frame(proto.TYPE_EVENT, proto.EVT_PRESENCE_REQUIRED, self.event_seq, 0,
                                  bytes([req.cmd, 10])).encode())
            self.event_seq = (self.event_seq + 1) & 0xFF
            if self.presence == "deny":
                self.out.append(Frame(proto.TYPE_RESPONSE, req.cmd, req.seq, proto.ST_DENIED,
                                      b"").encode())
                return
        status, payload = self._handle(req)
        self.out.append(Frame(proto.TYPE_RESPONSE, req.cmd, req.seq, status, payload).encode())
        self.out.extend(self.pending_events)
        self.pending_events = []
        if req.cmd == proto.CMD_LOG_SUBSCRIBE and self.subscribed:
            for text, more, skip in self.log_script:
                self._event(proto.encode_log(1, more, text), skip)

    def read(self, timeout_ms):
        if self.out:
            return self.out.popleft()
        # Nothing left: end the session as Ctrl-C would (ends `logs`).
        raise KeyboardInterrupt


def run(dev, *argv):
    return main(list(argv), transport=dev)


def test_info(capsys):
    assert run(FakeDevice(), "info") == 0
    out = capsys.readouterr().out
    assert "0.1.0 (abc123)" in out and "pico2_w" in out and "debug, reset-iface" in out
    assert "BTstack 1.6.2, cyw43 1.1.0, controller rev 0x1234 lmp 0x2257" in out


def test_status_json(capsys):
    assert run(FakeDevice(), "--json", "status") == 0
    data = json.loads(capsys.readouterr().out)
    assert data["mounted"] and data["wakeup_enabled"] and data["log_subscribed"]
    assert not data["suspended"]
    assert data["protocol_if0"] == "boot" and data["protocol_if1"] == "report"
    assert data["leds"] == ["caps"] and data["reset_reason"] == "software"
    assert data["uptime_s"] == 1 and data["reset_wd_raw"] == 10
    assert data["wakeups"] == 11 and data["boot_protocol_sets"] == 12
    assert data["devices"] == 2
    assert data["bluetooth"] == "working" and data["pairing"] == "idle"


def test_settings_and_set(capsys):
    dev = FakeDevice()
    assert run(dev, "set", "force_6kro", "on") == 0
    assert run(dev, "set", "log_level", "debug") == 0
    assert run(dev, "set", "classic_supervision_ms", "0x5dc") == 0
    assert dev.settings == {1: 1, 2: 1500, 3: 2000, 4: 0, 5: 0, 6: 1}
    capsys.readouterr()
    assert run(dev, "--json", "settings") == 0
    assert json.loads(capsys.readouterr().out)["classic_supervision_ms"] == 1500


def test_set_out_of_range_reports_device_error(capsys):
    assert run(FakeDevice(), "set", "ble_supervision_ms", "100") == 1
    assert "bad value" in capsys.readouterr().err


@pytest.mark.parametrize("cmd,expect", [("reboot", "normal"), ("bootsel", "bootsel")])
def test_reboot(cmd, expect):
    dev = FakeDevice()
    assert run(dev, cmd) == 0
    assert dev.rebooted == expect


def test_logs_reassembles_and_reports_gaps(capsys):
    dev = FakeDevice()
    dev.log_script = [("1.000 I first ", True, 0), ("line", False, 0),
                      ("2.000 I after gap", False, 3)]
    assert run(dev, "logs") == 0
    out = capsys.readouterr().out.splitlines()
    assert out == ["1.000 I first line", "[3 log events lost]", "2.000 I after gap"]


def test_logs_ends_cleanly_when_bridge_reboots(capsys):
    class TransportError(RuntimeError):  # matched by name, like transport.TransportError
        pass

    dev = FakeDevice()
    dev.log_script = [("before reboot", False, 0)]
    fake_read = FakeDevice.read

    def read(timeout_ms):
        if dev.out:
            return fake_read(dev, timeout_ms)
        raise TransportError("bridge disconnected (read error)")

    dev.read = read
    assert run(dev, "logs") == 0
    out = capsys.readouterr().out.splitlines()
    assert out == ["before reboot", "[bridge disconnected (read error)]"]


@pytest.mark.skipif(not hasattr(__import__("signal"), "pthread_sigmask"),
                    reason="POSIX signal masks")
def test_logs_ctrl_c_during_read_ends_cleanly(capsys):
    """Ctrl-C while hidapi is blocked in read() must still end cleanly, leaving the
    device-wide subscription on for other clients (the web page).

    Models the kernel: an unblocked SIGINT interrupts read() and hidapi raises
    OSError("read error"); a blocked SIGINT just stays pending.
    """
    import os
    import signal

    dev = FakeDevice()
    dev.log_script = [("hello", False, 0)]
    fake_read = FakeDevice.read

    def read(timeout_ms):
        if dev.out:
            return fake_read(dev, timeout_ms)
        if signal.SIGINT not in signal.pthread_sigmask(signal.SIG_BLOCK, []):
            raise OSError("read error")  # interrupted
        os.kill(os.getpid(), signal.SIGINT)  # Ctrl-C arrives during the read
        return None  # read times out

    dev.read = read
    assert run(dev, "logs") == 0
    assert capsys.readouterr().out.splitlines() == ["hello"]
    assert dev.subscribed is True
    assert signal.SIGINT not in signal.pthread_sigmask(signal.SIG_BLOCK, [])


@pytest.mark.parametrize("argv,payload", [
    (["connect"], "01"),
    (["key", "3", "a", "f13", "--mods", "lshift+rctrl"], "02031204 68"),
    (["key", "3"], "020300"),
    (["key", "3", "0x87"], "02030087"),
    (["consumer", "3", "volup"], "0303e900"),
    (["mouse", "3", "--dx", "-300", "--dy", "5", "--buttons", "1"], "040301d4fe05000000"),
    (["disconnect", "3"], "0503"),
    (["get", "3"], "0603"),
    (["schedule", "3", "20", "f13"], "0703140068"),
])
def test_inject_commands(argv, payload, capsys):
    dev = FakeDevice()
    assert run(dev, "inject", *argv) == 0
    assert dev.injected == [bytes.fromhex(payload.replace(" ", ""))]


def test_inject_output(capsys):
    assert run(FakeDevice(), "inject", "connect") == 0
    assert capsys.readouterr().out.strip() == "3"
    assert run(FakeDevice(), "inject", "get", "3") == 0
    assert "virtual, leds 0x02" in capsys.readouterr().out


def test_inject_unknown_key_is_usage_error(capsys):
    assert run(FakeDevice(), "inject", "key", "0", "nosuchkey") == 1
    assert "unknown key" in capsys.readouterr().err


A = bytes.fromhex("dc2c26a1b2c3")
B = bytes.fromhex("f1e2d3c4b5a6")
C = bytes.fromhex("fa784f067e63")


def test_scan_prints_results(capsys):
    dev = FakeDevice()
    dev.scan_results = [A + bytes([0, 0x40, 0x25, 0, 0xC6]) + b"Keychron K2",
                        bytes(5) + b"\x01" + bytes([0, 0x80, 0x05, 0, 127]),
                        B + bytes([2, 0xC1, 0x03, 0, 0xBA]) + b"MX Keys"]
    assert run(dev, "scan", "--seconds", "3") == 0
    out = capsys.readouterr().out
    assert "DC:2C:26:A1:B2:C3   -58 dBm  BR/EDR keyboard       Keychron K2" in out
    assert "00:00:00:00:00:01     ? dBm  BR/EDR mouse          (no name)" in out
    assert "F1:E2:D3:C4:B5:A6   -70 dBm  BLE    keyboard       MX Keys" in out
    assert "3 found." in out


@pytest.mark.parametrize("script,code,expect", [
    (lambda a: [(proto.EVT_DEVICE_STATE, a + bytes([1, 0, 255])),
                (proto.EVT_PAIRING_PASSKEY, a + (42).to_bytes(4, "little")),
                (proto.EVT_DEVICE_STATE, a + bytes([2, 0, 255])),
                (proto.EVT_DEVICE_STATE, a + bytes([3, 0, 1]))],
     0, ["type  000042  then press Enter", "Paired.", "Connected (slot 1)"]),
    (lambda a: [(proto.EVT_PAIRING_PIN, a + b"0000"),
                (proto.EVT_DEVICE_STATE, a + bytes([5, 5, 255]))],
     1, ["type  0000  then press Enter", "failed (status 0x05)"]),
    (lambda a: [(proto.EVT_DEVICE_STATE, bytes(6) + bytes([5, 5, 255])),  # other device
                (proto.EVT_DEVICE_STATE, a + bytes([3, 0, 0]))],
     0, ["Connected (slot 0)"]),
])
def test_pair_flows(script, code, expect, capsys):
    dev = FakeDevice()
    dev.pair_script = script
    assert run(dev, "pair", "dc:2c:26:a1:b2:c3") == code
    out = capsys.readouterr().out
    for e in expect:
        assert e in out


def test_pair_ble_private_address_connects_under_identity(capsys):
    identity = bytes.fromhex("c0ffee000001")
    dev = FakeDevice()
    dev.pair_script = lambda a: [(proto.EVT_DEVICE_STATE, a + bytes([1, 0, 255])),
                                 (proto.EVT_DEVICE_STATE, a + bytes([2, 0, 255])),
                                 (proto.EVT_DEVICE_STATE, identity + bytes([3, 0, 2]))]
    assert run(dev, "pair", "f1:e2:d3:c4:b5:a6", "--type", "le-random") == 0
    assert "Connected (slot 2)" in capsys.readouterr().out
    assert dev.pair_requests == [B + bytes([2])]


def test_pair_without_type_sends_address_only():
    dev = FakeDevice()
    dev.pair_script = lambda a: [(proto.EVT_DEVICE_STATE, a + bytes([3, 0, 0]))]
    assert run(dev, "pair", "dc:2c:26:a1:b2:c3") == 0
    assert dev.pair_requests == [A]


def test_stats_and_bench(capsys):
    dev = FakeDevice()
    assert run(dev, "stats") == 0
    out = capsys.readouterr().out
    assert "busy 12%, longest pass 1500 us" in out and "one per 50 us" in out
    assert "slot 1        ble" in out
    assert run(dev, "--json", "stats", "--reset") == 0
    data = json.loads(capsys.readouterr().out)
    assert data["kbq_max"] == 1 and data["slots"][0] == {"kind": "classic", "reports": 100}
    assert dev.stats_resets == 1
    assert run(dev, "bench", "--seconds", "0") == 0
    assert "dropped       0" in capsys.readouterr().out
    dev.dropped = 3  # rises during the bench only if the fake changes it
    assert run(dev, "bench", "--seconds", "0") == 0


def test_pair_bad_address(capsys):
    assert run(FakeDevice(), "pair", "not-an-address") == 1
    assert "bad Bluetooth address" in capsys.readouterr().err


def test_forget_and_devices(capsys):
    dev = FakeDevice()
    dev.bonds = [(A, "Keychron K2", True), (bytes(6), "", False), (B, "MX Keys", 0x4F, 2, 0x3C1)]
    assert run(dev, "devices") == 0
    out = capsys.readouterr().out
    assert "DC:2C:26:A1:B2:C3  connected (slot 1)    BR/EDR keyboard       Keychron K2" in out
    assert "F1:E2:D3:C4:B5:A6  connected (slot 1)    BLE    keyboard       MX Keys" in out
    assert "00:00:00:00:00:00  not connected" in out
    assert "boot protocol\n" in out
    assert "report protocol (keyboard, media, leds)" in out
    assert "battery" not in out.split("Keychron K2")[1].split("\n")[1]  # unknown: no line
    assert run(dev, "forget", "DC:2C:26:A1:B2:C3") == 0
    assert run(dev, "forget", "--all") == 0
    assert dev.forgotten == [A, bytes([0xFF] * 6)]
    assert run(dev, "forget") == 2


def test_devices_battery(capsys):
    dev = FakeDevice()
    dev.bonds = [(A, "Magic Keyboard", 0x83), (B, "MX Keys", False, 2, 0x3C1)]
    dev.battery = {A: (51, 30, 0), B: (12, 0x20, 0x1C)}  # B: 7200 s ago, offline
    assert run(dev, "devices") == 0
    out = capsys.readouterr().out
    assert "battery 51%, charging" in out
    assert "battery 12%, LOW, reported 2 h ago" in out


def test_devices_security_and_magic_mouse(capsys):
    dev = FakeDevice()
    dev.bonds = [(A, "Magic Mouse", True), (B, "Old keyboard", False), (bytes(6), "?", False),
                 (C, "Dell", True, proto.ATYPE_LE_RANDOM, 0x3C2)]
    dev.security = {A: (proto.SEC_KNOWN, 16, 2 | proto.MM_REPORTS),
                    B: (proto.SEC_KNOWN | proto.SEC_LEGACY, 0, 0),
                    C: (proto.SEC_KNOWN, 16, 0)}
    assert run(dev, "devices") == 0
    out = capsys.readouterr().out
    assert ("pairing   Just Works, no Secure Connections: unauthenticated pairing (resists "
            "eavesdropping, not a man in the middle while pairing)") in out
    assert "link      128-bit E0 encryption: OK" in out
    assert "multitouch on, touch reports arriving" in out
    assert ("pairing   legacy PIN, legacy PIN pairing: weak pairing (can be cracked from a "
            "recording of the pairing)") in out
    assert "link      128-bit (required) E0 encryption: OK" in out  # not connected
    assert "pairing   unknown" in out
    assert "pairing   Just Works, LE legacy pairing: weak pairing" in out
    assert "link      128-bit AES-CCM encryption: strong" in out
    assert run(dev, "--json", "devices") == 0
    data = json.loads(capsys.readouterr().out)
    assert data[0]["security"] == {
        "pairing": "unauthenticated", "method": "Just Works", "scheme": "no Secure Connections",
        "secure_connections": False, "authenticated": False,
        "encryption": {"cipher": "E0", "bits": 128, "rating": "OK"}}
    assert data[0]["magic_mouse"] == "multitouch on, touch reports arriving"
    assert data[2]["security"] is None and data[2]["magic_mouse"] is None


def test_magic_mouse_states(capsys):
    dev = FakeDevice()
    dev.bonds = [(A, "Magic Mouse", True)]
    for mm, text in [(2, "multitouch on, no touch reports yet"), (3, "multitouch refused"),
                     (5, "multitouch off (settings)")]:
        dev.security = {A: (proto.SEC_KNOWN | proto.SEC_SC, 16, mm)}
        assert run(dev, "devices") == 0
        assert text in capsys.readouterr().out


def test_factory_reset_waits_for_the_button(capsys):
    dev = FakeDevice()
    dev.presence = "press"
    assert run(dev, "factory-reset") == 0
    out = capsys.readouterr().out
    assert "Press the BOOTSEL button" in out and "Factory reset" in out
    assert dev.rebooted == "factory reset"


def test_devices_empty(capsys):
    assert run(FakeDevice(), "devices") == 0
    assert "No paired devices" in capsys.readouterr().out


def test_events_during_request_are_kept():
    dev = FakeDevice()
    dev.out.append(Frame(proto.TYPE_EVENT, proto.EVT_LOG, 0, 0,
                         proto.encode_log(1, False, "x")).encode())
    c = Client(dev)
    assert c.get_settings()["log_level"] == 1
    assert len(c.events) == 1


def test_stale_response_skipped():
    dev = FakeDevice()
    dev.out.append(Frame(proto.TYPE_RESPONSE, proto.CMD_GET_INFO, 200, 0, b"").encode())
    assert Client(dev).get_settings()["force_6kro"] == 0


def test_timeout():
    dev = FakeDevice()
    dev.silent = True
    dev.read = lambda timeout_ms: None
    with pytest.raises(TimeoutError_):
        Client(dev, timeout=0.05).get_info()


def test_unknown_command_raises():
    with pytest.raises(DeviceError) as e:
        Client(FakeDevice()).request(0x7F)
    assert e.value.status == 1


def test_pair_waits_for_the_button(capsys):
    dev = FakeDevice()
    dev.presence = "press"
    dev.pair_script = lambda a: [(proto.EVT_DEVICE_STATE, a + bytes([3, 0, 0]))]
    assert run(dev, "pair", "dc:2c:26:a1:b2:c3") == 0
    out = capsys.readouterr().out
    assert "Press the BOOTSEL button on the bridge to confirm (within 10 s)" in out
    assert "Connected (slot 0)" in out


def test_forget_not_confirmed(capsys):
    dev = FakeDevice()
    dev.presence = "deny"
    assert run(dev, "forget", "--all") == 1
    cap = capsys.readouterr()
    assert "Press the BOOTSEL button" in cap.out
    assert "not confirmed" in cap.err
    assert dev.forgotten == []


def test_pair_allow_legacy_sends_flag(capsys):
    dev = FakeDevice()
    dev.pair_script = lambda a: [(proto.EVT_DEVICE_STATE, a + bytes([3, 0, 0]))]
    assert run(dev, "pair", "dc:2c:26:a1:b2:c3", "--allow-legacy") == 0
    assert dev.pair_requests == [A + bytes([proto.ATYPE_AS_SCANNED, proto.PAIR_ALLOW_LEGACY])]
    assert "Legacy PIN pairing allowed" in capsys.readouterr().out


def test_presence_commands_wait_longer():
    dev = FakeDevice()
    dev.presence = "press"
    c = Client(dev, timeout=0.05)
    seen = []
    c.on_presence = lambda cmd, t: seen.append((cmd, t))
    c.reboot(bootsel=True)
    assert seen == [(proto.CMD_REBOOT_BOOTSEL, 10)]
    assert dev.rebooted == "bootsel"
