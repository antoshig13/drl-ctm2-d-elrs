/*
 * Frames of DRL's "Dan" protocol, which the receiver and the EC on the flight
 * controller board speak:
 *
 *   0xBA, payload length u16, opcode, destination, source, payload, crc u16
 *
 * Numbers are little endian. After the start byte, 0xDA goes before every byte
 * that is 0xBA or 0xDA. The checksum covers everything between the start byte
 * and itself, without those extra bytes.
 */
#ifndef EC_DAN_FRAME_H
#define EC_DAN_FRAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DAN_MAX_PAYLOAD 200U /* the limit of the original receiver */
#define DAN_MAX_CONTENT (DAN_MAX_PAYLOAD + 7U)
#define DAN_ENCODED_SIZE(payload_length) (1U + 2U * ((payload_length) + 7U))

typedef struct
{
    uint8_t opcode;
    uint8_t destination;
    uint8_t source;
    uint16_t length;
    const uint8_t *payload;
} dan_frame_t;

typedef struct
{
    uint8_t content[DAN_MAX_CONTENT];
    uint16_t count;
    bool is_in_frame;
    bool is_escaped;
} dan_parser_t;

uint16_t dan_crc(const uint8_t *data, size_t length);

/* The buffer needs DAN_ENCODED_SIZE(frame->length) bytes. Returns how many were used. */
size_t dan_encode(const dan_frame_t *frame, uint8_t *encoded);

void dan_parser_init(dan_parser_t *parser);

/* True when this byte completes a valid frame. Its payload stays valid until the next byte. */
bool dan_parser_push(dan_parser_t *parser, uint8_t byte, dan_frame_t *frame);

#endif
