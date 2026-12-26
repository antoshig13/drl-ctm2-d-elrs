/*
 * Receiving half of the ELRS "stubborn" protocol: a message is split into
 * numbered packages, and every accepted package flips a confirm bit that travels
 * back to the sender.
 */
#ifndef ELRS_STUBBORN_RECEIVER_H
#define ELRS_STUBBORN_RECEIVER_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    uint8_t *buffer;
    uint8_t capacity;
    uint8_t received_length;
    uint8_t expected_package;
    uint8_t resync_index;
    bool confirm;
    bool is_complete;
} stubborn_receiver_t;

void stubborn_receiver_init(stubborn_receiver_t *receiver, uint8_t *buffer, uint8_t capacity, uint8_t resync_index);
void stubborn_receiver_reset(stubborn_receiver_t *receiver);
void stubborn_receiver_accept(stubborn_receiver_t *receiver, uint8_t package_index, const uint8_t *payload,
                              uint8_t length);
bool stubborn_receiver_has_message(const stubborn_receiver_t *receiver);

/* Call after the message has been used, so that the next one can arrive. */
void stubborn_receiver_release(stubborn_receiver_t *receiver);

#endif
