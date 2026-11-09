// WebHID page: status, pairing (with passkey display), devices, settings,
// logs. The same config protocol as bridgectl (protocol/PROTOCOL.md).
// Everything the bridge sends is shown with textContent, never as HTML.
import * as P from "./proto.js";
import { Client, grantedDevice, hidSupported, requestDevice } from "./client.js";
import { busLabel, deviceItem, el } from "./devices.js";
import { loadReadme } from "./readme.js";

const $ = (id) => document.getElementById(id);
const LOG_MAX_LINES = 3000;
const STATUS_POLL_MS = 2000;
// Set by Disconnect, cleared by Connect: a page reload or a replugged bridge
// then doesn't connect by itself (the browser keeps the permission anyway).
const STAY_DISCONNECTED = "bhb.stayDisconnected";

let client = null;
let connecting = false; // WebHID fires "connect" once per USB interface
let pollTimer = null;
let logAsm = new P.LogAssembler();
const logLines = []; // [level, text]
const scanResults = new Map(); // address hex -> result
let pairTarget = null; // address hex being paired from this page

// --- small DOM helpers ----------------------------------------------------------

function show(id, on) {
  $(id).hidden = !on;
}

// Browser storage can be missing or refuse (private windows, blocked sites).
function stayDisconnected(value) {
  try {
    if (value === undefined) return localStorage.getItem(STAY_DISCONNECTED) === "1";
    if (value) localStorage.setItem(STAY_DISCONNECTED, "1");
    else localStorage.removeItem(STAY_DISCONNECTED);
  } catch {
    // keep going without it
  }
  return false;
}

// The connect help and the README, shown while no bridge is in use.
function showWelcome(on) {
  show("intro", on && hidSupported());
  show("readme", on && $("readme").childElementCount > 0);
  show("app", !on);
}

function showError(err) {
  const box = $("error");
  if (!err) {
    box.hidden = true;
    return;
  }
  box.textContent = err.message || String(err);
  box.hidden = false;
}

// Runs an action from a button; errors go to the banner.
async function act(fn) {
  showError(null);
  try {
    return await fn();
  } catch (e) {
    showError(e);
    return undefined;
  } finally {
    show("presence", false); // answered (or refused): no longer waiting for the button
  }
}

const PRESENCE_ACTIONS = { [P.CMD.PAIR]: "pairing", [P.CMD.FORGET]: "forgetting",
  [P.CMD.REBOOT_BOOTSEL]: "the bootloader restart", [P.CMD.FACTORY_RESET]: "the factory reset" };

function onPresence(r) {
  $("presence").textContent = `Press the BOOTSEL button on the bridge to confirm ${PRESENCE_ACTIONS[r.cmd] || "this"} (within ${r.timeoutS} s). The bridge's LED double-flashes while it waits.`;
  show("presence", true);
}

function fillKv(dl, rows) {
  dl.replaceChildren(...rows.flatMap(([k, v]) => [el("dt", { textContent: k }), el("dd", { textContent: v })]));
}

function duration(s) {
  const d = Math.floor(s / 86400), h = Math.floor(s / 3600) % 24, m = Math.floor(s / 60) % 60;
  return d ? `${d} d ${h} h` : h ? `${h} h ${m} min` : `${m} min ${s % 60} s`;
}

// --- connection -----------------------------------------------------------------

async function connect(device) {
  if (!device) return;
  client = new Client(device, { onEvent, onClose: disconnected });
  await client.open();
  $("conn-state").textContent = "Connected";
  $("conn-state").className = "pill pill-on";
  show("connect", false);
  show("disconnect", true);
  showWelcome(false);
  logAsm = new P.LogAssembler();
  await act(async () => {
    await refreshInfo();
    await refreshSettings();
    await refreshDevices();
    await refreshStatus();
    if ($("log-on").checked) await client.subscribeLogs(true);
  });
  pollTimer = setInterval(() => refreshStatus().catch(() => {}), STATUS_POLL_MS);
}

