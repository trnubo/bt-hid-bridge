#!/usr/bin/env python3
"""Generate a C header from test_vectors.json for the host unit tests.

Usage: gen_c_vectors.py <test_vectors.json> <output.h>
"""
import json
import sys


def c_bytes(hexstr):
    data = bytes.fromhex(hexstr)
    if not data:
        return "{0}", 0
    return "{" + ", ".join(f"0x{b:02x}" for b in data) + "}", len(data)


def c_str(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def emit_array(out, ctype, name, rows):
    out.append(f"static const {ctype} {name}[] = {{")
    out.extend(f"    {{{row}}}," for row in rows)
    out.append("};")
    out.append(f"#define {name.upper()}_COUNT (sizeof {name} / sizeof {name}[0])")
    out.append("")


def bytes_field(hexstr):
    arr, n = c_bytes(hexstr)
    return f"{arr}, {n}"


def main():
    src, dst = sys.argv[1], sys.argv[2]
    with open(src) as f:
        v = json.load(f)

    out = [
        "// Generated from protocol/test_vectors.json by gen_c_vectors.py. Do not edit.",
        "#ifndef TEST_VECTORS_H",
        "#define TEST_VECTORS_H",
        "#include <stdbool.h>",
        "#include <stddef.h>",
        "#include <stdint.h>",
        f"#define TV_PROTOCOL_VERSION {v['protocol_version']}",
        "",
        "typedef struct { const char *name; uint8_t type, cmd, seq, status;"
        " uint8_t payload[59]; size_t payload_len; uint8_t bytes[64]; size_t bytes_len; } tv_frame_t;",
        "typedef struct { const char *name; uint8_t bytes[64]; size_t len; const char *error; } tv_decode_error_t;",
        "typedef struct { const char *name; uint8_t fw[3]; uint16_t build_flags; const char *git;"
        " const char *board; uint8_t btstack[3], cyw43[3]; uint16_t ctrl_hci_revision, ctrl_lmp_subversion;"
        " uint8_t payload[59]; size_t len; } tv_info_t;",
        "typedef struct { const char *name; uint8_t flags, protocol_if0, protocol_if1, leds, reset_reason;"
        " uint32_t words[12]; uint8_t devices, bt_state, pairing_state; uint8_t payload[59]; size_t len; }"
        " tv_status_t;",
        "typedef struct { const char *name; uint8_t force_6kro; uint16_t classic_supervision_ms,"
        " ble_supervision_ms; uint8_t log_level, classic_led_mode, classic_reconnect, report_protocol, apple_fn_mode, magic_mouse_scroll, magic_mouse_middle; uint8_t payload[59]; size_t len; }"
        " tv_settings_t;",
        "typedef struct { const char *name; uint8_t request[59]; size_t request_len; uint8_t status;"
        " uint8_t echo[59]; size_t echo_len; } tv_set_setting_t;",
        "typedef struct { const char *name; uint8_t level; bool more; const char *text;"
        " uint8_t payload[59]; size_t len; } tv_log_t;",
        "typedef struct { const char *name; uint8_t request[59]; size_t request_len; uint8_t status; } tv_inject_t;",
        "typedef struct { const char *name; uint8_t addr[6]; uint8_t atype; uint32_t cod; int8_t rssi;"
        " const char *text;"
        " uint8_t payload[59]; size_t len; } tv_scan_result_t;",
        "typedef struct { const char *name; uint32_t window_ms, loops, loop_max_us, reports_ignored;"
        " uint8_t kbq_max, busy_pct, slots; uint32_t rate_limited; uint8_t kinds[8]; uint32_t reports[8];"
        " uint8_t payload[59]; size_t len; }"
        " tv_stats_t;",
        "typedef struct { const char *name; uint8_t addr[6]; uint32_t passkey; uint8_t payload[59]; size_t len; }"
        " tv_passkey_t;",
        "typedef struct { const char *name; uint8_t addr[6]; const char *pin; uint8_t payload[59]; size_t len; }"
        " tv_pin_t;",
        "typedef struct { const char *name; uint8_t addr[6]; uint8_t state, status, slot; uint8_t payload[59];"
        " size_t len; } tv_device_state_t;",
        "typedef struct { const char *name; uint8_t total, index; uint8_t addr[6]; uint8_t atype; uint32_t cod;"
        " uint8_t flags;"
        " uint8_t slot; uint8_t battery; uint16_t battery_age; uint8_t security, key_size, mm;"
        " const char *text; uint8_t payload[59];"
        " size_t len; } tv_device_entry_t;",
        "typedef struct { const char *name; uint8_t addr[6]; uint8_t level; bool charging;"
        " uint8_t payload[59]; size_t len; } tv_battery_t;",
        "typedef struct { const char *name; uint8_t cmd; uint8_t timeout_s;"
        " uint8_t payload[59]; size_t len; } tv_presence_t;",
        "",
    ]

    emit_array(out, "tv_frame_t", "tv_frames", [
        f"{c_str(f['name'])}, {f['type']}, {f['cmd']}, {f['seq']}, {f['status']}, "
        f"{bytes_field(f['payload'])}, {bytes_field(f['bytes'])}"
        for f in v["frames"]])
    emit_array(out, "tv_decode_error_t", "tv_decode_errors", [
        f"{c_str(e['name'])}, {bytes_field(e['bytes'])}, {c_str(e['error'])}"
        for e in v["decode_errors"]])
    emit_array(out, "tv_info_t", "tv_infos", [
        f"{c_str(i['name'])}, {{{', '.join(map(str, i['fw']))}}}, {i['build_flags']}, "
        f"{c_str(i['git'])}, {c_str(i['board'])}, {{{', '.join(map(str, i['btstack']))}}}, "
        f"{{{', '.join(map(str, i['cyw43']))}}}, {i['ctrl_hci_revision']}, {i['ctrl_lmp_subversion']}, "
        f"{bytes_field(i['payload'])}"
        for i in v["info"]])
    words = ["uptime_s", "reports_in", "reports_out", "reports_dropped", "cfg_rx", "cfg_tx",
             "cfg_errors", "events_dropped", "reset_chip_raw", "reset_wd_raw", "wakeups",
             "boot_protocol_sets"]
    emit_array(out, "tv_status_t", "tv_statuses", [
        f"{c_str(s['name'])}, {s['flags']}, {s['protocol_if0']}, {s['protocol_if1']}, "
        f"{s['leds']}, {s['reset_reason']}, "
        f"{{{', '.join(f'{s[w]}u' for w in words)}}}, {s['devices']}, {s['bt_state']}, "
        f"{s['pairing_state']}, {bytes_field(s['payload'])}"
        for s in v["status"]])
    emit_array(out, "tv_settings_t", "tv_settings", [
        f"{c_str(s['name'])}, {s['values']['force_6kro']}, {s['values']['classic_supervision_ms']}, "
        f"{s['values']['ble_supervision_ms']}, {s['values']['log_level']}, "
        f"{s['values']['classic_led_mode']}, {s['values']['classic_reconnect']}, "
        f"{s['values']['report_protocol']}, {s['values']['apple_fn_mode']}, "
        f"{s['values']['magic_mouse_scroll']}, {s['values']['magic_mouse_middle']}, "
        f"{bytes_field(s['payload'])}"
        for s in v["settings"]])
    emit_array(out, "tv_set_setting_t", "tv_set_settings", [
        f"{c_str(s['name'])}, {bytes_field(s['request'])}, {s['status']}, {bytes_field(s['echo'])}"
        for s in v["set_setting"]])
    emit_array(out, "tv_log_t", "tv_logs", [
        f"{c_str(entry['name'])}, {entry['level']}, {'true' if entry['more'] else 'false'}, "
        f"{c_str(entry['text'])}, {bytes_field(entry['payload'])}"
        for entry in v["log"]])

    def stats_row(e):
        kinds = [sl["kind"] for sl in e["slot"]] or [0]
        reports = [f"{sl['reports']}u" for sl in e["slot"]] or ["0u"]
        return (f"{c_str(e['name'])}, {e['window_ms']}u, {e['loops']}u, {e['loop_max_us']}u, "
                f"{e['reports_ignored']}u, {e['kbq_max']}, {e['busy_pct']}, {len(e['slot'])}, "
                f"{e['rate_limited']}u, "
                f"{{{', '.join(map(str, kinds))}}}, {{{', '.join(reports)}}}, "
                f"{bytes_field(e['payload'])}")

    emit_array(out, "tv_stats_t", "tv_stats", [stats_row(e) for e in v["stats"]])

    emit_array(out, "tv_inject_t", "tv_injects", [
        f"{c_str(i['name'])}, {bytes_field(i['request'])}, {i['status']}"
        for i in v["inject"]])

    def addr(h):
        return c_bytes(h)[0]

    emit_array(out, "tv_scan_result_t", "tv_scan_results", [
        f"{c_str(e['name'])}, {addr(e['addr'])}, {e['atype']}, {e['cod']}u, {e['rssi']}, "
        f"{c_str(e['text'])}, "
        f"{bytes_field(e['payload'])}" for e in v["scan_result"]])
    emit_array(out, "tv_passkey_t", "tv_passkeys", [
        f"{c_str(e['name'])}, {addr(e['addr'])}, {e['passkey']}u, {bytes_field(e['payload'])}"
        for e in v["passkey"]])
    emit_array(out, "tv_pin_t", "tv_pins", [
        f"{c_str(e['name'])}, {addr(e['addr'])}, {c_str(e['pin'])}, {bytes_field(e['payload'])}"
        for e in v["pin"]])
    emit_array(out, "tv_device_state_t", "tv_device_states", [
        f"{c_str(e['name'])}, {addr(e['addr'])}, {e['state']}, {e['status']}, {e['slot']}, "
        f"{bytes_field(e['payload'])}" for e in v["device_state"]])
    emit_array(out, "tv_device_entry_t", "tv_device_entries", [
        f"{c_str(e['name'])}, {e['total']}, {e['index']}, {addr(e['addr'])}, {e['atype']}, {e['cod']}u, "
        f"{e['flags']}, {e['slot']}, {e['battery']}, {e['battery_age']}, {e['security']}, "
        f"{e['key_size']}, {e['mm']}, {c_str(e['text'])}, "
        f"{bytes_field(e['payload'])}" for e in v["device_entry"]])
    emit_array(out, "tv_battery_t", "tv_batteries", [
        f"{c_str(e['name'])}, {addr(e['addr'])}, {e['level']}, {'true' if e['charging'] else 'false'}, "
        f"{bytes_field(e['payload'])}" for e in v["battery"]])
    emit_array(out, "tv_presence_t", "tv_presences", [
        f"{c_str(e['name'])}, {e['cmd']}, {e['timeout_s']}, {bytes_field(e['payload'])}"
        for e in v["presence"]])

    out.append("#endif")
    with open(dst, "w") as f:
        f.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
