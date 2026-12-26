#include "link/clock_error.h"

#include <stdlib.h>
#include <string.h>

#define MILLION 1000000

/* The internal oscillator is better than this. */
#define INITIAL_UNCERTAINTY_PPM 30000
#define RELIABLE_UNCERTAINTY_PPM 4000

/* The clock changes a little with the temperature. */
#define LASTING_UNCERTAINTY_PPM 200
#define LONGEST_MEASUREMENT_US 2000000U

/* How late a packet may be noticed. */
#define JITTER_US 50

/* The number of intervals is clear while it is known to this part of one. */
#define MAX_AMBIGUITY_PPM 400000

#define MIN_FITTING_PACKETS 2U
#define MAX_MISFITS 3U

void clock_error_init(clock_error_t *error)
{
    memset(error, 0, sizeof(*error));
    error->uncertainty_ppm = INITIAL_UNCERTAINTY_PPM;
}

void clock_error_forget_packets(clock_error_t *error)
{
    error->has_first_packet = false;
}

static void start_from_packet(clock_error_t *error, uint32_t received_at_us)
{
    error->first_packet_us = received_at_us;
    error->has_first_packet = true;
}

static uint32_t count_intervals(const clock_error_t *error, uint32_t elapsed_us, uint32_t interval_us)
{
    const uint32_t measured_interval_us =
        interval_us + (uint32_t)((int64_t)interval_us * error->error_ppm / MILLION);

    return (elapsed_us + measured_interval_us / 2U) / measured_interval_us;
}

/* Packets that do not fit are noise, unless there are many: then the first ones were. */
static void add_misfit(clock_error_t *error, uint32_t received_at_us)
{
    error->misfits++;
    if (error->misfits > MAX_MISFITS)
    {
        clock_error_init(error);
        start_from_packet(error, received_at_us);
    }
}

static void add_measurement(clock_error_t *error, int32_t error_ppm, int32_t uncertainty_ppm)
{
    error->misfits = 0;
    if (error->fitting_packets < MIN_FITTING_PACKETS)
    {
        error->fitting_packets++;
    }
    if (uncertainty_ppm < error->uncertainty_ppm)
    {
        error->error_ppm = error_ppm;
        error->uncertainty_ppm = uncertainty_ppm;
    }
}

static bool is_reliable(const clock_error_t *error)
{
    return error->fitting_packets >= MIN_FITTING_PACKETS && error->uncertainty_ppm <= RELIABLE_UNCERTAINTY_PPM;
}

bool clock_error_on_packet(clock_error_t *error, uint32_t received_at_us, uint32_t interval_us)
{
    const uint32_t elapsed_us = received_at_us - error->first_packet_us;
    const uint32_t intervals = count_intervals(error, elapsed_us, interval_us);

    if (!error->has_first_packet || (int64_t)intervals * error->uncertainty_ppm > MAX_AMBIGUITY_PPM)
    {
        start_from_packet(error, received_at_us);
        return is_reliable(error);
    }
    if (intervals == 0U)
    {
        add_misfit(error, received_at_us);
        return is_reliable(error);
    }

    const int64_t expected_us = (int64_t)intervals * interval_us;
    const int32_t error_ppm = (int32_t)((elapsed_us - expected_us) * MILLION / expected_us);
    const int32_t uncertainty_ppm = (int32_t)((int64_t)JITTER_US * MILLION / expected_us);

    if (abs(error_ppm - error->error_ppm) > error->uncertainty_ppm + uncertainty_ppm)
    {
        add_misfit(error, received_at_us);
        return is_reliable(error);
    }
    add_measurement(error, error_ppm, uncertainty_ppm);
    if (elapsed_us > LONGEST_MEASUREMENT_US)
    {
        error->uncertainty_ppm = LASTING_UNCERTAINTY_PPM;
        start_from_packet(error, received_at_us);
    }
    return is_reliable(error);
}
