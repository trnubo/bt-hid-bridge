// Paired-device table rows for the WebHID page (app.js): state, how the
// pairing was made (SECURITY.md SEC-16), battery, Magic Mouse multitouch.
import { encryption, PAIRING, pairing } from "./linksec.js";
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

const BADGE = { strong: "ok", unauthenticated: "warn", weak: "low", OK: "muted" };

// Pairing and link encryption, each with a badge (SECURITY.md SEC-16).
function securityLines(d) {
  const p = pairing(d.atype, d.security);
  if (!p) return [el("div", { class: "sub", textContent: "pairing unknown" })];
  const info = PAIRING[p.level];
  const pair = el("div", { class: "sub", textContent: `Paired: ${p.method}, ${p.scheme} ` },
    el("span", { class: `badge ${BADGE[p.level]}`, textContent: info.label, title: info.meaning }));
  const enc = encryption(d.atype, d.security, d.keySize);
  const link = el("div", { class: "sub", textContent: `${enc.text} ` },
    el("span", { class: `badge ${BADGE[enc.rating] || "low"}`, textContent: enc.rating }));
  return [pair, link];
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
    el("td", {}, el("div", { textContent: d.name || "(no name)" }), ...securityLines(d)),
    el("td", { textContent: `${busLabel(d.atype)} ${d.kind}` }),
    status,
    batteryCell(d),
    el("td", { class: "addr", textContent: P.formatAddr(d.addr) }),
    el("td", {}, el("button", { class: "small", textContent: "Forget", onclick: () => onForget(d) })));
}
