"""hidraw transport for the bridge's config interface (interface 2)."""
from __future__ import annotations

from .proto import FRAME_SIZE

VID = 0x2E8A
PID = 0xFF01  # placeholder until Raspberry Pi allocates one
CONFIG_INTERFACE = 2
CONFIG_USAGE_PAGE = 0xFF00


class TransportError(RuntimeError):
    pass


def _hidapi():
    """The hidapi backend module, imported lazily so tests run without hidapi.

    On Linux the hidapi wheel's default `hid` module uses libusb, which
    detaches the kernel driver and claims the interface exclusively (a second
    bridgectl can't open it). Its `hidraw` module uses /dev/hidrawN, which any
    number of processes can open at once.
    """
    try:
        import hidraw
        return hidraw
    except ImportError:
        import hid
        return hid


def find_devices(vid: int = VID, pid: int = PID) -> list:
    return [d for d in _hidapi().enumerate(vid, pid)
            if d.get("interface_number") == CONFIG_INTERFACE
            or d.get("usage_page") == CONFIG_USAGE_PAGE]


class HidTransport:
    def __init__(self, serial: str | None = None, vid: int = VID, pid: int = PID):
        hid = _hidapi()
        devices = find_devices(vid, pid)
        if serial:
            devices = [d for d in devices if d.get("serial_number") == serial]
        if not devices:
            raise TransportError(
                f"no bridge found ({vid:04x}:{pid:04x}, interface {CONFIG_INTERFACE}). "
                "Is it plugged in, and is the udev rule installed?")
        if len(devices) > 1:
            serials = ", ".join(d.get("serial_number") or "?" for d in devices)
            raise TransportError(f"several bridges found ({serials}); pick one with --serial")
        self._dev = hid.device()
        try:
            self._dev.open_path(devices[0]["path"])
        except OSError as e:
            raise TransportError(f"cannot open {devices[0]['path']!r}: {e} "
                                 "(permissions? see tools/udev)") from e
        self.serial = devices[0].get("serial_number")

    def write(self, frame: bytes) -> None:
        # Leading 0x00: report ID placeholder for an interface without IDs.
        try:
            n = self._dev.write(b"\x00" + frame)
        except OSError as e:
            raise TransportError(f"bridge disconnected ({e})") from e
        if n < 0:
            raise TransportError("write failed")

    def read(self, timeout_ms: int) -> bytes | None:
        try:
            data = self._dev.read(FRAME_SIZE, timeout_ms)
        except OSError as e:  # the bridge rebooted or was unplugged
            raise TransportError(f"bridge disconnected ({e})") from e
        return bytes(data) if data else None

    def close(self) -> None:
        self._dev.close()


class HidrawReader:
    """Raw input reports from one of the bridge's HID interfaces (selftest)."""

    def __init__(self, path: bytes):
        self._dev = _hidapi().device()
        self._dev.open_path(path)

    def read(self, timeout_ms: int) -> bytes | None:
        data = self._dev.read(64, timeout_ms)
        return bytes(data) if data else None

    def write(self, data: bytes) -> None:
        self._dev.write(data)

    def close(self) -> None:
        self._dev.close()


def open_keyboard_readers(serial: str | None = None, vid: int = VID, pid: int = PID) -> dict:
    """{0: reader, 1: reader} for the boot keyboard and extended interfaces."""
    found = {}
    for d in _hidapi().enumerate(vid, pid):
        if serial and d.get("serial_number") != serial:
            continue
        itf = d.get("interface_number")
        if itf in (0, 1):
            found.setdefault(itf, set()).add(d["path"])
    if any(len(found.get(i, ())) != 1 for i in (0, 1)):
        raise TransportError("need exactly one bridge with interfaces 0 and 1 (use --serial)")
    return {i: HidrawReader(next(iter(found[i]))) for i in (0, 1)}
