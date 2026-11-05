#include "app/app.h"
#include "core/log.h"
#include "hardware/watchdog.h"
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"
#include "platform/reset_reason.h"
#include "platform/status_led.h"
#include "tusb.h"

// Long enough for the slowest main-loop iteration (flash writes in later
// milestones stall for tens of ms), short enough to recover quickly.
#define WATCHDOG_TIMEOUT_MS 2000u

static uint32_t clock_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

int main(void) {
    reset_reason_capture(); // before watchdog_enable()
    stdio_init_all();
    log_init(app_log_sink, clock_ms);

    LOG_INFO("bt-hid-bridge %s (%s) reset=%s chip=0x%08lx wd=0x%lx", BRIDGE_VERSION,
             BRIDGE_GIT_HASH, reset_reason_name(reset_reason_get()),
             (unsigned long)reset_reason_raw(),
             (unsigned long)reset_reason_watchdog_raw());

    // Initialises the CYW43 and BTstack (with BTstack linked in).
    // Wi-Fi is never enabled.
    bool cyw43_ok = cyw43_arch_init() == 0;
    if (!cyw43_ok) {
        LOG_ERROR("cyw43_arch_init failed");
    }
    status_led_init(cyw43_ok);

    tud_init(0);
    app_init(cyw43_ok);
    watchdog_enable(WATCHDOG_TIMEOUT_MS, true);
    LOG_INFO("init done");

    for (;;) {
        uint32_t start = time_us_32();
        cyw43_arch_poll();
        tud_task();
        app_task();
        watchdog_update();
        app_loop_record(time_us_32() - start);
        // Sleep (WFE) until the CYW43 has work, or 1 ms: USB events wait at
        // most one USB frame. Saves power, most of all during USB suspend.
        if (!tud_task_event_ready()) cyw43_arch_wait_for_work_until(make_timeout_time_ms(1));
    }
}
