/*
 * Aligns the hop timer with the packets that arrive, first quickly in phase,
 * then slowly in frequency.
 */
#ifndef LINK_PHASE_LOCK_H
#define LINK_PHASE_LOCK_H

#include <stdbool.h>
#include <stdint.h>

#include "link/low_pass_filter.h"

typedef enum
{
    PHASE_LOCK_ACQUIRING, /* follow the measured error quickly */
    PHASE_LOCK_TRACKING,  /* follow the filtered error */
    PHASE_LOCK_LOCKED,    /* also correct the timer frequency */
} phase_lock_mode_t;

typedef struct
{
    uint32_t slot_end_us;
    uint32_t expected_slot_end_us;
    bool has_slot_end;
    bool has_packet;
    int32_t previous_error_us;
    low_pass_filter_t error_us;
    low_pass_filter_t drift_us;
    uint8_t slots_per_frequency_step;
} phase_lock_t;

/* An inaccurate clock changes with the temperature, so its frequency is followed faster. */
void phase_lock_init(phase_lock_t *lock, bool is_clock_inaccurate);

/* Starts measuring again after a new sync packet. */
void phase_lock_restart(phase_lock_t *lock);

void phase_lock_on_packet(phase_lock_t *lock, uint32_t expected_slot_end_us);
void phase_lock_on_slot_end(phase_lock_t *lock, uint32_t now_us);

/* Applies the error measured in this slot, if there is one, to the hop timer. */
void phase_lock_correct(phase_lock_t *lock, phase_lock_mode_t mode, uint8_t nonce);

/* Whether the measurements are calm enough to call the link connected or locked. */
bool phase_lock_is_settled(const phase_lock_t *lock);
bool phase_lock_is_steady(const phase_lock_t *lock);

#endif
