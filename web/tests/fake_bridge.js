// A fake bridge behind navigator.hid, so the page can be rendered without
// hardware (web/tests/preview.html, for layout work and screenshots). It
// answers the requests the page makes with data like the M11 test bridge's.
import * as P from "../js/proto.js";

const enc = new TextEncoder();
const u16 = (v) => [v & 0xff, (v >> 8) & 0xff];
const u32 = (v) => [v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff, (v >>> 24) & 0xff];
const pad = (s, n) => { const b = new Uint8Array(n); b.set(enc.encode(s).subarray(0, n)); return [...b]; };

const settings = { force_6kro: 0, classic_supervision_ms: 2000, ble_supervision_ms: 2000, log_level: 1,
  classic_led_mode: 0, classic_reconnect: 1, report_protocol: 1, apple_fn_mode: 1,
  magic_mouse_scroll: 48, magic_mouse_middle: 1 };

// [addr, atype, class, flags, slot, battery, age, security, key size, mm, name]
const K = P.SEC.KNOWN;
const devices = [
  ["70f0870326d0", 0, 0x002540, 0x01 | 0x02 | 0x04 | 0x08 | 0x20 | 0x40, 2, 45, 2100, K, 16, 0, "variley’s Magic Keyboa"],
  ["484baaeb5780", 0, 0x002580, 0x01 | 0x02 | 0x10, 0, 98, 2160, K, 16, 0x82, "variley’s Magic Mouse"],
  ["fa784f067e63", 2, 0x03c2, 0x01 | 0x02 | 0x10, 1, 100, 2160, K, 16, 0, "Dell Mouse"],
  ["6c930868d281", 0, 0x002540, 0, 0xff, 0xff, 0xffff, K, 0, 0, "Keychron K10 Pro"],
];

function reply(cmd, payload) {
  switch (cmd) {
    case P.CMD.GET_INFO:
      return [10, 0, 11, 0, ...u16(7), ...pad("2d595a5-dirty", 20), ...pad("pico2_w", 16),
        1, 6, 2, 1, 1, 0, ...u16(0), ...u16(0x2310)];
    case P.CMD.GET_STATUS: {
      const words = [3725, 18200, 17950, 0, 412, 690, 0, 0, 0x10000, 2, 0, 0];
      return [0x0d, 1, 1, 0x02, 6, 0, ...words.flatMap(u32), 3, 2, 0];
    }
    case P.CMD.GET_SETTINGS:
      return P.SETTINGS.flatMap((s) => [...P.encodeSetting(s.name, settings[s.name])]);
    case P.CMD.SET_SETTING: {
      const s = P.SETTINGS_BY_ID[payload[0]];
      let v = 0;
      for (let k = s.size - 1; k >= 0; k--) v = v * 256 + payload[2 + k];
      settings[s.name] = v;
      return [...P.encodeSetting(s.name, v)];
    }
    case P.CMD.LIST_DEVICES: {
      const i = payload[0];
      if (i >= devices.length) return [devices.length, i];
      const [addr, atype, cls, flags, slot, bat, age, sec, ks, mm, name] = devices[i];
      return [devices.length, i, ...P.hexToBytes(addr), atype, cls & 0xff, (cls >> 8) & 0xff, cls >> 16,
        flags, slot, bat, ...u16(age), sec, ks, mm, ...enc.encode(name)];
    }
    default:
      return [];
  }
}

class FakeDevice extends EventTarget {
  constructor() {
    super();
    this.vendorId = P.VID;
    this.productId = P.PID;
    this.productName = "BT HID Bridge (fake)";
    this.collections = [{ usagePage: P.CONFIG_USAGE_PAGE, usage: P.CONFIG_USAGE }];
    this.opened = false;
  }
  async open() { this.opened = true; }
  async close() { this.opened = false; }
  async sendReport(_id, data) {
    const f = P.decodeFrame(new Uint8Array(data));
    const out = P.encodeFrame({ type: P.TYPE_RESPONSE, cmd: f.cmd, seq: f.seq,
      payload: new Uint8Array(reply(f.cmd, f.payload)) });
    setTimeout(() => {
      const e = new Event("inputreport");
      e.data = new DataView(out.buffer);
      this.dispatchEvent(e);
    }, 1);
  }
}

const device = new FakeDevice();
const hid = new EventTarget();
hid.getDevices = async () => [device];
hid.requestDevice = async () => [device];
Object.defineProperty(navigator, "hid", { value: hid, configurable: true });
