#include "link/phase_lock.h"

#include <stdlib.h>

#include "drivers/hop_timer.h"

#define ERROR_SMOOTHING_SHIFT 2U
#define DRIFT_SMOOTHING_SHIFT 4U
#define SETTLED_ERROR_US 100
#define SETTLED_DRIFT_US 10
#define STEADY_DRIFT_US 5
#define SLOTS_PER_FREQUENCY_STEP 8U

void phase_lock_init(phase_lock_t *lock, bool is_clock_inaccurate)
{
    lock->slots_per_frequency_step = is_clock_inaccurate ? 1U : SLOTS_PER_FREQUENCY_STEP;
    low_pass_filter_init(&lock->error_us, ERROR_SMOOTHING_SHIFT);
    low_pass_filter_init(&lock->drift_us, DRIFT_SMOOTHING_SHIFT);
    low_pass_filter_set(&lock->drift_us, 0);
    phase_lock_restart(lock);
}

static void forget_events(phase_lock_t *lock)
{
    lock->has_slot_end = false;
    lock->has_packet = false;
}

void phase_lock_restart(phase_lock_t *lock)
{
    forget_events(lock);
    lock->previous_error_us = 0;
    low_pass_filter_set(&lock->error_us, 0);
}

void phase_lock_on_packet(phase_lock_t *lock, uint32_t expected_slot_end_us)
{
    lock->expected_slot_end_us = expected_slot_end_us;
    lock->has_packet = true;
}

void phase_lock_on_slot_end(phase_lock_t *lock, uint32_t now_us)
{
    lock->slot_end_us = now_us;
    lock->has_slot_end = true;
}

static void correct_frequency(int32_t error_us)
{
    if (error_us > 0)
    {
        hop_timer_lengthen_period();
    }
    else if (error_us < 0)
    {
        hop_timer_shorten_period();
    }
}

void phase_lock_correct(phase_lock_t *lock, phase_lock_mode_t mode, uint8_t nonce)
{
    if (lock->has_packet && lock->has_slot_end)
    {
        const int32_t error_us = (int32_t)(lock->expected_slot_end_us - lock->slot_end_us);
        const int32_t smooth_error_us = low_pass_filter_update(&lock->error_us, error_us);

        low_pass_filter_update(&lock->drift_us, error_us - lock->previous_error_us);
        lock->previous_error_us = error_us;

        if (mode == PHASE_LOCK_LOCKED && nonce % lock->slots_per_frequency_step == 0U)
        {
            correct_frequency(smooth_error_us);
        }
        hop_timer_shift_phase(mode == PHASE_LOCK_ACQUIRING ? error_us >> 1 : smooth_error_us >> 2);
    }
    forget_events(lock);
}

bool phase_lock_is_settled(const phase_lock_t *lock)
{
    return abs(lock->drift_us.value) <= SETTLED_DRIFT_US && abs(lock->error_us.value) < SETTLED_ERROR_US;
}

bool phase_lock_is_steady(const phase_lock_t *lock)
{
    return abs(lock->drift_us.value) <= STEADY_DRIFT_US;
}
