"""CLI commands against a fake device that speaks the protocol."""
import json
from collections import deque

import pytest

from bridgectl import proto
from bridgectl.cli import main
from bridgectl.client import Client, DeviceError, TimeoutError_
from bridgectl.proto import Frame

SETTING_LIMITS = {1: (1, 0, 1), 2: (2, 500, 32000), 3: (2, 500, 32000), 4: (1, 0, 4)}


class FakeDevice:
    """Minimal firmware model: replies to requests, emits log events."""

    def __init__(self):
        self.settings = {1: 0, 2: 2000, 3: 2000, 4: 1}
        self.subscribed = False
        self.rebooted = None
        self.out = deque()
        self.event_seq = 0
        self.silent = False
        self.log_script = []  # (text, more, skip_seq) events emitted on subscribe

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
                       b"".join(n.to_bytes(4, "little") for n in range(1, 11)))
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

    def write(self, data):
        req = Frame.decode(data)
        if self.silent:
            return
        status, payload = self._handle(req)
        self.out.append(Frame(proto.TYPE_RESPONSE, req.cmd, req.seq, status, payload).encode())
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


def test_settings_and_set(capsys):
    dev = FakeDevice()
    assert run(dev, "set", "force_6kro", "on") == 0
    assert run(dev, "set", "log_level", "debug") == 0
    assert run(dev, "set", "classic_supervision_ms", "0x5dc") == 0
    assert dev.settings == {1: 1, 2: 1500, 3: 2000, 4: 0}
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
