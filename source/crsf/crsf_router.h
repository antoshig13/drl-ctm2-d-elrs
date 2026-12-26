/*
 * Passes CRSF frames between the transmitter, the flight controller and the
 * receiver itself, depending on their destination address.
 */
#ifndef CRSF_ROUTER_H
#define CRSF_ROUTER_H

#include <stdbool.h>
#include <stdint.h>

#include "crsf/crsf_frame.h"

typedef struct
{
    void (*send_to_flight_controller)(const uint8_t *frame);
    void (*on_firmware_update)(const uint8_t *frame);
} crsf_router_outputs_t;

void crsf_router_init(const crsf_router_outputs_t *outputs);

/* Both expect frames that passed crsf_frame_is_valid(). */
void crsf_router_from_transmitter(const uint8_t *frame);
void crsf_router_from_flight_controller(const uint8_t *frame);

/* Queues a frame for the transmitter. */
void crsf_router_send_to_transmitter(const uint8_t *frame);

/* Takes the next frame that is waiting for the transmitter. */
bool crsf_router_next_for_transmitter(uint8_t frame[CRSF_MAX_FRAME_SIZE]);

#endif
