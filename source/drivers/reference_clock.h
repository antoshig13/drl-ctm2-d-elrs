/*
 * Measures the chip's own clock against the 32 MHz oscillator of the radio,
 * which is also connected to PTA18 (EXTAL0).
 *
 * The radio supplies that oscillator and may stop it, so nothing runs from it.
 * Without it there is no measurement, and everything else goes on.
 */
#ifndef DRIVERS_REFERENCE_CLOCK_H
#define DRIVERS_REFERENCE_CLOCK_H

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    REFERENCE_CLOCK_OFF, /* not started, or given up */
    REFERENCE_CLOCK_SEARCHING,
    REFERENCE_CLOCK_FOUND,
} reference_clock_state_t;

/* Call this when the radio is ready. */
void reference_clock_start(void);

/* Call about once per millisecond. Returns whether there is news: a measurement or a new state. */
bool reference_clock_poll(void);

reference_clock_state_t reference_clock_state(void);

/* Positive when the chip's clock runs fast. Valid while the reference is found. */
int32_t reference_clock_error_ppm(void);

#endif
