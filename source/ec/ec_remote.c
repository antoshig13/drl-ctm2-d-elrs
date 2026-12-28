#include "ec/ec_remote.h"

#include <string.h>

#include "ec/ec_settings.h"

enum
{
    REQUEST_SET = 0x12,
    RESPONSE_RESULT = 0x91,
};

#define SET_LENGTH 4U
#define SETTING_NONE 0U

typedef struct
{
    uint8_t last_set[SET_LENGTH]; /* zeros before the first one */
    bool is_waiting;              /* for the EC */
    ec_result_t result;           /* of the last SET, once nothing is waited for */
    uint8_t listener;             /* the CRSF address that asked last */
} ec_remote_t;

static ec_remote_t remote;

void ec_remote_init(void)
{
    memset(&remote, 0, sizeof(remote));
}

static void send_result(uint8_t number, ec_result_t result, void (*reply)(const uint8_t *frame))
{
    const led_state_t leds = ec_settings_leds();
    const uint8_t payload[] = {RESPONSE_RESULT, number, (uint8_t)result, leds.color, !leds.is_off};
    uint8_t frame[CRSF_MAX_FRAME_SIZE];

    crsf_frame_build_extended(frame, CRSF_TYPE_PRIVATE, remote.listener, CRSF_ADDRESS_RECEIVER, payload,
                              sizeof(payload));
    reply(frame);
}

static void handle_set(const uint8_t *payload, bool is_armed, uint32_t now_ms)
{
    if (memcmp(payload, remote.last_set, SET_LENGTH) != 0)
    {
        memcpy(remote.last_set, payload, SET_LENGTH);
        remote.result = ec_settings_request((ec_setting_t)payload[2], payload[3], is_armed, now_ms);
        remote.is_waiting = remote.result == EC_RESULT_OK;
    }
}

bool ec_remote_handle(const uint8_t *frame, bool is_armed, uint32_t now_ms, void (*reply)(const uint8_t *frame))
{
    const uint8_t *payload = &frame[CRSF_OFFSET_EXTENDED_PAYLOAD];
    const uint8_t length = crsf_frame_extended_payload_length(frame);

    if (length == 0U || payload[0] != REQUEST_SET)
    {
        return false;
    }
    if (length < SET_LENGTH)
    {
        return true;
    }
    remote.listener = frame[CRSF_OFFSET_ORIGIN];
    if (payload[2] == SETTING_NONE)
    {
        send_result(payload[1], EC_RESULT_OK, reply);
        return true;
    }
    handle_set(payload, is_armed, now_ms);
    if (!remote.is_waiting)
    {
        send_result(remote.last_set[1], remote.result, reply);
    }
    return true;
}

void ec_remote_poll(void (*reply)(const uint8_t *frame))
{
    if (remote.is_waiting && !ec_settings_is_busy())
    {
        remote.is_waiting = false;
        remote.result = ec_settings_result();
        send_result(remote.last_set[1], remote.result, reply);
    }
}