function disconnected() {
  clearInterval(pollTimer);
  pollTimer = null;
  client = null;
  $("conn-state").textContent = "Not connected";
  $("conn-state").className = "pill pill-off";
  show("connect", true);
  show("disconnect", false);
  show("scan-stop", false);
  $("scan").disabled = false;
  addLog(1, stayDisconnected() ? "[disconnected; press Connect to use the bridge again]"
    : "[bridge disconnected; it reconnects here by itself when it comes back]");
}

async function userConnect() {
  stayDisconnected(false);
  await act(async () => connect(await requestDevice()));
}

async function userDisconnect() {
  const c = client;
  stayDisconnected(true);
  disconnected();
  showWelcome(true);
  if (c) await c.close().catch(() => {});
}

// A bridge already granted to this page comes back (e.g. after a restart).
async function autoConnect() {
  if (client || connecting || stayDisconnected()) return;
  connecting = true;
  try {
    const d = await grantedDevice();
    if (d) await act(() => connect(d));
  } finally {
    connecting = false;
  }
}

// --- info and status ------------------------------------------------------------

let infoRows = [], statusRows = []; // one list in the Bridge card

const hex4 = (n) => n.toString(16).padStart(4, "0");

async function refreshInfo() {
  const i = await client.getInfo();
  infoRows = [
    ["Firmware", `${i.fw.join(".")} (${i.git})`],
    ["Board", i.board],
    ["Protocol", `${i.protocolVersion}${i.flagNames.length ? ", " + i.flagNames.join(", ") : ""}`],
    ["Bluetooth stack", `BTstack ${i.btstack.join(".")}, cyw43 ${i.cyw43.join(".")}, controller ` +
      (i.ctrlHciRevision || i.ctrlLmpSubversion
        ? `rev 0x${hex4(i.ctrlHciRevision)} lmp 0x${hex4(i.ctrlLmpSubversion)}` : "unknown")],
  ];
  fillKv($("info"), [...infoRows, ...statusRows]);
  const warn = $("proto-warn");
  warn.hidden = i.protocolVersion === P.PROTOCOL_VERSION;
  warn.textContent = `This page speaks protocol ${P.PROTOCOL_VERSION}, the bridge ${i.protocolVersion}. ` +
    "Update the page or the firmware so they match; some things may not work.";
}

async function refreshStatus() {
  if (!client) return;
  const s = await client.getStatus();
  const c = s.counters;
  const usb = [];
  usb.push(s.flags & P.STATUS_MOUNTED ? "connected" : "not configured");
  if (s.flags & P.STATUS_SUSPENDED) usb.push("host asleep");
  usb.push(s.flags & P.STATUS_WAKEUP_ENABLED ? "can wake the host" : "can't wake the host");
  const leds = ["Num", "Caps", "Scroll"].filter((_, i) => s.leds & (1 << i));
  statusRows = [
    ["Bluetooth", `${P.BT_STATES[c.bt_state] || c.bt_state}, ${P.PAIRING_STATES[c.pairing_state] || c.pairing_state}`],
    ["Devices connected", String(c.devices)],
    ["USB", usb.join(", ")],
    ["Lock keys", leds.length ? leds.join(" + ") : "none"],
    ["Up", duration(c.uptime_s)],
    ["Reports", `${c.reports_in} in, ${c.reports_out} out, ${c.reports_dropped} lost`],
    ["Last restart", P.RESET_REASONS[s.resetReason] || String(s.resetReason)],
  ];
  fillKv($("info"), [...infoRows, ...statusRows]);
  const scanning = c.pairing_state === 1;
  show("scan-stop", scanning);
  $("scan").disabled = scanning || c.pairing_state === 2;
}

// --- devices --------------------------------------------------------------------

