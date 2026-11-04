// libFuzzer harness: everything the host can send us over USB.
//   - config interface OUT reports -> proto_decode -> cmd_handle (settings parser)
//   - LED output reports on interfaces 0 and 1 -> usb_state_on_led_report
#include <stddef.h>
#include <stdint.h>

#include "core/cmd.h"
#include "core/frame_queue.h"
#include "core/hid_reports.h"
#include "core/proto.h"
#include "core/usb_state.h"

static void get_info(proto_info_t *info) {
    info->git = "fuzz";
    info->board = "host";
}

static void get_status(proto_status_t *st) {
    (void)st;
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

    // First byte picks the path so one corpus covers both.
    const uint8_t selector = data[0];
    data++;
    size--;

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
    const cmd_env_t env = {get_info, get_status, reboot, subscribe, changed, &settings};
    proto_frame_t req;
    proto_frame_t resp;
    if (proto_decode(data, size, &req) == PROTO_OK && cmd_handle(&env, &req, &resp)) {
        static frame_queue_t q;
        (void)fq_push_response(&q, &resp);
        fq_pop(&q);
    }
    return 0;
}
