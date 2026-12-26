#include "drivers/hop_timer.h"

#include <stdbool.h>

#include "board/interrupt_priorities.h"
#include "device/MK22F51212.h"
#include "drivers/clock.h"

/* PIT channels 0 and 1 belong to time.c. */
#define HOP_CHANNEL (PIT->CHANNEL[2])

/* Lets the interrupt that starts the timer finish first. */
#define START_DELAY_US 20U

/* Same step as the ELRS receivers use, 0.2 us. */
#define PERIOD_STEP_TICKS ((int32_t)(CLOCK_BUS_HZ / 5000000U))

typedef struct
{
    hop_timer_events_t events;
    uint32_t interval_us;
    int32_t clock_error_ppm;
    int32_t half_interval_ticks;
    int32_t period_correction_ticks;
    int32_t phase_shift_ticks;
    bool is_running;
    bool is_slot_end_next;
} hop_timer_t;

static hop_timer_t timer;

static int32_t ticks_from_us(int32_t us)
{
    return (int32_t)((int64_t)us * CLOCK_BUS_HZ / 1000000);
}

static int32_t clamp(int32_t value, int32_t limit)
{
    if (value > limit)
    {
        return limit;
    }
    return value < -limit ? -limit : value;
}

void hop_timer_init(const hop_timer_events_t *events)
{
    timer.events = *events;
    SIM->SCGC6 |= SIM_SCGC6_PIT_MASK;
    NVIC_SetPriority(PIT2_IRQn, IRQ_PRIORITY_LINK);
    NVIC_EnableIRQ(PIT2_IRQn);
}

static void update_half_interval(void)
{
    const int32_t nominal_ticks = ticks_from_us((int32_t)timer.interval_us) / 2;

    timer.half_interval_ticks = nominal_ticks + (int32_t)((int64_t)nominal_ticks * timer.clock_error_ppm / 1000000);
}

void hop_timer_set_interval(uint32_t interval_us)
{
    timer.interval_us = interval_us;
    update_half_interval();
}

void hop_timer_set_clock_error(int32_t error_ppm)
{
    timer.clock_error_ppm = error_ppm;
    update_half_interval();
}

void hop_timer_start(void)
{
    if (timer.is_running)
    {
        return;
    }
    timer.is_running = true;
    timer.is_slot_end_next = true;
    timer.phase_shift_ticks = 0;
    HOP_CHANNEL.LDVAL = (uint32_t)ticks_from_us(START_DELAY_US);
    HOP_CHANNEL.TFLG = PIT_TFLG_TIF_MASK;
    HOP_CHANNEL.TCTRL = PIT_TCTRL_TIE_MASK | PIT_TCTRL_TEN_MASK;
}

void hop_timer_stop(void)
{
    timer.is_running = false;
    HOP_CHANNEL.TCTRL = 0;
    HOP_CHANNEL.TFLG = PIT_TFLG_TIF_MASK;
    NVIC_ClearPendingIRQ(PIT2_IRQn);
}

void hop_timer_shift_phase(int32_t shift_us)
{
    timer.phase_shift_ticks = clamp(ticks_from_us(shift_us), timer.half_interval_ticks / 2);
}

void hop_timer_lengthen_period(void)
{
    timer.period_correction_ticks += PERIOD_STEP_TICKS;
}

void hop_timer_shorten_period(void)
{
    timer.period_correction_ticks -= PERIOD_STEP_TICKS;
}

void hop_timer_reset_period(void)
{
    timer.period_correction_ticks = 0;
}

/*
 * The counter has already started the next period with the previous length.
 * Restart it with the wanted length, minus the time that has passed since.
 */
static void set_running_period(int32_t period_ticks)
{
    const int32_t elapsed_ticks = (int32_t)(HOP_CHANNEL.LDVAL - HOP_CHANNEL.CVAL);

    HOP_CHANNEL.TCTRL = PIT_TCTRL_TIE_MASK;
    HOP_CHANNEL.LDVAL = (uint32_t)(period_ticks - elapsed_ticks - 1);
    HOP_CHANNEL.TCTRL = PIT_TCTRL_TIE_MASK | PIT_TCTRL_TEN_MASK;
}

void PIT2_IRQHandler(void)
{
    const int32_t half_period_ticks = timer.half_interval_ticks + timer.period_correction_ticks;

    HOP_CHANNEL.TFLG = PIT_TFLG_TIF_MASK;
    if (!timer.is_running)
    {
        return;
    }

    if (timer.is_slot_end_next)
    {
        set_running_period(half_period_ticks + timer.phase_shift_ticks);
        timer.phase_shift_ticks = 0;
        timer.is_slot_end_next = false;
        timer.events.on_slot_end();
    }
    else
    {
        set_running_period(half_period_ticks);
        timer.is_slot_end_next = true;
        timer.events.on_slot_middle();
    }
}
