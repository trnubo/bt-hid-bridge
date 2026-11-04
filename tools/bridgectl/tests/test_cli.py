"""CLI commands against a fake device that speaks the protocol."""
import json
from collections import deque

import pytest

from bridgectl import proto
from bridgectl.cli import main
from bridgectl.client import Client, DeviceError, TimeoutError_
from bridgectl.proto import Frame

SETTING_LIMITS = {1: (1, 0, 1), 2: (2, 500, 32000), 3: (2, 500, 32000), 4: (1, 0, 4),
                  5: (1, 0, 4)}


class FakeDevice:
    """Minimal firmware model: replies to requests, emits log events."""

    def __init__(self):
        self.settings = {1: 0, 2: 2000, 3: 2000, 4: 1, 5: 0}
        self.subscribed = False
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
        self.pending_events = []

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
                       b"abc123".ljust(20, b"\0") + b"pico2_w".ljust(16, b"\0"))
        if req.cmd == proto.CMD_GET_STATUS:
            return 0, (bytes([0x0D, 0, 1, 0x02, 6, 0]) +
                       b"".join(n.to_bytes(4, "little") for n in range(1, 13)) + bytes([2, 2, 0]))
        if req.cmd == proto.CMD_SCAN_START:
            for r in self.scan_results:
                self._evt(proto.EVT_SCAN_RESULT, r)
            self._evt(proto.EVT_DEVICE_STATE, bytes(6) + bytes([7, 0, 255]))
            return 0, b""
        if req.cmd == proto.CMD_PAIR:
            addr = bytes(req.payload)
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
            addr, name, connected = self.bonds[i]
            return 0, (bytes([len(self.bonds), i]) + addr + bytes([0x40, 0x25, 0]) +
                       bytes([1 if connected else 0, 1 if connected else 255]) + name.encode())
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
        return 1, b""

    def _evt(self, evt, payload):
        self.pending_events.append(Frame(proto.TYPE_EVENT, evt, self.event_seq, 0,
                                         payload).encode())
        self.event_seq = (self.event_seq + 1) & 0xFF

    def write(self, data):
        req = Frame.decode(data)
        if self.silent:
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
    assert dev.settings == {1: 1, 2: 1500, 3: 2000, 4: 0, 5: 0}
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


@pytest.mark.skipif(not hasattr(__import__("signal"), "pthread_sigmask"),
                    reason="POSIX signal masks")
def test_logs_ctrl_c_during_read_unsubscribes(capsys):
    """Ctrl-C while hidapi is blocked in read() must still end cleanly and unsubscribe.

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
    assert dev.subscribed is False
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


def test_scan_prints_results(capsys):
    dev = FakeDevice()
    dev.scan_results = [A + bytes([0x40, 0x25, 0, 0xC6]) + b"Keychron K2",
                        bytes(5) + b"\x01" + bytes([0x80, 0x05, 0, 127])]
    assert run(dev, "scan", "--seconds", "3") == 0
    out = capsys.readouterr().out
    assert "DC:2C:26:A1:B2:C3   -58 dBm  keyboard       Keychron K2" in out
    assert "00:00:00:00:00:01     ? dBm  mouse          (no name)" in out
    assert "2 found." in out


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


def test_pair_bad_address(capsys):
    assert run(FakeDevice(), "pair", "not-an-address") == 1
    assert "bad Bluetooth address" in capsys.readouterr().err


def test_forget_and_devices(capsys):
    dev = FakeDevice()
    dev.bonds = [(A, "Keychron K2", True), (bytes(6), "", False)]
    assert run(dev, "devices") == 0
    out = capsys.readouterr().out
    assert "DC:2C:26:A1:B2:C3  connected (slot 1)" in out and "Keychron K2" in out
    assert "00:00:00:00:00:00  not connected" in out
    assert run(dev, "forget", "DC:2C:26:A1:B2:C3") == 0
    assert run(dev, "forget", "--all") == 0
    assert dev.forgotten == [A, bytes([0xFF] * 6)]
    assert run(dev, "forget") == 2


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
