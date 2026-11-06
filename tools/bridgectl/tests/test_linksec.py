"""Pairing and encryption labels (bridgectl/linksec.py)."""
import pytest

from bridgectl import linksec, proto

K, SC, AUTH, LEG = proto.SEC_KNOWN, proto.SEC_SC, proto.SEC_AUTHENTICATED, proto.SEC_LEGACY
CL, LE = proto.ATYPE_CLASSIC, proto.ATYPE_LE_RANDOM


@pytest.mark.parametrize("atype, sec, level, scheme", [
    (CL, K | SC | AUTH, "strong", "Secure Connections"),
    (CL, K | AUTH, "strong", "no Secure Connections"),          # SSP passkey, P-192
    (CL, K | SC, "unauthenticated", "Secure Connections"),       # Just Works
    (CL, K, "unauthenticated", "no Secure Connections"),         # Magic Keyboard / Mouse
    (CL, K | LEG, "weak", "legacy PIN pairing"),
    (LE, K | SC | AUTH, "strong", "LE Secure Connections"),
    (LE, K | SC, "unauthenticated", "LE Secure Connections"),
    (LE, K, "weak", "LE legacy pairing"),                        # Dell
    (LE, K | AUTH, "weak", "LE legacy pairing"),                 # legacy passkey: crackable too
])
def test_pairing_levels(atype, sec, level, scheme):
    p = linksec.pairing(atype, sec)
    assert (p.level, p.scheme) == (level, scheme)


def test_unknown():
    assert linksec.pairing(CL, 0) is None
    assert linksec.encryption(LE, 0, 16) is None


@pytest.mark.parametrize("atype, sec, size, text", [
    (CL, K, 16, "128-bit E0 encryption: OK"),
    (CL, K | SC, 16, "128-bit AES-CCM encryption: strong"),
    (LE, K, 16, "128-bit AES-CCM encryption: strong"),
    (CL, K, 0, "128-bit (required) E0 encryption: OK"),
    (LE, K, 7, "56-bit AES-CCM encryption: weak"),   # can't happen (refused), but say so
])
def test_encryption(atype, sec, size, text):
    assert linksec.encryption(atype, sec, size).text == text
