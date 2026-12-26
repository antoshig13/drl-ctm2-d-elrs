#include "crsf/crsf_router.h"

#include "crsf/receiver_device.h"
#include "crsf/telemetry_queue.h"

static crsf_router_outputs_t router_outputs;
static telemetry_queue_t telemetry;

void crsf_router_init(const crsf_router_outputs_t *outputs)
{
    router_outputs = *outputs;
    telemetry_queue_init(&telemetry);
}

void crsf_router_send_to_transmitter(const uint8_t *frame)
{
    telemetry_queue_push(&telemetry, frame);
}

bool crsf_router_next_for_transmitter(uint8_t frame[CRSF_MAX_FRAME_SIZE])
{
    return telemetry_queue_pop(&telemetry, frame);
}

static bool is_addressed_to(const uint8_t *frame, crsf_address_t address)
{
    return crsf_frame_is_extended(frame) && frame[CRSF_OFFSET_DESTINATION] == address;
}

void crsf_router_from_transmitter(const uint8_t *frame)
{
    const bool is_for_receiver = is_addressed_to(frame, CRSF_ADDRESS_RECEIVER);

    if (is_for_receiver && frame[CRSF_OFFSET_TYPE] == CRSF_TYPE_FIRMWARE_UPDATE)
    {
        router_outputs.on_firmware_update(frame);
        return;
    }
    if (is_for_receiver || is_addressed_to(frame, CRSF_ADDRESS_BROADCAST))
    {
        receiver_device_handle(frame, crsf_router_send_to_transmitter);
    }
    if (!is_for_receiver)
    {
        router_outputs.send_to_flight_controller(frame);
    }
}

void crsf_router_from_flight_controller(const uint8_t *frame)
{
    if (frame[CRSF_OFFSET_TYPE] == CRSF_TYPE_HEARTBEAT || receiver_device_handle_setup_command(frame))
    {
        return;
    }

    const bool is_for_receiver = is_addressed_to(frame, CRSF_ADDRESS_RECEIVER);
    if (is_for_receiver || is_addressed_to(frame, CRSF_ADDRESS_BROADCAST))
    {
        receiver_device_handle(frame, router_outputs.send_to_flight_controller);
    }
    if (!is_for_receiver)
    {
        crsf_router_send_to_transmitter(frame);
    }
}
