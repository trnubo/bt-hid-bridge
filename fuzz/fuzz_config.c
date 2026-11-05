// libFuzzer harness: everything the host can send us over USB.
//   - config interface OUT reports -> proto_decode -> cmd_handle (settings parser)
//   - INJECT payloads -> inject_handle -> hub (merge, routing, wakeup)
//   - LED output reports on interfaces 0 and 1 -> usb_state_on_led_report
#include <stddef.h>
#include <stdint.h>

#include "core/cmd.h"
#include "core/frame_queue.h"
#include "core/hid_reports.h"
#include "core/inject.h"
#include "core/proto.h"
#include "core/usb_state.h"

static void get_info(proto_info_t *info) {
    info->git = "fuzz";
    info->board = "host";
}

static void get_status(proto_status_t *st) {
    (void)st;
}

static void get_stats(proto_stats_t *st, bool reset) {
    (void)reset;
    st->slots = PROTO_STATS_SLOTS_MAX;
}

static void reboot(bool bootsel) {
    (void)bootsel;
}

static void subscribe(bool on) {
    (void)on;
}

static void changed(uint8_t id) {
    (void)id;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size == 0) return 0;

    // First byte picks the path so one corpus covers all of them.
    const uint8_t selector = data[0];
    data++;
    size--;

    if (selector & 2u) {
        // A short INJECT script: [len][payload]... against one hub, then
        // drain every report the pipeline produces.
        static settings_t settings;
        static hub_t hub;
        static inject_t inj;
        settings_defaults(&settings);
        settings.force_6kro = (uint8_t)((selector >> 2) & 1u);
        hub_init(&hub, &settings, NULL);
        hub_usb_mount(&hub);
        if (selector & 8u) hub_usb_suspend(&hub, true);
        inject_init(&inj);
        uint8_t resp[PROTO_PAYLOAD_MAX];
        size_t resp_len;
        uint32_t now = 0;
        while (size > 0) {
            size_t n = data[0] < size - 1 ? data[0] : size - 1;
            (void)inject_handle(&inj, &hub, data + 1, n, resp, &resp_len, now);
            now += 500;
            inject_task(&inj, &hub, now);
            data += n + 1;
            size -= n + 1;
        }
        hub_usb_resume(&hub);
        hid_report_t rep;
        for (int i = 0; i < 64; i++) {
            bool any = false;
            for (uint8_t itf = 0; itf < 2; itf++) {
                if (hub_next_report(&hub, itf, &rep)) {
                    hub_report_sent(&hub, &rep);
                    any = true;
                }
            }
            if (!any) break;
        }
        return 0;
    }

    if (selector & 1u) {
        usb_state_t u;
        usb_state_init(&u);
        uint8_t iface = size > 0 ? data[0] % (HID_ITF_COUNT + 1u) : 0;
        uint8_t report_id = size > 1 ? data[1] : 0;
        size_t skip = size > 2 ? 2 : size;
        (void)usb_state_on_led_report(&u, iface, report_id, data + skip, size - skip);
        (void)usb_state_on_set_protocol(&u, iface, report_id);
        return 0;
    }

    settings_t settings;
    settings_defaults(&settings);
    const cmd_env_t env = {
        .get_info = get_info,
        .get_status = get_status,
        .get_stats = get_stats,
        .request_reboot = reboot,
        .set_log_subscribed = subscribe,
        .setting_changed = changed,
        .settings = &settings,
    };
    proto_frame_t req;
    proto_frame_t resp;
    if (proto_decode(data, size, &req) == PROTO_OK && cmd_handle(&env, &req, &resp)) {
        static frame_queue_t q;
        (void)fq_push_response(&q, &resp);
        fq_pop(&q);
    }
    return 0;
}
