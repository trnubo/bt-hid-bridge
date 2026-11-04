#ifndef APP_APP_H
#define APP_APP_H

#include <stdbool.h>

// One-time init after the platform (clocks, stdio, CYW43, USB) is up.
void app_init(void);

// Called every main-loop iteration. Must not block.
void app_task(void);

#endif
