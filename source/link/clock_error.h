/*
 * Measures how fast the receiver's clock runs, from the time between packets.
 *
 * The transmitter sends at exact intervals. Without its crystal the receiver's
 * clock can be off by more than the phase lock is able to follow. The longer
 * the time between two packets, the better the measurement, but the better the
 * clock has to be known already to tell how many intervals have passed.
 */
#ifndef LINK_CLOCK_ERROR_H
#define LINK_CLOCK_ERROR_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    int32_t error_ppm; /* positive when the clock runs fast */
    int32_t uncertainty_ppm;
    uint32_t first_packet_us;
    bool has_first_packet;
    uint8_t fitting_packets;
    uint8_t misfits;
} clock_error_t;

void clock_error_init(clock_error_t *error);

/* Call this when the interval changes; it keeps what is known about the clock. */
void clock_error_forget_packets(clock_error_t *error);

/* Returns whether error_ppm can be relied on. */
bool clock_error_on_packet(clock_error_t *error, uint32_t received_at_us, uint32_t interval_us);

#endif
