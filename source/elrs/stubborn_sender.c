#include "elrs/stubborn_sender.h"

#include <string.h>

#define FIRST_PACKAGE 1U
#define FINAL_PACKAGE 0U
#define RETRIES_BEFORE_RESYNC 20U
#define DEFAULT_MAX_MISSED_CONFIRMS 80U

static void reset(stubborn_sender_t *sender)
{
    sender->offset = 0;
    sender->last_payload_length = 0;
    sender->current_package = FIRST_PACKAGE;
    sender->expected_confirm = true;
    sender->missed_confirms = 0;
    sender->max_missed_confirms = DEFAULT_MAX_MISSED_CONFIRMS;
    sender->state = SENDER_IDLE;
}

void stubborn_sender_init(stubborn_sender_t *sender, uint8_t resync_index)
{
    sender->message = NULL;
    sender->length = 0;
    sender->resync_index = resync_index;
    reset(sender);
}

void stubborn_sender_set_resync_index(stubborn_sender_t *sender, uint8_t resync_index)
{
    if (sender->resync_index != resync_index)
    {
        sender->resync_index = resync_index;
        reset(sender);
    }
}

void stubborn_sender_set_telemetry_rate(stubborn_sender_t *sender, uint8_t telemetry_ratio, uint8_t burst)
{
    const uint32_t packets_between_sends = (uint32_t)telemetry_ratio * (1U + burst) / burst;

    sender->max_missed_confirms = (uint16_t)(packets_between_sends * RETRIES_BEFORE_RESYNC);
}

bool stubborn_sender_is_idle(const stubborn_sender_t *sender)
{
    return sender->state == SENDER_IDLE;
}

void stubborn_sender_start(stubborn_sender_t *sender, const uint8_t *message, uint8_t length)
{
    sender->message = message;
    sender->length = length;
    sender->offset = 0;
    sender->current_package = FIRST_PACKAGE;
    sender->missed_confirms = 0;
    sender->state = SENDER_PENDING;
}

static uint8_t fill_payload(stubborn_sender_t *sender, uint8_t *payload, uint8_t max_length)
{
    const uint8_t remaining = sender->length - sender->offset;
    const uint8_t length = remaining < max_length ? remaining : max_length;
    const bool is_last = sender->offset + length >= sender->length;

    memcpy(payload, &sender->message[sender->offset], length);
    sender->last_payload_length = length;

    /* A one-package message needs a separate final package, see on_payload_confirmed(). */
    return is_last && sender->current_package > FIRST_PACKAGE ? FINAL_PACKAGE : sender->current_package;
}

uint8_t stubborn_sender_next_payload(stubborn_sender_t *sender, uint8_t *payload, uint8_t max_length)
{
    sender->last_payload_length = 0;
    switch (sender->state)
    {
    case SENDER_RESYNCHRONISING:
        return sender->resync_index;
    case SENDER_PENDING:
        sender->state = SENDER_SENDING; /* from now on the package can be confirmed */
        return fill_payload(sender, payload, max_length);
    case SENDER_SENDING:
        return fill_payload(sender, payload, max_length);
    default:
        return FINAL_PACKAGE;
    }
}

static void on_missed_confirm(stubborn_sender_t *sender, bool confirm)
{
    sender->missed_confirms++;
    if (sender->missed_confirms > sender->max_missed_confirms)
    {
        sender->expected_confirm = !confirm;
        sender->state = SENDER_RESYNCHRONISING;
    }
}

static void on_payload_confirmed(stubborn_sender_t *sender)
{
    sender->offset += sender->last_payload_length;
    if (sender->offset >= sender->length)
    {
        /* The receiver only completes a message on a final package that is not the first. */
        sender->state = sender->current_package == FIRST_PACKAGE ? SENDER_WAITING_FOR_LAST_CONFIRM : SENDER_IDLE;
    }
    sender->current_package++;
    sender->expected_confirm = !sender->expected_confirm;
    sender->missed_confirms = 0;
}

void stubborn_sender_on_confirm(stubborn_sender_t *sender, bool confirm)
{
    const bool is_confirmed = confirm == sender->expected_confirm;

    switch (sender->state)
    {
    case SENDER_SENDING:
        if (is_confirmed)
        {
            on_payload_confirmed(sender);
        }
        else
        {
            on_missed_confirm(sender, confirm);
        }
        break;
    case SENDER_WAITING_FOR_LAST_CONFIRM:
    case SENDER_RESYNCHRONISING:
        if (is_confirmed)
        {
            sender->state = SENDER_IDLE;
            sender->expected_confirm = !confirm;
        }
        else if (sender->state == SENDER_WAITING_FOR_LAST_CONFIRM)
        {
            on_missed_confirm(sender, confirm);
        }
        break;
    default:
        break;
    }
}
