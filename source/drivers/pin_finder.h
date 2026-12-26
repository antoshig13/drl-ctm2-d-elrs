/*
 * Finds the pin a signal is really connected to, by watching which of the
 * unused pins change whenever the signal does.
 */
#ifndef DRIVERS_PIN_FINDER_H
#define DRIVERS_PIN_FINDER_H

#include <stdint.h>

#define PIN_FINDER_PORT_COUNT 5U

typedef struct
{
    uint32_t ports[PIN_FINDER_PORT_COUNT]; /* one bit per pin, A to E */
} pin_levels_t;

/* Makes inputs of all pins without a function. Call after every other pin is set up. */
void pin_finder_init(void);

pin_levels_t pin_finder_read(void);

/* The signal was high for the first levels and low for the second. */
void pin_finder_compare(const pin_levels_t *while_high, const pin_levels_t *while_low);

/* The pins that have followed the signal every time, none before the first comparison. */
pin_levels_t pin_finder_candidates(void);

#endif
