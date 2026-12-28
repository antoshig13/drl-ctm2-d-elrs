#include "vtx/vtx_remote.h"

#include <string.h>

#include "config/user_config.h"
#include "vtx/vtx_control.h"

enum
{
    REQUEST_GET = 0x10,
    REQUEST_SET = 0x11,
    RESPONSE_STATUS = 0x90,
};

enum
{
    CHANGE_FREQUENCY = 1,
    CHANGE_POWER = 2,
    CHANGE_ON = 4,
};

enum
{
    FLAG_BUSY = 1,
    FLAG_ANSWERS = 2,
    FLAG_CONFIRMED = 4,
    FLAG_ON = 8,
    FLAG_TRANSMITTING = 16,
    FLAG_ARMED = 32,
    FLAG_POWER_CUT = 64,
};

/* "On" of a SET */
enum
{
    OUTPUT_OFF = 0,
    OUTPUT_ON = 1,
    OUTPUT_POWER_CUT = 2,
};

#define SET_LENGTH 7U

typedef struct
{
    uint8_t last_set[SET_LENGTH]; /* zeros before the first one */
    vtx_result_t refusal;         /* of the last SET, OK when it was accepted */
    uint8_t listener;             /* the CRSF address that asked last, 0 for nobody */
    bool was_busy;
} vtx_remote_t;

static vtx_remote_t remote;

void vtx_remote_init(void)
{
    memset(&remote, 0, sizeof(remote));
}

static uint8_t status_flags(const vtx_status_t *status, bool is_armed)
{
    return (uint8_t)((status->is_busy ? FLAG_BUSY : 0) | (status->is_answering ? FLAG_ANSWERS : 0) |
                     (status->is_confirmed ? FLAG_CONFIRMED : 0) | (status->setup.is_on ? FLAG_ON : 0) |
                     (status->is_transmitting ? FLAG_TRANSMITTING : 0) | (is_armed ? FLAG_ARMED : 0) |
                     (status->is_power_cut ? FLAG_POWER_CUT : 0));
}

static void send_status(bool is_armed, void (*reply)(const uint8_t *frame))
{
    const vtx_status_t status = vtx_control_status();
    const vtx_result_t result = remote.refusal != VTX_RESULT_OK ? remote.refusal : status.result;
    const uint8_t payload[] = {
        RESPONSE_STATUS,
        remote.last_set[1],
        (uint8_t)result,
        status_flags(&status, is_armed),
        (uint8_t)status.frequency_mhz,
        (uint8_t)(status.frequency_mhz >> 8),
        (uint8_t)(status.setup.power_level | USER_VTX_MAX_POWER_LEVEL << 4),
    };
    uint8_t frame[CRSF_MAX_FRAME_SIZE];

    crsf_frame_build_extended(frame, CRSF_TYPE_PRIVATE, remote.listener, CRSF_ADDRESS_RECEIVER, payload,
                              sizeof(payload));
    reply(frame);
}

static void handle_set(const uint8_t *payload, bool is_armed)
{
    const uint8_t what = payload[2];
    const vtx_change_t change = {
        .has_frequency = (what & CHANGE_FREQUENCY) != 0,
        .has_power = (what & CHANGE_POWER) != 0,
        .has_on = (what & CHANGE_ON) != 0,
        .values =
            {
                .frequency_mhz = (uint16_t)(payload[3] | payload[4] << 8),
                .power_level = payload[5],
                .is_on = payload[6] == OUTPUT_ON,
            },
        .cuts_power = (what & CHANGE_ON) != 0 && payload[6] == OUTPUT_POWER_CUT,
    };

    if (memcmp(payload, remote.last_set, SET_LENGTH) != 0)
    {
        memcpy(remote.last_set, payload, SET_LENGTH);
        remote.refusal = vtx_control_request(&change, is_armed);
    }
}

bool vtx_remote_handle(const uint8_t *frame, bool is_armed, void (*reply)(const uint8_t *frame))
{
    const uint8_t *payload = &frame[CRSF_OFFSET_EXTENDED_PAYLOAD];
    const uint8_t length = crsf_frame_extended_payload_length(frame);

    if (length == 0U || (payload[0] != REQUEST_GET && payload[0] != REQUEST_SET))
    {
        return false;
    }
    if (payload[0] == REQUEST_SET && length < SET_LENGTH)
    {
        return true;
    }
    if (payload[0] == REQUEST_SET)
    {
        handle_set(payload, is_armed);
    }
    remote.listener = frame[CRSF_OFFSET_ORIGIN];
    send_status(is_armed, reply);
    return true;
}

void vtx_remote_poll(bool is_armed, void (*reply)(const uint8_t *frame))
{
    const bool is_busy = vtx_control_status().is_busy;

    if (remote.was_busy && !is_busy && remote.listener != 0U)
    {
        send_status(is_armed, reply);
    }
    remote.was_busy = is_busy;
}
