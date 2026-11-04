#include "platform/reboot.h"

#include "hardware/watchdog.h"
#include "pico/bootrom.h"

void platform_reboot(bool bootsel) {
    if (bootsel) {
        // No activity LED (the Pico 2 W LED is on the CYW43), all BOOTSEL
        // interfaces enabled.
        rom_reset_usb_boot_extra(-1, 0, false);
    }
    watchdog_reboot(0, 0, 0);
    for (;;) {
        tight_loop_contents();
    }
}
