// Paired-device table rows for the WebHID page (app.js): state, how the
// pairing was made (SECURITY.md SEC-16), battery, Magic Mouse multitouch.
import * as P from "./proto.js";

export function el(tag, props = {}, ...children) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(props)) {
    if (k === "class") e.className = v;
    else if (k.startsWith("on")) e.addEventListener(k.slice(2), v);
    else e[k] = v;
  }
  for (const c of children) e.append(c);
  return e;
}

export const busLabel = (atype) => (P.isLe(atype) ? "BLE" : "Classic");

export function ago(s) {
  if (s < 120) return `${s} s`;
  if (s < 7200) return `${Math.floor(s / 60)} min`;
  return `${Math.floor(s / 3600)} h`;
}

// Battery cell: level, charging / low badge, and how old if not fresh.
function batteryCell(d) {
  if (d.battery === null) return el("td", { class: "sub", textContent: d.connected ? "unknown" : "" });
  const td = el("td", {}, el("span", { textContent: `${d.battery}%` }));
  if (d.charging) td.append(" ", el("span", { class: "badge ok", textContent: "charging" }));
  else if (d.battery <= P.BATTERY_LOW) td.append(" ", el("span", { class: "badge low", textContent: "low" }));
  if (d.batteryAgeS !== null && (!d.connected || d.batteryAgeS >= 600)) {
    td.append(el("div", { class: "sub", textContent: `reported ${ago(d.batteryAgeS)} ago` }));
  }
  return td;
}

export function pairingMethod(sec) {
  if (sec & P.SEC.LEGACY) return "legacy PIN";
  return sec & P.SEC.AUTHENTICATED ? "passkey" : "Just Works";
}

// "Just Works, Secure Connections, 16-byte key" plus a weak badge.
function securityLine(d) {
  if (!(d.security & P.SEC.KNOWN)) return el("div", { class: "sub", textContent: "pairing unknown" });
  const parts = [pairingMethod(d.security),
    d.security & P.SEC.SC ? "Secure Connections" : "no Secure Connections"];
  if (d.keySize) parts.push(`${d.keySize}-byte key`);
  const div = el("div", { class: "sub", textContent: `Paired: ${parts.join(", ")}` });
  if (d.weak) {
    div.append(" ", el("span", { class: "badge low", textContent: "weak",
      title: d.security & P.SEC.LEGACY ? "Legacy PIN pairing: easy to crack if overheard."
        : "No passkey was compared when pairing, so it wasn't protected against an eavesdropper in the middle." }));
  }
  return div;
}

export function mmText(mm) {
  const state = P.MM_STATES[mm & 0x0f] ?? `state ${mm & 0x0f}`;
  if (!state) return "";
  if (state !== "on") return `Multitouch ${state}`;
  return mm & P.MM_REPORTS ? "Multitouch on, touch reports arriving" : "Multitouch on, no touch reports yet";
}

export function deviceRow(d, onForget) {
  const state = d.connected ? el("span", { class: "state-on", textContent: "connected" })
    : el("span", { textContent: "not connected" });
  const status = el("td", {}, state);
  if (d.connected) {
    status.append(el("div", { class: "sub",
      textContent: `${d.protocol} protocol${d.caps.length ? ": " + d.caps.join(", ") : ""}` }));
  }
  const mm = mmText(d.mm);
  if (mm) status.append(el("div", { class: "sub", textContent: mm }));
  return el("tr", {},
    el("td", {}, el("div", { textContent: d.name || "(no name)" }), securityLine(d)),
    el("td", { textContent: `${busLabel(d.atype)} ${d.kind}` }),
    status,
    batteryCell(d),
    el("td", { class: "addr", textContent: P.formatAddr(d.addr) }),
    el("td", {}, el("button", { class: "small", textContent: "Forget", onclick: () => onForget(d) })));
}
