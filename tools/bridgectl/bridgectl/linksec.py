"""What a bond's pairing and its link encryption are worth (SECURITY.md
"What the pairing labels mean"). Derived from LIST_DEVICES' security byte,
key size and transport; mirrors web/js/linksec.js."""
from __future__ import annotations

from dataclasses import dataclass

from . import proto

STRONG = "strong"
UNAUTHENTICATED = "unauthenticated"
WEAK = "weak"

PAIRING_LABELS = {
    STRONG: "strong pairing",
    UNAUTHENTICATED: "unauthenticated pairing",
    WEAK: "weak pairing",
}
PAIRING_MEANING = {
    STRONG: "resists eavesdropping and a man in the middle",
    UNAUTHENTICATED: "resists eavesdropping, not a man in the middle while pairing",
    WEAK: "can be cracked from a recording of the pairing",
}


@dataclass
class Pairing:
    level: str    # STRONG, UNAUTHENTICATED, WEAK
    method: str   # "Just Works", "passkey", "legacy PIN"
    scheme: str   # e.g. "Secure Connections", "LE legacy pairing"

    @property
    def label(self) -> str:
        return PAIRING_LABELS[self.level]

    @property
    def meaning(self) -> str:
        return PAIRING_MEANING[self.level]


@dataclass
class Encryption:
    cipher: str      # "AES-CCM" or "E0"
    bits: int | None  # None: not known now (Classic, not connected): 128 is required
    rating: str      # "strong", "OK" or "weak"

    @property
    def text(self) -> str:
        size = f"{self.bits}-bit" if self.bits else "128-bit (required)"
        return f"{size} {self.cipher} encryption: {self.rating}"


def pairing(atype: int, security: int) -> Pairing | None:
    """None when no key is stored (nothing to say)."""
    if not security & proto.SEC_KNOWN:
        return None
    le = proto.is_le(atype)
    sc = bool(security & proto.SEC_SC)
    auth = bool(security & proto.SEC_AUTHENTICATED)
    if security & proto.SEC_LEGACY:
        return Pairing(WEAK, "legacy PIN", "legacy PIN pairing")
    method = "passkey" if auth else "Just Works"
    if le:
        if not sc:  # the temporary key is crackable from a recording, passkey or not
            return Pairing(WEAK, method, "LE legacy pairing")
        return Pairing(STRONG if auth else UNAUTHENTICATED, method, "LE Secure Connections")
    scheme = "Secure Connections" if sc else "no Secure Connections"
    return Pairing(STRONG if auth else UNAUTHENTICATED, method, scheme)


def encryption(atype: int, security: int, key_size: int) -> Encryption | None:
    if not security & proto.SEC_KNOWN:
        return None
    aes = proto.is_le(atype) or bool(security & proto.SEC_SC)
    bits = key_size * 8 if key_size else None
    if bits is not None and bits < 128:
        rating = "weak"
    else:
        rating = "strong" if aes else "OK"
    return Encryption("AES-CCM" if aes else "E0", bits, rating)
