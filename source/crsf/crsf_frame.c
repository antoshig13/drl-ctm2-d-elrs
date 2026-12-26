#include "crsf/crsf_frame.h"

#include <string.h>

#include "elrs/crc.h"

#define BYTES_NOT_COUNTED_BY_SIZE 2U /* sync and size */
#define MIN_SIZE_FIELD 2U            /* type and crc */
#define ADDRESSES_LENGTH 2U
#define BITS_PER_CHANNEL 11U
#define CHANNEL_MASK 0x7FFU

uint8_t crsf_frame_size(const uint8_t *frame)
{
    return frame[CRSF_OFFSET_SIZE] + BYTES_NOT_COUNTED_BY_SIZE;
}

bool crsf_frame_is_extended(const uint8_t *frame)
{
    return frame[CRSF_OFFSET_TYPE] >= CRSF_TYPE_DEVICE_PING &&
           crsf_frame_size(frame) >= CRSF_EXTENDED_FRAME_OVERHEAD;
}

uint8_t crsf_frame_extended_payload_length(const uint8_t *frame)
{
    return crsf_frame_size(frame) - CRSF_EXTENDED_FRAME_OVERHEAD;
}

static uint8_t frame_crc(const uint8_t *frame)
{
    return crc8_dvb_s2(&frame[CRSF_OFFSET_TYPE], frame[CRSF_OFFSET_SIZE] - 1U);
}

bool crsf_frame_is_valid(const uint8_t *frame, uint8_t buffer_size)
{
    const uint8_t size_field = frame[CRSF_OFFSET_SIZE];

    return size_field >= MIN_SIZE_FIELD && size_field <= CRSF_MAX_FRAME_SIZE - BYTES_NOT_COUNTED_BY_SIZE &&
           crsf_frame_size(frame) <= buffer_size && frame[crsf_frame_size(frame) - 1U] == frame_crc(frame);
}

/* Completes a frame whose payload is already in place. */
static uint8_t finish_frame(uint8_t *frame, crsf_type_t type, uint8_t payload_length)
{
    const uint8_t size = payload_length + CRSF_FRAME_OVERHEAD;

    frame[0] = CRSF_SYNC_BYTE;
    frame[CRSF_OFFSET_SIZE] = size - BYTES_NOT_COUNTED_BY_SIZE;
    frame[CRSF_OFFSET_TYPE] = (uint8_t)type;
    frame[size - 1U] = frame_crc(frame);
    return size;
}

uint8_t crsf_frame_build(uint8_t *frame, crsf_type_t type, const void *payload, uint8_t payload_length)
{
    memcpy(&frame[CRSF_OFFSET_PAYLOAD], payload, payload_length);
    return finish_frame(frame, type, payload_length);
}

uint8_t crsf_frame_build_extended(uint8_t *frame, crsf_type_t type, uint8_t destination, uint8_t origin,
                                  const void *payload, uint8_t payload_length)
{
    frame[CRSF_OFFSET_DESTINATION] = destination;
    frame[CRSF_OFFSET_ORIGIN] = origin;
    memcpy(&frame[CRSF_OFFSET_EXTENDED_PAYLOAD], payload, payload_length);
    return finish_frame(frame, type, payload_length + ADDRESSES_LENGTH);
}

void crsf_pack_channels(const uint16_t values[RC_CHANNEL_COUNT], uint8_t packed[CRSF_PACKED_CHANNELS_SIZE])
{
    uint32_t bits = 0;
    unsigned bit_count = 0;
    unsigned byte_index = 0;

    for (unsigned channel = 0; channel < RC_CHANNEL_COUNT; channel++)
    {
        bits |= (uint32_t)(values[channel] & CHANNEL_MASK) << bit_count;
        bit_count += BITS_PER_CHANNEL;
        while (bit_count >= 8U)
        {
            packed[byte_index++] = (uint8_t)bits;
            bits >>= 8;
            bit_count -= 8U;
        }
    }
}
