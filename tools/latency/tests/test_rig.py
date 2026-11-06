import os

import pytest

from latency.rig import Rig, RigError, find_port
from fakes import FakeRig


@pytest.fixture
def fake():
    f = FakeRig()
    yield f
    f.close()


def test_bracket_and_lines(fake):
    with Rig(fake.port) as rig:
        t_send, t_ack = rig.press()
        assert t_ack >= t_send and fake.pressed
        rig.release()
        assert not fake.pressed
        assert rig.version().startswith("latency-rig")
        assert rig.status() == "pressed 0 auto_releases 0"
        rig.echo()


def test_calibration(fake):
    fake.calibration = [(800, 90), (-1, 95), (790, 100)]
    with Rig(fake.port) as rig:
        c = rig.calibrate()
    assert c.on_us == [800, -1, 790] and c.off_us == [90, 95, 100]
    assert (c.cycles, c.timeouts) == (3, 1)


def test_no_reply():
    master, slave = os.openpty()  # nothing answers on the master side
    try:
        with Rig(os.ttyname(slave)) as rig, pytest.raises(RigError):
            rig.press()
    finally:
        os.close(master)
        os.close(slave)


def test_find_port(tmp_path):
    sysfs, dev = tmp_path / "sys", tmp_path / "dev"
    for name, product in (("ttyACM0", "Fingerprint"), ("ttyACM1", "Latency rig")):
        usb = tmp_path / "devices" / name
        (usb / "if0").mkdir(parents=True)
        (usb / "product").write_text(product + "\n")
        (sysfs / name).mkdir(parents=True)
        (sysfs / name / "device").symlink_to(usb / "if0")
    assert find_port(sysfs, dev) == dev / "ttyACM1"
    (tmp_path / "devices" / "ttyACM1" / "product").write_text("Other\n")
    with pytest.raises(RigError):
        find_port(sysfs, dev)
