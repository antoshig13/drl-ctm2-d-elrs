/*
 * Sending half of the ELRS "stubborn" protocol. A package is repeated until the
 * other side flips its confirm bit.
 */
#ifndef ELRS_STUBBORN_SENDER_H
#define ELRS_STUBBORN_SENDER_H

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    SENDER_IDLE,
    SENDER_PENDING,
    SENDER_SENDING,
    SENDER_WAITING_FOR_LAST_CONFIRM,
    SENDER_RESYNCHRONISING,
} stubborn_sender_state_t;

typedef struct
{
    const uint8_t *message;
    uint8_t length;
    uint8_t offset;
    uint8_t last_payload_length;
    uint8_t current_package;
    uint8_t resync_index;
    bool expected_confirm;
    uint16_t missed_confirms;
    uint16_t max_missed_confirms;
    stubborn_sender_state_t state;
} stubborn_sender_t;

void stubborn_sender_init(stubborn_sender_t *sender, uint8_t resync_index);

/* Changing the resync index drops the message that is being sent. */
void stubborn_sender_set_resync_index(stubborn_sender_t *sender, uint8_t resync_index);

/* Adapts the patience of the sender to how often it gets to send. */
void stubborn_sender_set_telemetry_rate(stubborn_sender_t *sender, uint8_t telemetry_ratio, uint8_t burst);

bool stubborn_sender_is_idle(const stubborn_sender_t *sender);

/* The message must stay unchanged until the sender is idle again. */
void stubborn_sender_start(stubborn_sender_t *sender, const uint8_t *message, uint8_t length);

/* Fills the payload and returns the package index to send with it. */
uint8_t stubborn_sender_next_payload(stubborn_sender_t *sender, uint8_t *payload, uint8_t max_length);

void stubborn_sender_on_confirm(stubborn_sender_t *sender, bool confirm);

#endif