async function refreshDevices() {
  if (!client) return;
  const list = await client.listDevices();
  const rows = list.map((d) => deviceItem(d, forgetOne));
  $("devices").replaceChildren(...rows);
  const low = list.filter((d) => d.battery !== null && d.battery <= P.BATTERY_LOW && !d.charging);
  show("low-battery", low.length > 0);
  $("low-battery").textContent = `Low battery: ${low.map((d) => `${d.name || P.formatAddr(d.addr)} ${d.battery}%`).join(", ")}. Charge or replace it soon.`;
  show("devices-empty", rows.length === 0);
  $("forget-all").disabled = rows.length === 0;
}

async function forgetOne(d) {
  const name = d.name || P.formatAddr(d.addr);
  if (!confirm(`Forget ${name}? It will have to be paired again.`)) return;
  await act(async () => {
    await client.forget(d.addr);
    await refreshDevices();
  });
}

async function forgetAll() {
  if (!confirm("Forget every paired device? Each one will have to be paired again.")) return;
  await act(async () => {
    await client.forget(P.FORGET_ALL);
    await refreshDevices();
  });
}

// --- scan and pair --------------------------------------------------------------

async function startScan() {
  await act(async () => {
    scanResults.clear();
    renderScan();
    show("scan-empty", true);
    await client.scanStart(Number($("scan-secs").value));
    show("scan-stop", true);
    $("scan").disabled = true;
  });
}

async function stopScan() {
  await act(() => client.scanStop());
}

function renderScan() {
  const rows = [...scanResults.values()].map((r) => {
    const addr = P.formatAddr(r.addr);
    return el("tr", {},
      el("td", { textContent: r.name || "(no name yet)" }),
      el("td", { textContent: `${busLabel(r.atype)} ${r.kind}` }),
      el("td", { class: "addr", textContent: addr }),
      el("td", { textContent: r.rssi === null ? "" : `${r.rssi} dBm` }),
      el("td", {}, el("button", { class: "small primary", textContent: "Pair",
        onclick: () => pair(r.addr, r.atype, r.name || addr) })));
  });
  $("scan-results").replaceChildren(...rows);
  show("scan-table", rows.length > 0);
  show("scan-empty", rows.length === 0 && !$("scan-stop").hidden);
}

function setProgress(cls, title, code = null, hint = "") {
  const box = $("pair-progress");
  box.hidden = false;
  box.className = `pair-progress ${cls}`;
  $("pair-title").textContent = title;
  $("pair-code").hidden = code === null;
  $("pair-code").textContent = code ?? "";
  $("pair-hint").textContent = hint;
}

async function pair(addr, atype, label) {
  await act(async () => {
    pairTarget = P.bytesToHex(addr);
    setProgress("", `Pairing with ${label}…`, null,
      "Keep it in pairing mode. If it asks for a code, it appears here.");
    await client.pair(addr, atype, $("allow-legacy").checked);
  });
}

async function manualPair(e) {
  e.preventDefault();
  await act(async () => {
    const addr = P.parseAddr($("manual-addr").value);
    const t = $("manual-type").value;
    pairTarget = P.bytesToHex(addr);
    setProgress("", `Pairing with ${P.formatAddr(addr)}…`, null, "Keep it in pairing mode.");
    await client.pair(addr, t === "" ? null : Number(t), $("allow-legacy").checked);
  });
}

// --- events ---------------------------------------------------------------------

function onEvent(f) {
  const line = logAsm.feed(f);
  if (line) addLog(line[0], line[1]);
  updateLost();
  try {
    switch (f.cmd) {
      case P.EVT.SCAN_RESULT: onScanResult(P.decodeScanResult(f.payload)); break;
      case P.EVT.PAIRING_PASSKEY: onPasskey(P.decodePasskey(f.payload)); break;
      case P.EVT.PAIRING_PIN: onPin(P.decodePin(f.payload)); break;
      case P.EVT.DEVICE_STATE: onDeviceState(P.decodeDeviceState(f.payload)); break;
      case P.EVT.BATTERY: refreshDevices().catch(() => {}); break;
      case P.EVT.PRESENCE_REQUIRED: onPresence(P.decodePresence(f.payload)); break;
      default: break;
    }
  } catch (e) {
    addLog(3, `[page: bad event 0x${f.cmd.toString(16)}: ${e.message}]`);
  }
}

