/* Free-running time. Both counters wrap around; compare differences only. */
#ifndef DRIVERS_TIME_H
#define DRIVERS_TIME_H

#include <stdint.h>

void time_init(void);
uint32_t time_ms(void);
uint32_t time_us(void);
void time_delay_us(uint32_t duration_us);

#endif
