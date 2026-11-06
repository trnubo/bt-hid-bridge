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

// Battery: level, charging / low badge, and how old if not fresh.
function batteryValue(d) {
  if (d.battery === null) return d.connected ? "unknown" : null;
  const parts = [`${d.battery}%`];
  if (d.charging) parts.push(" ", el("span", { class: "badge ok", textContent: "charging" }));
  else if (d.battery <= P.BATTERY_LOW) parts.push(" ", el("span", { class: "badge low", textContent: "low" }));
  if (d.batteryAgeS !== null && (!d.connected || d.batteryAgeS >= 600)) {
    parts.push(el("span", { class: "sub", textContent: `, reported ${ago(d.batteryAgeS)} ago` }));
  }
  return parts;
}

const BADGE = { strong: "ok", unauthenticated: "warn", weak: "low", OK: "muted" };

// Pairing and link encryption rows, each with a badge (SECURITY.md SEC-16).
function securityRows(d) {
  const p = pairing(d.atype, d.security);
  if (!p) return [["Pairing", "unknown (no key stored)"]];
  const info = PAIRING[p.level];
  const enc = encryption(d.atype, d.security, d.keySize);
  return [
    ["Pairing", [`${p.method}, ${p.scheme} `,
      el("span", { class: `badge ${BADGE[p.level]}`, textContent: info.label, title: info.meaning })]],
    ["Encryption", [`${enc.text} `,
      el("span", { class: `badge ${BADGE[enc.rating] || "low"}`, textContent: enc.rating })]],
  ];
}

export function mmText(mm) {
  const state = P.MM_STATES[mm & 0x0f] ?? `state ${mm & 0x0f}`;
  if (!state) return "";
  if (state !== "on") return `Multitouch ${state}`;
  return mm & P.MM_REPORTS ? "Multitouch on, touch reports arriving" : "Multitouch on, no touch reports yet";
}

// One paired device: a heading line (name, type, state, Forget) and its details.
export function deviceItem(d, onForget) {
  const state = el("span", { class: d.connected ? "pill pill-on" : "pill pill-off",
    textContent: d.connected ? "connected" : "not connected" });
  const head = el("div", { class: "dev-head" },
    el("div", { class: "dev-title" },
      el("strong", { textContent: d.name || "(no name)" }),
      el("span", { class: "muted", textContent: `${busLabel(d.atype)} ${d.kind}` }), state),
    el("button", { class: "small", textContent: "Forget", onclick: () => onForget(d) }));
  const rows = [];
  if (d.connected) {
    rows.push(["Input", `${d.protocol} protocol${d.caps.length ? ": " + d.caps.join(", ") : ""}`]);
  }
  const mm = mmText(d.mm);
  if (mm) rows.push(["Scrolling", mm]);
  rows.push(...securityRows(d));
  const bat = batteryValue(d);
  if (bat !== null) rows.push(["Battery", bat]);
  rows.push(["Address", el("span", { class: "addr", textContent: P.formatAddr(d.addr) })]);
  const dl = el("dl", { class: "kv dev-details" },
    ...rows.flatMap(([k, v]) => [el("dt", { textContent: k }),
      el("dd", {}, ...(Array.isArray(v) ? v : [v]))]));
  return el("li", { class: "device" }, head, dl);
}
