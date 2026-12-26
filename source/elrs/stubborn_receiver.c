#include "elrs/stubborn_receiver.h"

#include <string.h>

#define FIRST_PACKAGE 1U
#define FINAL_PACKAGE 0U

static void expect_new_message(stubborn_receiver_t *receiver)
{
    receiver->expected_package = FIRST_PACKAGE;
    receiver->received_length = 0;
}

void stubborn_receiver_init(stubborn_receiver_t *receiver, uint8_t *buffer, uint8_t capacity, uint8_t resync_index)
{
    receiver->buffer = buffer;
    receiver->capacity = capacity;
    receiver->resync_index = resync_index;
    receiver->is_complete = false;
    stubborn_receiver_reset(receiver);
}

void stubborn_receiver_reset(stubborn_receiver_t *receiver)
{
    expect_new_message(receiver);
    receiver->confirm = false;
}

static bool is_mid_message(const stubborn_receiver_t *receiver)
{
    return receiver->expected_package > FIRST_PACKAGE;
}

static void store_payload(stubborn_receiver_t *receiver, const uint8_t *payload, uint8_t length)
{
    const uint8_t space = receiver->capacity - receiver->received_length;
    const uint8_t stored = length < space ? length : space;

    memcpy(&receiver->buffer[receiver->received_length], payload, stored);
    receiver->received_length += stored;
    receiver->expected_package++;
    receiver->confirm = !receiver->confirm;
}

void stubborn_receiver_accept(stubborn_receiver_t *receiver, uint8_t package_index, const uint8_t *payload,
                              uint8_t length)
{
    if (package_index == receiver->resync_index)
    {
        expect_new_message(receiver);
        receiver->is_complete = false;
        receiver->confirm = !receiver->confirm;
        return;
    }

    if (receiver->is_complete)
    {
        return; /* the previous message is still in use, so do not confirm */
    }

    if (package_index == FINAL_PACKAGE && is_mid_message(receiver))
    {
        store_payload(receiver, payload, length);
        receiver->is_complete = true;
    }
    else if (package_index == receiver->expected_package)
    {
        store_payload(receiver, payload, length);
    }
    else if (package_index == FIRST_PACKAGE && is_mid_message(receiver))
    {
        expect_new_message(receiver); /* the sender restarted */
        store_payload(receiver, payload, length);
    }
}

bool stubborn_receiver_has_message(const stubborn_receiver_t *receiver)
{
    return receiver->is_complete;
}

void stubborn_receiver_release(stubborn_receiver_t *receiver)
{
    if (receiver->is_complete)
    {
        expect_new_message(receiver);
        receiver->is_complete = false;
    }
}
