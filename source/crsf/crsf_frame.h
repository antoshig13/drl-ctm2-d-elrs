/*
 * CRSF frames: [sync][size][type][payload...][crc8]
 *
 * "Extended" frames, type 0x28 and up, start their payload with a destination
 * and an origin address.
 */
#ifndef CRSF_FRAME_H
#define CRSF_FRAME_H

#include <stdbool.h>
#include <stdint.h>

#include "elrs/rc_channels.h"

#define CRSF_SYNC_BYTE 0xC8U
#define CRSF_MAX_FRAME_SIZE 64U
#define CRSF_FRAME_OVERHEAD 4U          /* sync, size, type, crc */
#define CRSF_EXTENDED_FRAME_OVERHEAD 6U /* and both addresses */
#define CRSF_MAX_EXTENDED_PAYLOAD (CRSF_MAX_FRAME_SIZE - CRSF_EXTENDED_FRAME_OVERHEAD)

/* Offsets into a frame. */
#define CRSF_OFFSET_SIZE 1U
#define CRSF_OFFSET_TYPE 2U
#define CRSF_OFFSET_PAYLOAD 3U
#define CRSF_OFFSET_DESTINATION 3U
#define CRSF_OFFSET_ORIGIN 4U
#define CRSF_OFFSET_EXTENDED_PAYLOAD 5U

typedef enum
{
    CRSF_TYPE_BATTERY = 0x08,
    CRSF_TYPE_HEARTBEAT = 0x0B,
    CRSF_TYPE_RPM = 0x0C,
    CRSF_TYPE_TEMPERATURE = 0x0D,
    CRSF_TYPE_CELLS = 0x0E,
    CRSF_TYPE_LINK_STATISTICS = 0x14,
    CRSF_TYPE_RC_CHANNELS = 0x16,
    CRSF_TYPE_DEVICE_PING = 0x28,
    CRSF_TYPE_DEVICE_INFO = 0x29,
    CRSF_TYPE_PARAMETER_ENTRY = 0x2B,
    CRSF_TYPE_PARAMETER_READ = 0x2C,
    CRSF_TYPE_PARAMETER_WRITE = 0x2D,
    CRSF_TYPE_COMMAND = 0x32,
    CRSF_TYPE_MSP_REQUEST = 0x7A,
    CRSF_TYPE_MSP_RESPONSE = 0x7B,
    CRSF_TYPE_MSP_WRITE = 0x7C,
    CRSF_TYPE_PRIVATE = 0x7E, /* updates, VTX and EC control of this firmware */
    CRSF_TYPE_ARDUPILOT = 0x80,
} crsf_type_t;

typedef enum
{
    CRSF_ADDRESS_BROADCAST = 0x00,
    CRSF_ADDRESS_FLIGHT_CONTROLLER = 0xC8,
    CRSF_ADDRESS_RADIO = 0xEA,
    CRSF_ADDRESS_RECEIVER = 0xEC,
    CRSF_ADDRESS_TRANSMITTER_MODULE = 0xEE,
    CRSF_ADDRESS_LUA_SCRIPT = 0xEF,
} crsf_address_t;

/* Size of the whole frame, including the sync and size bytes. */
uint8_t crsf_frame_size(const uint8_t *frame);
bool crsf_frame_is_extended(const uint8_t *frame);
uint8_t crsf_frame_extended_payload_length(const uint8_t *frame);

/* Whether the frame fits into the buffer and its checksum is right. */
bool crsf_frame_is_valid(const uint8_t *frame, uint8_t buffer_size);

/* Both return the size of the whole frame. The buffer needs CRSF_MAX_FRAME_SIZE bytes. */
uint8_t crsf_frame_build(uint8_t *frame, crsf_type_t type, const void *payload, uint8_t payload_length);
uint8_t crsf_frame_build_extended(uint8_t *frame, crsf_type_t type, uint8_t destination, uint8_t origin,
                                  const void *payload, uint8_t payload_length);

/* Sixteen 11-bit channels; SBUS uses the same packing. */
#define CRSF_PACKED_CHANNELS_SIZE 22U
void crsf_pack_channels(const uint16_t values[RC_CHANNEL_COUNT], uint8_t packed[CRSF_PACKED_CHANNELS_SIZE]);

#endif
