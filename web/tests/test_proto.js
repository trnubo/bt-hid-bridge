// web/js/proto.js against protocol/test_vectors.json (as the C and Python tests).
import * as L from "../js/linksec.js";
import * as P from "../js/proto.js";
import * as R from "../js/readme.js";

const failures = [];
let count = 0;

function check(name, cond, detail = "") {
  count++;
  if (!cond) failures.push(`${name}${detail ? ": " + detail : ""}`);
}
const eq = (a, b) => JSON.stringify(a) === JSON.stringify(b);
const hex = P.bytesToHex;
const bytes = P.hexToBytes;

function throwsKind(fn, kind) {
  try {
    fn();
  } catch (e) {
    return e instanceof P.DecodeError && e.kind === kind;
  }
  return false;
}

function run(V) {
  check("protocol_version", V.protocol_version === P.PROTOCOL_VERSION);
  for (const v of V.frames) {
    const raw = bytes(v.bytes);
    const f = P.decodeFrame(raw);
    check(`frame ${v.name}`, eq([f.type, f.cmd, f.seq, f.status], [v.type, v.cmd, v.seq, v.status]) &&
      hex(f.payload) === v.payload && hex(P.encodeFrame(f)) === v.bytes);
  }
  for (const v of V.decode_errors) {
    check(`decode error ${v.name}`, throwsKind(() => P.decodeFrame(bytes(v.bytes)), v.error));
  }
  for (const v of V.info) {
    const i = P.decodeInfo(bytes(v.payload));
    check(`info ${v.name}`, i.protocolVersion === P.PROTOCOL_VERSION && eq(i.fw, v.fw) &&
      i.buildFlags === v.build_flags && i.git === v.git.slice(0, 20) &&
      i.board === v.board.slice(0, 16) && eq(i.btstack, v.btstack) && eq(i.cyw43, v.cyw43) &&
      i.ctrlHciRevision === v.ctrl_hci_revision && i.ctrlLmpSubversion === v.ctrl_lmp_subversion);
  }
  for (const v of V.status) {
    const s = P.decodeStatus(bytes(v.payload));
    const want = {};
    for (const k of [...P.STATUS_WORDS, "devices", "bt_state", "pairing_state"]) want[k] = v[k];
    check(`status ${v.name}`, eq([s.flags, s.protocolIf0, s.protocolIf1, s.leds, s.resetReason],
      [v.flags, v.protocol_if0, v.protocol_if1, v.leds, v.reset_reason]) && eq(s.counters, want),
    JSON.stringify(s.counters));
  }
  for (const v of V.settings) {
    const p = bytes(v.payload);
    check(`settings decode ${v.name}`, eq(P.decodeSettings(p), v.values));
    const enc = Object.entries(v.values).map(([k, x]) => hex(P.encodeSetting(k, x))).join("");
    check(`settings encode ${v.name}`, enc === v.payload);
  }
  for (const v of V.set_setting.filter((s) => s.status === 0)) {
    const req = bytes(v.request);
    let val = 0;
    for (let k = req.length - 1; k >= 2; k--) val = val * 256 + req[k];
    check(`set_setting ${v.name}`, hex(P.encodeSetting(P.SETTINGS_BY_ID[req[0]].name, val)) === v.request);
  }
  for (const v of V.log) {
    const p = bytes(v.payload);
    check(`log encode ${v.name}`, hex(P.encodeLog(v.level, v.more, v.text)) === v.payload);
    const c = P.decodeLog(p);
    check(`log decode ${v.name}`, c.level === v.level && c.more === v.more &&
      c.text === new TextDecoder().decode(new TextEncoder().encode(v.text).subarray(0, 57)));
  }
  for (const v of V.scan_result) {
    const r = P.decodeScanResult(bytes(v.payload));
    check(`scan_result ${v.name}`, hex(r.addr) === v.addr && r.cod === v.cod && r.atype === v.atype &&
      r.rssi === (v.rssi === 127 ? null : v.rssi) && r.name === v.text.slice(0, 48));
  }
  for (const v of V.passkey) {
    const r = P.decodePasskey(bytes(v.payload));
    check(`passkey ${v.name}`, hex(r.addr) === v.addr && r.passkey === v.passkey);
  }
  for (const v of V.pin) {
    const r = P.decodePin(bytes(v.payload));
    check(`pin ${v.name}`, hex(r.addr) === v.addr && r.pin === v.pin);
  }
  for (const v of V.device_state) {
    const s = P.decodeDeviceState(bytes(v.payload));
    check(`device_state ${v.name}`, hex(s.addr) === v.addr && s.state === v.state &&
      s.status === v.status && s.slot === (v.slot === 255 ? null : v.slot));
  }
  for (const v of V.device_entry) {
    const e = P.decodeDeviceEntry(bytes(v.payload));
    check(`device_entry ${v.name}`, e.total === v.total && e.index === v.index && hex(e.addr) === v.addr &&
      e.atype === v.atype && e.cod === v.cod && e.flags === v.flags && e.name === v.text &&
      e.connected === Boolean(v.flags & 1) && e.slot === (v.slot === 255 ? null : v.slot) &&
      e.battery === (v.battery === 255 ? null : v.battery) &&
      e.batteryAgeS === (v.battery_age === 65535 ? null : v.battery_age) &&
      e.charging === (e.battery !== null && Boolean(v.flags & 0x80)) &&
      e.security === v.security && e.keySize === v.key_size && e.mm === v.mm);
  }
  // Pairing and encryption labels (as tools/bridgectl/tests/test_linksec.py).
  const K = P.SEC.KNOWN, SC = P.SEC.SC, AUTH = P.SEC.AUTHENTICATED, LEG = P.SEC.LEGACY;
  for (const [atype, sec, level, scheme] of [
    [0, K | SC | AUTH, "strong", "Secure Connections"], [0, K | AUTH, "strong", "no Secure Connections"],
    [0, K | SC, "unauthenticated", "Secure Connections"], [0, K, "unauthenticated", "no Secure Connections"],
    [0, K | LEG, "weak", "legacy PIN pairing"], [2, K | SC | AUTH, "strong", "LE Secure Connections"],
    [2, K | SC, "unauthenticated", "LE Secure Connections"], [2, K, "weak", "LE legacy pairing"],
    [2, K | AUTH, "weak", "LE legacy pairing"]]) {
    const p = L.pairing(atype, sec);
    check(`pairing ${atype} ${sec}`, p.level === level && p.scheme === scheme);
  }
  check("pairing unknown", L.pairing(0, 0) === null && L.encryption(2, 0, 16) === null);
  for (const [atype, sec, size, text, rating] of [
    [0, K, 16, "128-bit E0 encryption", "OK"], [0, K | SC, 16, "128-bit AES-CCM encryption", "strong"],
    [2, K, 16, "128-bit AES-CCM encryption", "strong"], [0, K, 0, "128-bit (required) E0 encryption", "OK"],
    [2, K, 7, "56-bit AES-CCM encryption", "weak"]]) {
    const e = L.encryption(atype, sec, size);
    check(`encryption ${atype} ${sec} ${size}`, e.text === text && e.rating === rating);
  }
  for (const v of V.battery) {
    const b = P.decodeBattery(bytes(v.payload));
    check(`battery ${v.name}`, hex(b.addr) === v.addr && b.level === v.level && b.charging === v.charging);
  }
  for (const v of V.presence) {
    const r = P.decodePresence(bytes(v.payload));
    check(`presence ${v.name}`, r.cmd === v.cmd && r.timeoutS === v.timeout_s);
  }
  check("device_entry past end", P.decodeDeviceEntry(new Uint8Array([0, 0])).addr === null);
  for (const v of V.bt_requests) {
    const req = bytes(v.request);
    if (v.cmd === P.CMD.PAIR) {
      const atype = req.length >= 7 && req[6] !== P.ATYPE_AS_SCANNED ? req[6] : null;
      const legacy = req.length === 8 && (req[7] & P.PAIR_ALLOW_LEGACY) !== 0;
      check(`bt ${v.name}`, hex(P.encodePair(P.parseAddr(P.formatAddr(req.subarray(0, 6))), atype, legacy)) === v.request);
    } else if (v.cmd === P.CMD.FORGET && v.request !== "ffffffffffff") {
      check(`bt ${v.name}`, hex(P.parseAddr(P.formatAddr(req))) === v.request);
    }
  }
  for (const v of V.stats) {
    const s = P.decodeStats(bytes(v.payload));
    check(`stats ${v.name}`, eq([s.windowMs, s.loops, s.loopMaxUs, s.reportsIgnored, s.kbqMax, s.busyPct],
      [v.window_ms, v.loops, v.loop_max_us, v.reports_ignored, v.kbq_max, v.busy_pct]) &&
      eq(s.slots, v.slot.map((x) => [x.kind, x.reports])) && s.rateLimited === v.rate_limited);
  }
  check("stats truncated", throwsKind(() => P.decodeStats(new Uint8Array(22)), "len"));
  // Kinds, addresses, log assembly (as test_proto.py).
  check("kinds", P.deviceKind(0, 0x002540) === "keyboard" && P.deviceKind(2, 0x3c1) === "keyboard" &&
    P.deviceKind(1, 0x3c2) === "mouse" && P.deviceKind(1, 0) === "hid" &&
    P.deviceKind(1, 0x00c0) === "other" && P.codKind(0x0005c0) === "keyboard+mouse");
  for (const bad of ["DC:2C:26:A1:B2", "DC:2C:26:A1:B2:C3:00", "DC:2C:26:A1:B2:XX", "x"]) {
    let threw = false;
    try { P.parseAddr(bad); } catch { threw = true; }
    check(`parseAddr rejects ${bad}`, threw);
  }
  const ev = (seq, text, more = false) => ({ type: P.TYPE_EVENT, cmd: P.EVT.LOG, seq,
    payload: P.encodeLog(1, more, text) });
  const a = new P.LogAssembler();
  check("log join", a.feed(ev(0, "hello ", true)) === null && eq(a.feed(ev(1, "world")), [1, "hello world"]));
  const b = new P.LogAssembler();
  b.feed(ev(254, "a")); b.feed(ev(255, "b")); b.feed(ev(0, "c"));
  check("log wrap", b.lost === 0);
  b.feed(ev(3, "d"));
  check("log gap", b.lost === 2);
}

