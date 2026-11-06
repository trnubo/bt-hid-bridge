#include "core/proto_payload.h"

#include <string.h>

#include "core/proto.h"

// Copies at most `width` bytes of `s` and zero-pads to `width`.
static void put_fixed_str(uint8_t *out, const char *s, size_t width) {
    memset(out, 0, width);
    if (s == NULL) return;
    size_t n = strlen(s);
    memcpy(out, s, n < width ? n : width);
}

size_t proto_info_encode(const proto_info_t *info, uint8_t *out) {
    out[0] = (uint8_t)PROTO_VERSION;
    out[1] = info->fw_major;
    out[2] = info->fw_minor;
    out[3] = info->fw_patch;
    proto_put_u16(out + 4, info->build_flags);
    put_fixed_str(out + 6, info->git, PROTO_INFO_GIT_LEN);
    put_fixed_str(out + 6 + PROTO_INFO_GIT_LEN, info->board, PROTO_INFO_BOARD_LEN);
    uint8_t *v = out + 6 + PROTO_INFO_GIT_LEN + PROTO_INFO_BOARD_LEN;
    memcpy(v, info->btstack, 3);
    memcpy(v + 3, info->cyw43, 3);
    proto_put_u16(v + 6, info->ctrl_hci_revision);
    proto_put_u16(v + 8, info->ctrl_lmp_subversion);
    return PROTO_INFO_SIZE;
}

size_t proto_status_encode(const proto_status_t *st, uint8_t *out) {
    out[0] = st->flags;
    out[1] = st->protocol_if0;
    out[2] = st->protocol_if1;
    out[3] = st->leds;
    out[4] = st->reset_reason;
    out[5] = 0; // reserved
    const uint32_t words[] = {
        st->uptime_s,       st->reports_in, st->reports_out, st->reports_dropped,
        st->cfg_rx,         st->cfg_tx,     st->cfg_errors,  st->events_dropped,
        st->reset_chip_raw, st->reset_wd_raw, st->wakeups,     st->boot_protocol_sets,
    };
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        proto_put_u32(out + 6 + 4 * i, words[i]);
    }
    out[54] = st->devices;
    out[55] = st->bt_state;
    out[56] = st->pairing_state;
    return PROTO_STATUS_SIZE;
}

size_t proto_stats_encode(const proto_stats_t *st, uint8_t *out) {
    proto_put_u32(out + 0, st->window_ms);
    proto_put_u32(out + 4, st->loops);
    proto_put_u32(out + 8, st->loop_max_us);
    proto_put_u32(out + 12, st->reports_ignored);
    out[16] = st->kbq_max;
    out[17] = st->busy_pct;
    uint8_t n = st->slots < PROTO_STATS_SLOTS_MAX ? st->slots : (uint8_t)PROTO_STATS_SLOTS_MAX;
    out[18] = n;
    proto_put_u32(out + 19, st->rate_limited);
    for (size_t i = 0; i < n; i++) {
        uint8_t *p = out + PROTO_STATS_HEADER + PROTO_STATS_SLOT_SIZE * i;
        p[0] = st->slot[i].kind;
        proto_put_u32(p + 1, st->slot[i].reports);
    }
    return PROTO_STATS_HEADER + PROTO_STATS_SLOT_SIZE * (size_t)n;
}

size_t proto_log_encode(uint8_t level, bool more, const char *text, size_t len, uint8_t *out) {
    if (len > PROTO_LOG_TEXT_MAX) len = PROTO_LOG_TEXT_MAX;
    out[0] = level;
    out[1] = more ? (uint8_t)PROTO_LOG_FLAG_MORE : 0u;
    memcpy(out + 2, text, len);
    return 2u + len;
}
