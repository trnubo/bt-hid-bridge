// What a bond's pairing and its link encryption are worth (SECURITY.md "What
// the pairing labels mean"). Mirrors tools/bridgectl/bridgectl/linksec.py.
import * as P from "./proto.js";

export const PAIRING = {
  strong: { label: "strong pairing", meaning: "resists eavesdropping and a man in the middle" },
  unauthenticated: { label: "unauthenticated pairing",
    meaning: "resists eavesdropping, not a man in the middle while pairing" },
  weak: { label: "weak pairing", meaning: "can be cracked from a recording of the pairing" },
};

// { level, method, scheme } or null when no key is stored.
export function pairing(atype, sec) {
  if (!(sec & P.SEC.KNOWN)) return null;
  const le = P.isLe(atype), sc = (sec & P.SEC.SC) !== 0, auth = (sec & P.SEC.AUTHENTICATED) !== 0;
  if (sec & P.SEC.LEGACY) return { level: "weak", method: "legacy PIN", scheme: "legacy PIN pairing" };
  const method = auth ? "passkey" : "Just Works";
  if (le) {
    if (!sc) return { level: "weak", method, scheme: "LE legacy pairing" };
    return { level: auth ? "strong" : "unauthenticated", method, scheme: "LE Secure Connections" };
  }
  return { level: auth ? "strong" : "unauthenticated", method,
    scheme: sc ? "Secure Connections" : "no Secure Connections" };
}

// { cipher, bits (null: not known now, 128 required), rating, text } or null.
export function encryption(atype, sec, keySize) {
  if (!(sec & P.SEC.KNOWN)) return null;
  const aes = P.isLe(atype) || (sec & P.SEC.SC) !== 0;
  const bits = keySize ? keySize * 8 : null;
  const rating = bits !== null && bits < 128 ? "weak" : aes ? "strong" : "OK";
  const cipher = aes ? "AES-CCM" : "E0";
  return { cipher, bits, rating,
    text: `${bits ? `${bits}-bit` : "128-bit (required)"} ${cipher} encryption` };
}