function onScanResult(r) {
  const key = P.bytesToHex(r.addr);
  const old = scanResults.get(key);
  scanResults.set(key, old && !r.name ? { ...r, name: old.name } : r);
  renderScan();
}

function onPasskey(p) {
  const code = String(p.passkey).padStart(6, "0");
  setProgress("", "Type this code on the keyboard, then press Enter:", `${code.slice(0, 3)} ${code.slice(3)}`);
}

function onPin(p) {
  setProgress("", "Type this PIN on the keyboard, then press Enter:", p.pin);
}

function onDeviceState(s) {
  const key = P.bytesToHex(s.addr);
  const ours = pairTarget === key;
  const hci = s.status ? ` (error 0x${s.status.toString(16).padStart(2, "0")})` : "";
  if (s.state === P.DEV_STATE.SCAN_COMPLETE) {
    show("scan-stop", false);
    $("scan").disabled = false;
    show("scan-empty", scanResults.size === 0);
    if (scanResults.size === 0) $("scan-empty").textContent = "Nothing found. Is it in pairing mode?";
    return;
  }
  if (s.state === P.DEV_STATE.PAIRING && !ours) {
    // Started elsewhere: the CLI or the bridge's button.
    pairTarget = key;
    setProgress("", `Pairing with ${P.formatAddr(s.addr)}…`, null, "Started from the bridge's button or another tool.");
  }
  if (s.state === P.DEV_STATE.PAIRED && ours) setProgress("ok", "Paired. Connecting…");
  if (s.state === P.DEV_STATE.CONNECTED && ours) {
    setProgress("ok", "Paired and connected. Ready to use.");
    pairTarget = null;
  }
  if (s.state === P.DEV_STATE.FAILED && ours) {
    setProgress("fail", `Pairing failed${hci}.`, null,
      "Put the device back in pairing mode and try again. A keyboard that asked for a code needs it typed, then Enter.");
    pairTarget = null;
  }
  if ([P.DEV_STATE.CONNECTED, P.DEV_STATE.DISCONNECTED, P.DEV_STATE.FORGOTTEN, P.DEV_STATE.PAIRED].includes(s.state)) {
    refreshDevices().catch(() => {});
  }
}

// --- settings -------------------------------------------------------------------

// Shown in their own subsection.
const APPLE_SETTINGS = new Set(["apple_fn_mode", "magic_mouse_scroll", "magic_mouse_middle"]);

async function refreshSettings() {
  const values = await client.getSettings();
  const row = (s) => settingRow(s, values[s.name]);
  const known = P.SETTINGS.filter((s) => s.name in values);
  $("settings").replaceChildren(...known.filter((s) => !APPLE_SETTINGS.has(s.name)).map(row));
  $("settings-apple").replaceChildren(...known.filter((s) => APPLE_SETTINGS.has(s.name)).map(row));
}

function settingInput(s, value) {
  if (s.kind === "bool") {
    return el("input", { type: "checkbox", checked: value !== 0, id: `set-${s.name}` });
  }
  if (s.kind === "choice") {
    const sel = el("select", { id: `set-${s.name}` },
      ...s.choices.map((c, i) => el("option", { value: String(i), textContent: c })));
    sel.value = String(value);
    return sel;
  }
  return el("input", { type: "number", min: s.min, max: s.max, value: String(value), id: `set-${s.name}` });
}