// The README renderer (js/readme.js).
function runReadme() {
  const base = new URL("https://example.org/site/README.md");
  const html = (md) => R.renderMarkdown(md, base);
  check("md heading id", html("### 3. Linux only: allow access") ===
    '<h3 id="3-linux-only-allow-access">3. Linux only: allow access</h3>');
  check("md escapes", html("a <b> & `<i>`") === "<p>a &lt;b&gt; &amp; <code>&lt;i&gt;</code></p>");
  check("md bold italic", html("**x** and *y*") === "<p><strong>x</strong> and <em>y</em></p>");
  check("md repo link", html("[s](SPEC.md#x)") ===
    `<p><a href="${R.REPO_URL}/blob/main/SPEC.md#x">s</a></p>`);
  check("md dir link", html("[d](docs/latency/)") ===
    `<p><a href="${R.REPO_URL}/tree/main/docs/latency/">d</a></p>`);
  check("md anchor link", html("[l](#latency)") === '<p><a href="#latency">l</a></p>');
  check("md autolink", html("<https://a.b/c>") === '<p><a href="https://a.b/c">https://a.b/c</a></p>');
  check("md raw html src", html('<p><img src="docs/i.svg"></p>') ===
    '<p><img src="https://example.org/site/docs/i.svg"></p>');
  check("md list", html("- a\n  b\n- c") === "<ul><li>a b</li><li>c</li></ul>");
  check("md ordered", html("1. a\n2. b") === "<ol><li>a</li><li>b</li></ol>");
  check("md table", html("| a | b |\n| --- | --- |\n| 1 | `2` |").includes(
    "<thead><tr><th>a</th><th>b</th></tr></thead><tbody><tr><td>1</td><td><code>2</code></td></tr>"));
  check("md code block", html("```bash\nx < y\n```") === "<pre><code>x &lt; y</code></pre>");
  check("md quote", html("> **q**\n> r") === "<blockquote><p><strong>q</strong>\nr</p></blockquote>");
}

const out = document.getElementById("result");
try {
  const V = await (await fetch("../../protocol/test_vectors.json")).json();
  run(V);
  runReadme();
  out.textContent = failures.length ? `FAIL ${failures.length}/${count}\n${failures.join("\n")}`
    : `PASS ${count}`;
} catch (e) {
  out.textContent = `FAIL exception: ${e}`;
}
