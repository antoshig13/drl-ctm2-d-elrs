/*
 * CRSF frames waiting to be sent to the transmitter.
 *
 * The radio link is much slower than the flight controller. A newer value of the
 * same sensor therefore replaces the one still waiting, and answers for the
 * radio's Lua script overtake sensor data.
 */
#ifndef CRSF_TELEMETRY_QUEUE_H
#define CRSF_TELEMETRY_QUEUE_H

#include <stdbool.h>
#include <stdint.h>

#include "crsf/crsf_frame.h"

#define TELEMETRY_QUEUE_CAPACITY 12U

typedef struct
{
    uint8_t frames[TELEMETRY_QUEUE_CAPACITY][CRSF_MAX_FRAME_SIZE];
    uint8_t count; /* frames are ordered from oldest to newest */
} telemetry_queue_t;

void telemetry_queue_init(telemetry_queue_t *queue);

/* Drops the oldest frame when the queue is full. */
void telemetry_queue_push(telemetry_queue_t *queue, const uint8_t *frame);

/* False when the queue is empty. */
bool telemetry_queue_pop(telemetry_queue_t *queue, uint8_t frame[CRSF_MAX_FRAME_SIZE]);

#endif
