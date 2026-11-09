// WebHID transport and request/response client for the config interface
// (USB interface 2: vendor usage page 0xFF00, 64-byte reports, no report IDs).
import * as P from "./proto.js";

export class DeviceError extends Error {
  constructor(cmd, status) {
    super(`command 0x${cmd.toString(16).padStart(2, "0")} failed: ${P.STATUS_NAMES[status] || `status ${status}`}`);
    this.cmd = cmd;
    this.status = status;
  }
}

export const hidSupported = () => "hid" in navigator;

const FILTERS = [{ vendorId: P.VID, productId: P.PID, usagePage: P.CONFIG_USAGE_PAGE,
  usage: P.CONFIG_USAGE }];

// The config interface among the HIDDevices WebHID exposes (one per interface).
const isConfig = (d) => d.collections.some((c) => c.usagePage === P.CONFIG_USAGE_PAGE);

// A bridge already granted to this page (no prompt), if plugged in.
export async function grantedDevice() {
  const devices = await navigator.hid.getDevices();
  return devices.find((d) => d.vendorId === P.VID && d.productId === P.PID && isConfig(d)) || null;
}

// Asks the user to pick the bridge (must run from a user gesture).
export async function requestDevice() {
  const devices = await navigator.hid.requestDevice({ filters: FILTERS });
  return devices.find(isConfig) || null;
}

export class Client {
  constructor(device, { timeoutMs = 1500, onEvent = () => {}, onClose = () => {} } = {}) {
    this.device = device;
    this.timeoutMs = timeoutMs;
    this.onEvent = onEvent;
    this.onClose = onClose;
    this.seq = 0;
    this.pending = null; // {cmd, seq, resolve, reject, timer}
    this.queue = Promise.resolve(); // one request at a time (PROTOCOL.md)
    this._onReport = (e) => this._input(new Uint8Array(e.data.buffer, e.data.byteOffset, e.data.byteLength));
    this._onDisconnect = (e) => { if (e.device === this.device) this._closed(); };
  }

  async open() {
    if (!this.device.opened) await this.device.open();
    this.device.addEventListener("inputreport", this._onReport);
    navigator.hid.addEventListener("disconnect", this._onDisconnect);
  }

  async close() {
    this.device.removeEventListener("inputreport", this._onReport);
    navigator.hid.removeEventListener("disconnect", this._onDisconnect);
    if (this.device.opened) await this.device.close();
    this._fail(new Error("closed"));
  }

  _closed() {
    this.device.removeEventListener("inputreport", this._onReport);
    navigator.hid.removeEventListener("disconnect", this._onDisconnect);
    this._fail(new Error("bridge disconnected"));
    this.onClose();
  }

  _fail(err) {
    if (!this.pending) return;
    clearTimeout(this.pending.timer);
    this.pending.reject(err);
    this.pending = null;
  }

  _input(data) {
    let f;
    try {
      f = P.decodeFrame(data);
    } catch {
      return; // not a frame we understand
    }
    if (f.type === P.TYPE_EVENT) {
      this.onEvent(f);
      return;
    }
    const p = this.pending;
    // Stale responses (an earlier timed-out request) are skipped.
    if (f.type !== P.TYPE_RESPONSE || !p || f.seq !== p.seq || f.cmd !== p.cmd) return;
    clearTimeout(p.timer);
    this.pending = null;
    if (f.status !== 0) p.reject(new DeviceError(p.cmd, f.status));
    else p.resolve(f);
  }

  // Sends one request and resolves with the response frame.
  request(cmd, payload = new Uint8Array()) {
    const run = () => new Promise((resolve, reject) => {
      this.seq = (this.seq + 1) & 0xff;
      const seq = this.seq;
      const timer = setTimeout(() => {
        if (this.pending && this.pending.seq === seq) this.pending = null;
        reject(new Error(`no response to command 0x${cmd.toString(16)}`));
      }, P.PRESENCE_CMDS.includes(cmd) ? P.PRESENCE_WAIT_MS : this.timeoutMs);
      this.pending = { cmd, seq, resolve, reject, timer };
      const frame = P.encodeFrame({ type: P.TYPE_REQUEST, cmd, seq, payload });
      this.device.sendReport(0, frame).catch((e) => {
        clearTimeout(timer);
        this.pending = null;
        reject(e);
      });
    });
    const result = this.queue.then(run, run);
    this.queue = result.catch(() => {});
    return result;
  }

  async getInfo() { return P.decodeInfo((await this.request(P.CMD.GET_INFO)).payload); }
  async getStatus() { return P.decodeStatus((await this.request(P.CMD.GET_STATUS)).payload); }
  async getSettings() { return P.decodeSettings((await this.request(P.CMD.GET_SETTINGS)).payload); }

  async setSetting(name, value) {
    const r = await this.request(P.CMD.SET_SETTING, P.encodeSetting(name, value));
    return P.decodeSettings(r.payload)[name];
  }

  subscribeLogs(on) { return this.request(P.CMD.LOG_SUBSCRIBE, new Uint8Array([on ? 1 : 0])); }
  reboot(bootsel = false) { return this.request(bootsel ? P.CMD.REBOOT_BOOTSEL : P.CMD.REBOOT); }
  factoryReset() { return this.request(P.CMD.FACTORY_RESET); }
  scanStart(seconds) { return this.request(P.CMD.SCAN_START, new Uint8Array([seconds])); }
  scanStop() { return this.request(P.CMD.SCAN_STOP); }
  pair(addr, atype = null, allowLegacy = false) {
    return this.request(P.CMD.PAIR, P.encodePair(addr, atype, allowLegacy));
  }
  forget(addr) { return this.request(P.CMD.FORGET, addr); }

  async listDevices() {
    const first = P.decodeDeviceEntry((await this.request(P.CMD.LIST_DEVICES, new Uint8Array([0]))).payload);
    const out = first.addr ? [first] : [];
    for (let i = 1; i < first.total; i++) {
      out.push(P.decodeDeviceEntry((await this.request(P.CMD.LIST_DEVICES, new Uint8Array([i]))).payload));
    }
    return out;
  }
}
