/*
 * Clock tree: the FLL multiplies 32.768 kHz to 72 MHz.
 *
 * That comes from the crystal if it is already running, and otherwise from the
 * internal oscillator. The internal one is within 2 %, which is enough for the
 * serial ports. The radio link needs its exact error, which is measured against
 * the radio's oscillator (reference_clock.h) or else the transmitter's clock.
 */
#ifndef DRIVERS_CLOCK_H
#define DRIVERS_CLOCK_H

#include <stdbool.h>

/* 32768 Hz * 2197 */
#define CLOCK_CORE_HZ 71991296U
#define CLOCK_BUS_HZ (CLOCK_CORE_HZ / 2U)

/* Returns whether the crystal is used. Does not wait for one that has to start first. */
bool clock_init(void);

/* Whether the crystal has moved since the last call. It may start late. */
bool clock_is_crystal_ticking(void);

#endif
