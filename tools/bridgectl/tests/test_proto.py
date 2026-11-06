"""Codec checks against protocol/test_vectors.json (shared with the C tests)."""
import json
from pathlib import Path

import pytest

from bridgectl import proto

VECTORS = json.loads(
    (Path(__file__).resolve().parents[3] / "protocol" / "test_vectors.json").read_text())


def test_protocol_version():
    assert VECTORS["protocol_version"] == proto.PROTOCOL_VERSION


@pytest.mark.parametrize("v", VECTORS["frames"], ids=lambda v: v["name"])
def test_frame_roundtrip(v):
    raw = bytes.fromhex(v["bytes"])
    f = proto.Frame.decode(raw)
    assert (f.type, f.cmd, f.seq, f.status) == (v["type"], v["cmd"], v["seq"], v["status"])
    assert f.payload == bytes.fromhex(v["payload"])
    assert f.encode() == raw


@pytest.mark.parametrize("v", VECTORS["decode_errors"], ids=lambda v: v["name"])
def test_decode_errors(v):
    with pytest.raises(proto.DecodeError) as e:
        proto.Frame.decode(bytes.fromhex(v["bytes"]))
    assert e.value.kind == v["error"]


@pytest.mark.parametrize("v", VECTORS["info"], ids=lambda v: v["name"])
def test_info(v):
    i = proto.decode_info(bytes.fromhex(v["payload"]))
    assert i.protocol_version == proto.PROTOCOL_VERSION
    assert list(i.fw_version) == v["fw"]
    assert i.build_flags == v["build_flags"]
    assert i.git == v["git"][:20]
    assert i.board == v["board"][:16]
    assert list(i.btstack) == v["btstack"] and list(i.cyw43) == v["cyw43"]
    assert (i.ctrl_hci_revision, i.ctrl_lmp_subversion) == (
        v["ctrl_hci_revision"], v["ctrl_lmp_subversion"])


@pytest.mark.parametrize("v", VECTORS["status"], ids=lambda v: v["name"])
def test_status(v):
    s = proto.decode_status(bytes.fromhex(v["payload"]))
    assert (s.flags, s.protocol_if0, s.protocol_if1, s.leds, s.reset_reason) == (
        v["flags"], v["protocol_if0"], v["protocol_if1"], v["leds"], v["reset_reason"])
    assert s.counters == {k: v[k] for k in
                          proto.STATUS_WORDS + ["devices", "bt_state", "pairing_state"]}


@pytest.mark.parametrize("v", VECTORS["settings"], ids=lambda v: v["name"])
def test_settings(v):
    payload = bytes.fromhex(v["payload"])
    assert proto.decode_settings(payload) == v["values"]
    assert b"".join(proto.encode_setting(k, val) for k, val in v["values"].items()) == payload


@pytest.mark.parametrize("v", [s for s in VECTORS["set_setting"] if s["status"] == 0],
                         ids=lambda v: v["name"])
def test_set_setting_request_encoding(v):
    req = bytes.fromhex(v["request"])
    name = proto.SETTINGS_BY_ID[req[0]].name
    assert proto.encode_setting(name, int.from_bytes(req[2:], "little")) == req


@pytest.mark.parametrize("v", VECTORS["log"], ids=lambda v: v["name"])
def test_log(v):
    payload = bytes.fromhex(v["payload"])
    assert proto.encode_log(v["level"], v["more"], v["text"]) == payload
    chunk = proto.decode_log(payload)
    assert (chunk.level, chunk.more, chunk.text) == (v["level"], v["more"], v["text"][:57])


INJECT_ENCODERS = {
    "connect": lambda v: proto.inject_connect(),
    "keyboard": lambda v: proto.inject_keyboard(v["slot"], v["mods"], v["keys"]),
    "consumer": lambda v: proto.inject_consumer(v["slot"], v["usage"]),
    "mouse": lambda v: proto.inject_mouse(v["slot"], v["buttons"], v["dx"], v["dy"],
                                          v["wheel"], v["pan"]),
    "get": lambda v: proto.inject_get(v["slot"]),
    "schedule": lambda v: proto.inject_schedule(v["slot"], v["delay_s"], v["mods"], v["key"]),
    "disconnect": lambda v: proto.inject_disconnect(v["slot"]),
}


