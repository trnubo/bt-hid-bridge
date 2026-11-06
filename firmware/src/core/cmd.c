#include "core/cmd.h"

static proto_st_t do_get_info(const cmd_env_t *env, proto_frame_t *resp) {
    proto_info_t info = {0};
    env->get_info(&info);
    resp->len = (uint8_t)proto_info_encode(&info, resp->payload);
    return PROTO_ST_OK;
}

static proto_st_t do_get_status(const cmd_env_t *env, proto_frame_t *resp) {
    proto_status_t st = {0};
    env->get_status(&st);
    resp->len = (uint8_t)proto_status_encode(&st, resp->payload);
    return PROTO_ST_OK;
}

static proto_st_t do_get_stats(const cmd_env_t *env, const proto_frame_t *req,
                               proto_frame_t *resp) {
    if (req->len > 1u) return PROTO_ST_BAD_LENGTH;
    uint8_t flags = req->len == 1u ? req->payload[0] : 0u;
    if ((flags & ~PROTO_STATS_FLAG_RESET) != 0u) return PROTO_ST_BAD_VALUE;
    if (env->get_stats == NULL) return PROTO_ST_UNSUPPORTED;
    proto_stats_t st = {0};
    env->get_stats(&st, (flags & PROTO_STATS_FLAG_RESET) != 0u);
    resp->len = (uint8_t)proto_stats_encode(&st, resp->payload);
    return PROTO_ST_OK;
}

static proto_st_t do_log_subscribe(const cmd_env_t *env, const proto_frame_t *req) {
    if (req->len != 1u) return PROTO_ST_BAD_LENGTH;
    if (req->payload[0] > 1u) return PROTO_ST_BAD_VALUE;
    env->set_log_subscribed(req->payload[0] == 1u);
    return PROTO_ST_OK;
}

static proto_st_t do_set_setting(const cmd_env_t *env, const proto_frame_t *req,
                                 proto_frame_t *resp) {
    // [id][size][value...]
    if (req->len < 2u || req->payload[1] != req->len - 2u) return PROTO_ST_BAD_LENGTH;
    uint8_t id = req->payload[0];
    proto_st_t st = settings_set(env->settings, id, req->payload + 2, req->payload[1]);
    if (st != PROTO_ST_OK) return st;
    env->setting_changed(id);
    // Echo the stored value.
    resp->len = (uint8_t)settings_encode_one(env->settings, id, resp->payload,
                                             PROTO_PAYLOAD_MAX);
    return PROTO_ST_OK;
}

static proto_st_t do_bt(const cmd_bt_t *bt, const proto_frame_t *req, proto_frame_t *resp) {
    if (bt == NULL) return PROTO_ST_UNSUPPORTED;
    switch (req->cmd) {
    case PROTO_CMD_SCAN_START:
        return req->len == 1u ? bt->scan_start(req->payload[0]) : PROTO_ST_BAD_LENGTH;
    case PROTO_CMD_SCAN_STOP:
        return req->len == 0u ? bt->scan_stop() : PROTO_ST_BAD_LENGTH;
    case PROTO_CMD_PAIR:
        // [addr] (address type as seen in the last scan), [addr][atype] or
        // [addr][atype][flags].
        if (req->len == 6u) return bt->pair(req->payload, 0xFFu, 0);
        if (req->len == 7u) return bt->pair(req->payload, req->payload[6], 0);
        if (req->len != 8u) return PROTO_ST_BAD_LENGTH;
        if ((req->payload[7] & ~PROTO_PAIR_ALLOW_LEGACY) != 0u) return PROTO_ST_BAD_VALUE;
        return bt->pair(req->payload, req->payload[6], req->payload[7]);
    case PROTO_CMD_FORGET:
        return req->len == 6u ? bt->forget(req->payload) : PROTO_ST_BAD_LENGTH;
    case PROTO_CMD_LIST_DEVICES: {
        if (req->len != 1u) return PROTO_ST_BAD_LENGTH;
        size_t n = 0;
        proto_st_t st = bt->list_device(req->payload[0], resp->payload, &n);
        resp->len = (uint8_t)n;
        return st;
    }
    default:
        return PROTO_ST_UNKNOWN_CMD;
    }
}

static proto_st_t dispatch(const cmd_env_t *env, const proto_frame_t *req,
                           proto_frame_t *resp) {
    switch (req->cmd) {
    case PROTO_CMD_GET_INFO:
        return req->len == 0u ? do_get_info(env, resp) : PROTO_ST_BAD_LENGTH;
    case PROTO_CMD_GET_STATUS:
        return req->len == 0u ? do_get_status(env, resp) : PROTO_ST_BAD_LENGTH;
    case PROTO_CMD_LOG_SUBSCRIBE:
        return do_log_subscribe(env, req);
    case PROTO_CMD_REBOOT:
    case PROTO_CMD_REBOOT_BOOTSEL:
        if (req->len != 0u) return PROTO_ST_BAD_LENGTH;
        env->request_reboot(req->cmd == PROTO_CMD_REBOOT_BOOTSEL);
        return PROTO_ST_OK;
    case PROTO_CMD_FACTORY_RESET:
        if (req->len != 0u) return PROTO_ST_BAD_LENGTH;
        if (env->factory_reset == NULL) return PROTO_ST_UNSUPPORTED;
        env->factory_reset();
        env->request_reboot(false);
        return PROTO_ST_OK;
    case PROTO_CMD_GET_SETTINGS:
        if (req->len != 0u) return PROTO_ST_BAD_LENGTH;
        resp->len = (uint8_t)settings_encode_all(env->settings, resp->payload,
                                                 PROTO_PAYLOAD_MAX);
        return PROTO_ST_OK;
    case PROTO_CMD_SET_SETTING:
        return do_set_setting(env, req, resp);
    case PROTO_CMD_GET_STATS:
        return do_get_stats(env, req, resp);
    case PROTO_CMD_INJECT: {
        if (env->inject == NULL) return PROTO_ST_UNSUPPORTED;
        size_t n = 0;
        proto_st_t st = env->inject(req->payload, req->len, resp->payload, &n);
        resp->len = (uint8_t)n;
        return st;
    }
    case PROTO_CMD_SCAN_START:
    case PROTO_CMD_SCAN_STOP:
    case PROTO_CMD_PAIR:
    case PROTO_CMD_FORGET:
    case PROTO_CMD_LIST_DEVICES:
        return do_bt(env->bt, req, resp);
    default:
        return PROTO_ST_UNKNOWN_CMD;
    }
}

bool cmd_handle(const cmd_env_t *env, const proto_frame_t *req, proto_frame_t *resp) {
    if (req->type != PROTO_TYPE_REQUEST) return false;
    proto_response_init(resp, req, PROTO_ST_OK);
    proto_st_t st = dispatch(env, req, resp);
    if (st != PROTO_ST_OK) {
        resp->len = 0;
    }
    resp->status = (uint8_t)st;
    return true;
}
