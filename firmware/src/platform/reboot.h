#ifndef PLATFORM_REBOOT_H
#define PLATFORM_REBOOT_H

#include <stdbool.h>

// Reboots now: normally (watchdog) or into the UF2 bootloader. Does not return.
void platform_reboot(bool bootsel) __attribute__((noreturn));

#endif
