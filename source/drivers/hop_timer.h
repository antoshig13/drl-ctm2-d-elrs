/*
 * The timer that keeps the receiver in step with the transmitter.
 *
 * It fires twice per packet: at the end of a packet slot, when the radio has to
 * hop or send, and in the middle of the next one. The slot end always comes
 * first after a start. Both callbacks run in interrupt context.
 */
#ifndef DRIVERS_HOP_TIMER_H
#define DRIVERS_HOP_TIMER_H

#include <stdint.h>

typedef struct
{
    void (*on_slot_end)(void);
    void (*on_slot_middle)(void);
} hop_timer_events_t;

void hop_timer_init(const hop_timer_events_t *events);

/* Only while the timer is stopped. */
void hop_timer_set_interval(uint32_t interval_us);

void hop_timer_start(void);
void hop_timer_stop(void);

/* Makes up for a receiver clock that runs too fast (positive) or too slowly. */
void hop_timer_set_clock_error(int32_t error_ppm);

/* Moves the next slot once, limited to a quarter of the interval. */
void hop_timer_shift_phase(int32_t shift_us);

/* Makes every slot a fraction of a microsecond longer or shorter. */
void hop_timer_lengthen_period(void);
void hop_timer_shorten_period(void);
void hop_timer_reset_period(void);

#endif