@pytest.mark.parametrize("v", [i for i in VECTORS["inject"] if "op" in i],
                         ids=lambda v: v["name"])
def test_inject_encoding(v):
    assert INJECT_ENCODERS[v["op"]](v) == bytes.fromhex(v["request"])


def test_inject_keyboard_too_many_keys():
    with pytest.raises(ValueError):
        proto.inject_keyboard(0, 0, range(57))


@pytest.mark.parametrize("v", VECTORS["scan_result"], ids=lambda v: v["name"])
def test_scan_result(v):
    r = proto.decode_scan_result(bytes.fromhex(v["payload"]))
    assert r.addr.hex() == v["addr"] and r.cod == v["cod"] and r.atype == v["atype"]
    assert r.rssi == (None if v["rssi"] == 127 else v["rssi"])
    assert r.name == v["text"][:48]


@pytest.mark.parametrize("v", VECTORS["passkey"], ids=lambda v: v["name"])
def test_passkey(v):
    assert proto.decode_passkey(bytes.fromhex(v["payload"])) == (bytes.fromhex(v["addr"]),
                                                                   v["passkey"])


@pytest.mark.parametrize("v", VECTORS["pin"], ids=lambda v: v["name"])
def test_pin(v):
    assert proto.decode_pin(bytes.fromhex(v["payload"])) == (bytes.fromhex(v["addr"]), v["pin"])


@pytest.mark.parametrize("v", VECTORS["device_state"], ids=lambda v: v["name"])
def test_device_state(v):
    s = proto.decode_device_state(bytes.fromhex(v["payload"]))
    assert (s.addr.hex(), s.state, s.status) == (v["addr"], v["state"], v["status"])
    assert s.slot == (None if v["slot"] == 255 else v["slot"])


@pytest.mark.parametrize("v", VECTORS["device_entry"], ids=lambda v: v["name"])
def test_device_entry(v):
    e = proto.decode_device_entry(bytes.fromhex(v["payload"]))
    assert (e.total, e.index, e.addr.hex(), e.atype, e.cod, e.flags, e.name) == (
        v["total"], v["index"], v["addr"], v["atype"], v["cod"], v["flags"], v["text"])
    assert e.connected == bool(v["flags"] & 1)
    assert e.battery == (None if v["battery"] == 255 else v["battery"])
    assert e.battery_age_s == (None if v["battery_age"] == 65535 else v["battery_age"])
    assert e.charging == (e.battery is not None and bool(v["flags"] & 0x80))
    assert e.slot == (None if v["slot"] == 255 else v["slot"])
    assert (e.security, e.key_size, e.mm) == (v["security"], v["key_size"], v["mm"])


def test_weak_pairing():
    e = proto.DeviceEntry(1, 0, security=proto.SEC_KNOWN | proto.SEC_SC)
    assert e.weak  # Just Works
    e.security |= proto.SEC_AUTHENTICATED
    assert not e.weak
    e.security |= proto.SEC_LEGACY
    assert e.weak
    assert not proto.DeviceEntry(1, 0).weak  # unknown: no claim


@pytest.mark.parametrize("v", VECTORS["battery"], ids=lambda v: v["name"])
def test_battery_event(v):
    b = proto.decode_battery(bytes.fromhex(v["payload"]))
    assert (b.addr.hex(), b.level, b.charging) == (v["addr"], v["level"], v["charging"])


def test_device_entry_past_end():
    e = proto.decode_device_entry(bytes([0, 0]))
    assert (e.total, e.addr) == (0, None)


@pytest.mark.parametrize("v", VECTORS["bt_requests"], ids=lambda v: v["name"])
def test_bt_request_payloads(v):
    req = bytes.fromhex(v["request"])
    if v["cmd"] == proto.CMD_PAIR:
        atype = req[6] if len(req) >= 7 and req[6] != proto.ATYPE_AS_SCANNED else None
        legacy = len(req) == 8 and bool(req[7] & proto.PAIR_ALLOW_LEGACY)
        addr = proto.parse_addr(proto.format_addr(req[:6]))
        assert proto.encode_pair(addr, atype, legacy) == req
    elif v["cmd"] == proto.CMD_FORGET and v["request"] != "ffffffffffff":
        assert proto.parse_addr(proto.format_addr(req)) == req
    elif v["cmd"] == proto.CMD_GET_STATS:
        assert req == bytes([proto.STATS_FLAG_RESET])


