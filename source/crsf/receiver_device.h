/*
 * The receiver as seen from the radio: it answers the ELRS Lua script, which
 * shows it under "Other Devices", and accepts configuration commands.
 */
#ifndef CRSF_RECEIVER_DEVICE_H
#define CRSF_RECEIVER_DEVICE_H

#include <stdbool.h>
#include <stdint.h>

#include "elrs/uid.h"

/* How a frame gets back to where the request came from. */
typedef void (*crsf_send_t)(const uint8_t *frame);

typedef struct
{
    uint8_t fc_protocol;
    int8_t telemetry_power_dbm;
    uint8_t model_id;
    elrs_uid_t uid;
    bool has_radio_link;
} device_state_t;

/* What the device can ask the rest of the firmware to do. */
typedef struct
{
    device_state_t (*get_state)(void);
    void (*set_fc_protocol)(uint8_t protocol);
    void (*set_telemetry_power)(int8_t power_dbm);
    void (*set_model_id)(uint8_t model_id);
    void (*set_uid)(const elrs_uid_t *uid);
    void (*start_binding)(void);
} device_actions_t;

void receiver_device_init(const device_actions_t *actions);

/* Handles a valid extended frame that is addressed to the receiver or to everyone. */
void receiver_device_handle(const uint8_t *frame, crsf_send_t reply);

/*
 * Handles the setup commands of Betaflight and the Configurator, which use the
 * command type but no addresses. They are ignored while there is a radio link.
 * Returns false when the frame is something else.
 */
bool receiver_device_handle_setup_command(const uint8_t *frame);

#endif