function settingRow(s, value) {
  const input = settingInput(s, value);
  const note = el("span");
  const save = async () => {
    const v = s.kind === "bool" ? (input.checked ? 1 : 0) : Number(input.value);
    note.className = "";
    note.textContent = "";
    try {
      const stored = await client.setSetting(s.name, v);
      note.className = "saved";
      note.textContent = "saved";
      if (s.kind === "bool") input.checked = stored !== 0;
      else input.value = String(stored);
      if (s.name === "log_level") $("log-filter").value = String(Math.min(stored, 3));
    } catch (e) {
      note.className = "failed";
      note.textContent = e.message;
    }
  };
  input.addEventListener("change", save);
  const label = el("label", { htmlFor: input.id, textContent: s.label });
  if (s.kind === "bool") return el("div", { class: "setting check" }, input, el("div", {}, label, " ", note));
  return el("div", { class: "setting" }, label, el("div", { class: "row" }, input, note));
}

// --- logs -----------------------------------------------------------------------

function addLog(level, text) {
  if (!$("log-on").checked) return; // paused
  logLines.push([level, text]);
  if (logLines.length > LOG_MAX_LINES) logLines.splice(0, logLines.length - LOG_MAX_LINES);
  if (level >= Number($("log-filter").value)) appendLogLine(level, text);
}

function appendLogLine(level, text) {
  const box = $("log");
  box.append(el("div", { class: `l${level}`, textContent: text }));
  while (box.childElementCount > LOG_MAX_LINES) box.firstChild.remove();
  if ($("log-follow").checked) box.scrollTop = box.scrollHeight;
}

function renderLog() {
  $("log").replaceChildren();
  const min = Number($("log-filter").value);
  for (const [level, text] of logLines) if (level >= min) appendLogLine(level, text);
}

function updateLost() {
  show("log-lost", logAsm.lost > 0);
  $("log-lost").textContent = `${logAsm.lost} event(s) lost (the bridge's send queue was full).`;
}

// The bridge has one subscription for every client (bridgectl too), so the
// page never turns it off: unticking only pauses the display here.
async function toggleLog() {
  if (!client || !$("log-on").checked) return;
  await act(() => client.subscribeLogs(true));
}

function saveLog() {
  const text = logLines.map(([l, t]) => `${P.LOG_LEVELS[l]?.[0]?.toUpperCase() ?? "?"} ${t}`).join("\n") + "\n";
  const a = el("a", { href: URL.createObjectURL(new Blob([text], { type: "text/plain" })),
    download: `bridge-log-${new Date().toISOString().replace(/[:.]/g, "-")}.txt` });
  a.click();
  URL.revokeObjectURL(a.href);
}

// --- maintenance ----------------------------------------------------------------

async function reboot(bootsel) {
  const msg = bootsel
    ? "Restart into the USB bootloader? The bridge stops working until new firmware is loaded or it is unplugged."
    : "Restart the bridge? Devices reconnect by themselves.";
  if (!confirm(msg)) return;
  await act(() => client.reboot(bootsel));
}

async function factoryReset() {
  if (!confirm("Factory reset? Every paired device is forgotten and every setting goes back " +
    "to its default. The bridge then restarts.")) return;
  await act(() => client.factoryReset());
}

// --- start ----------------------------------------------------------------------

function init() {
  loadReadme($("readme")).then(() => { if (!client) showWelcome(true); });
  if (!hidSupported()) {
    show("unsupported", true);
    show("intro", false);
    $("connect").disabled = true;
    return;
  }
  $("connect").addEventListener("click", userConnect);
  $("disconnect").addEventListener("click", userDisconnect);
  $("scan").addEventListener("click", startScan);
  $("scan-stop").addEventListener("click", stopScan);
  $("manual-pair").addEventListener("submit", manualPair);
  $("forget-all").addEventListener("click", forgetAll);
  $("reboot").addEventListener("click", () => reboot(false));
  $("bootsel").addEventListener("click", () => reboot(true));
  $("factory-reset").addEventListener("click", factoryReset);
  $("log-on").addEventListener("change", toggleLog);
  $("log-filter").addEventListener("change", renderLog);
  $("log-save").addEventListener("click", saveLog);
  $("log-clear").addEventListener("click", () => {
    logLines.length = 0;
    renderLog();
  });
  navigator.hid.addEventListener("connect", () => autoConnect());
  autoConnect();
}

init();
