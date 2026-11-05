// The BOOTSEL button, read while the firmware runs (M7 offline controls).
// It shares the flash chip-select line, so reading it briefly takes that
// line over with interrupts off (~50 us) from RAM. Poll it, don't spin on it.
#ifndef PLATFORM_BOOTSEL_H
#define PLATFORM_BOOTSEL_H

#include <stdbool.h>

bool bootsel_pressed(void);

#endif