@pytest.mark.parametrize("v", VECTORS["stats"], ids=lambda v: v["name"])
def test_stats(v):
    s = proto.decode_stats(bytes.fromhex(v["payload"]))
    assert (s.window_ms, s.loops, s.loop_max_us, s.reports_ignored, s.kbq_max, s.busy_pct) == (
        v["window_ms"], v["loops"], v["loop_max_us"], v["reports_ignored"], v["kbq_max"],
        v["busy_pct"])
    assert s.rate_limited == v["rate_limited"]
    assert s.slots == [(sl["kind"], sl["reports"]) for sl in v["slot"]]


def test_stats_truncated():
    with pytest.raises(proto.DecodeError):
        proto.decode_stats(bytes(22))
    with pytest.raises(proto.DecodeError):
        proto.decode_stats(bytes(18) + b"\x02" + bytes(4 + 5))  # says 2 slots, has 1


def test_device_kind():
    assert proto.device_kind(proto.ATYPE_CLASSIC, 0x002540) == "keyboard"
    assert proto.device_kind(proto.ATYPE_LE_RANDOM, 0x03C1) == "keyboard"
    assert proto.device_kind(proto.ATYPE_LE_PUBLIC, 0x03C2) == "mouse"
    assert proto.device_kind(proto.ATYPE_LE_PUBLIC, 0) == "hid"
    assert proto.device_kind(proto.ATYPE_LE_PUBLIC, 0x00C0) == "other"


@pytest.mark.parametrize("text", ["DC:2C:26:A1:B2", "DC:2C:26:A1:B2:C3:00", "DC:2C:26:A1:B2:XX", "x"])
def test_parse_addr_rejects(text):
    with pytest.raises(ValueError):
        proto.parse_addr(text)


def test_cod_kind():
    assert proto.cod_kind(0x002540) == "keyboard"
    assert proto.cod_kind(0x000580) == "mouse"
    assert proto.cod_kind(0x0005C0) == "keyboard+mouse"
    assert proto.cod_kind(0x5A020C) == "other"


def _log_event(seq, text, more=False):
    return proto.Frame(proto.TYPE_EVENT, proto.EVT_LOG, seq, 0, proto.encode_log(1, more, text))


def test_log_assembler_joins_chunks():
    asm = proto.LogAssembler()
    assert asm.feed(_log_event(0, "hello ", more=True)) is None
    assert asm.feed(_log_event(1, "world")) == (1, "hello world")
    assert asm.lost == 0


def test_log_assembler_counts_gaps_and_wraps():
    asm = proto.LogAssembler()
    asm.feed(_log_event(254, "a"))
    asm.feed(_log_event(255, "b"))
    asm.feed(_log_event(0, "c"))  # wrap is not a gap
    assert asm.lost == 0
    asm.feed(_log_event(3, "d"))  # 1 and 2 missing
    assert asm.lost == 2


def test_log_assembler_other_events_are_not_gaps():
    """Seen on hardware: a DEVICE_STATE between log lines read as '1 lost'."""
    asm = proto.LogAssembler()
    asm.feed(_log_event(0, "forgot"))
    other = proto.Frame(proto.TYPE_EVENT, proto.EVT_DEVICE_STATE, 1, 0, bytes(9))
    assert asm.feed(other) is None
    assert asm.feed(_log_event(2, "disconnected")) == (1, "disconnected")
    assert asm.lost == 0


def test_log_assembler_drops_partial_line_on_gap():
    asm = proto.LogAssembler()
    asm.feed(_log_event(0, "start ", more=True))
    assert asm.feed(_log_event(2, "other")) == (1, "other")
    assert asm.lost == 1


@pytest.mark.parametrize("v", VECTORS["presence"], ids=lambda v: v["name"])
def test_presence_event(v):
    assert proto.decode_presence(bytes.fromhex(v["payload"])) == (v["cmd"], v["timeout_s"])
