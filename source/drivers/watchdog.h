/* Resets the receiver when the main loop stops calling watchdog_feed(). */
#ifndef DRIVERS_WATCHDOG_H
#define DRIVERS_WATCHDOG_H

#include <stdint.h>

void watchdog_start(uint32_t timeout_ms);
/*
 * Leave at least 10 ms between two calls. The watchdog takes 2 to 3 of its 1 ms
 * clock periods to accept one, and starts over when another one comes meanwhile.
 */
void watchdog_feed(void);

#endif
