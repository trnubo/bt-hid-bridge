// Latency test rig (LATENCY.md §5). One-byte commands over USB CDC:
//   P press (key relay on)  R release  E echo     -> 'K'
//   C calibrate the jig relay: "s <on_us> <off_us>" per cycle, then
//     "done <cycles> <timeouts>", then 'K'
//   V version line   S status line   B reboot into the USB bootloader
// A command acts the moment its byte is read, before anything else: the
// host brackets the press between writing the byte and reading 'K'. The main
// loop polls TinyUSB continuously (no 1 ms stdio poll in the way).
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "pico/bootrom.h"
#include "pico/rand.h"
#include "pico/stdlib.h"
#include "tusb.h"

#define PIN_KEY_LED 22   // key relay LED (through 220 ohm)
#define PIN_CAL_LED 20   // jig relay LED
#define PIN_CAL_SENSE 21 // jig relay output, pulled up: low while the relay conducts

#define AUTO_RELEASE_US 2000000u // a press longer than this means the host died
#define CAL_CYCLES 1000u
#define CAL_EDGE_TIMEOUT_US 10000u

static bool s_pressed;
static uint64_t s_pressed_at;
static uint32_t s_auto_releases;

static void out_pin(uint pin) {
    gpio_init(pin);
    gpio_put(pin, 0);
    gpio_set_dir(pin, GPIO_OUT);
    gpio_set_drive_strength(pin, GPIO_DRIVE_STRENGTH_12MA);
    gpio_set_slew_rate(pin, GPIO_SLEW_RATE_FAST);
}

static void write_bytes(const char *s, size_t n) {
    while (n > 0) {
        uint32_t done = tud_cdc_write(s, (uint32_t)n);
        s += done;
        n -= done;
        tud_cdc_write_flush();
        if (n > 0) tud_task(); // buffer full: let it drain
    }
}

static void ack(void) {
    tud_cdc_write_char('K');
    tud_cdc_write_flush();
}

static void line(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void line(const char *fmt, ...) {
    char buf[96];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n > 0) write_bytes(buf, (size_t)n < sizeof buf ? (size_t)n : sizeof buf - 1);
}

// Keeps USB alive while waiting (calibration gaps).
static void wait_us_serviced(uint32_t us) {
    uint64_t end = time_us_64() + us;
    while (time_us_64() < end) tud_task();
}

// Drives the jig LED to `on` and returns the microseconds until the sense
// input follows (-1 on timeout). Interrupts are off for the measurement only.
static int32_t edge_us(bool on) {
    uint32_t irq = save_and_disable_interrupts();
    uint32_t t0 = time_us_32();
    gpio_put(PIN_CAL_LED, on);
    bool want = !on; // sense is low while the relay conducts
    int32_t result = -1;
    for (;;) {
        uint32_t dt = time_us_32() - t0;
        if (gpio_get(PIN_CAL_SENSE) == want) {
            result = (int32_t)dt;
            break;
        }
        if (dt > CAL_EDGE_TIMEOUT_US) break;
    }
    restore_interrupts(irq);
    return result;
}

static void calibrate(void) {
    uint32_t timeouts = 0;
    gpio_put(PIN_CAL_LED, 0);
    wait_us_serviced(20000);
    for (uint32_t i = 0; i < CAL_CYCLES; i++) {
        wait_us_serviced(5000u + get_rand_32() % 20000u); // random gaps: no aliasing
        int32_t on = edge_us(true);
        wait_us_serviced(2000u + get_rand_32() % 4000u);
        int32_t off = edge_us(false);
        if (on < 0 || off < 0) timeouts++;
        line("s %ld %ld\n", (long)on, (long)off);
    }
    gpio_put(PIN_CAL_LED, 0);
    line("done %lu %lu\n", (unsigned long)CAL_CYCLES, (unsigned long)timeouts);
    ack();
}

static void command(uint8_t c) {
    switch (c) {
    case 'P':
        gpio_put(PIN_KEY_LED, 1); // first: the host's bracket closes at 'K'
        s_pressed = true;
        s_pressed_at = time_us_64();
        ack();
        break;
    case 'R':
        gpio_put(PIN_KEY_LED, 0);
        s_pressed = false;
        ack();
        break;
    case 'E': ack(); break;
    case 'C': calibrate(); break;
    case 'V': line("latency-rig %s (%s)\n", RIG_VERSION, RIG_GIT_HASH); break;
    case 'S':
        line("pressed %d auto_releases %lu\n", s_pressed ? 1 : 0, (unsigned long)s_auto_releases);
        break;
    case 'B':
        gpio_put(PIN_KEY_LED, 0);
        ack();
        wait_us_serviced(100000); // let the 'K' go out
        reset_usb_boot(0, 0);
        break;
    default: break; // ignored (e.g. line endings from a terminal)
    }
}

int main(void) {
    out_pin(PIN_KEY_LED);
    out_pin(PIN_CAL_LED);
    gpio_init(PIN_CAL_SENSE);
    gpio_set_dir(PIN_CAL_SENSE, GPIO_IN);
    gpio_pull_up(PIN_CAL_SENSE); // the external 10k does the real work
    tusb_init();
    for (;;) {
        tud_task();
        while (tud_cdc_available()) {
            uint8_t c;
            if (tud_cdc_read(&c, 1) == 1) command(c);
        }
        if (s_pressed && time_us_64() - s_pressed_at > AUTO_RELEASE_US) {
            gpio_put(PIN_KEY_LED, 0);
            s_pressed = false;
            s_auto_releases++;
        }
    }
}
