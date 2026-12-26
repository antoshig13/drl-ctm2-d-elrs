#include "ec/dan_frame.h"

#define START 0xBAU
#define ESCAPE 0xDAU
#define HEADER_SIZE 5U
#define CRC_SIZE 2U
#define CRC_POLYNOMIAL 0x1021U

/*
 * DRL's variant of CRC-16. The data byte is added at the bottom instead of the top,
 * so tables and tools for the usual variants give other results.
 */
static uint16_t crc_add(uint16_t crc, uint8_t byte)
{
    uint16_t top = crc & 0xFF00U;

    for (int bit = 0; bit < 8; bit++)
    {
        const bool is_top_bit_set = (top & 0x8000U) != 0U;

        top = (uint16_t)(top << 1);
        if (is_top_bit_set)
        {
            top ^= CRC_POLYNOMIAL;
        }
    }
    return (uint16_t)((uint16_t)(crc << 8 | byte) ^ top);
}

uint16_t dan_crc(const uint8_t *data, size_t length)
{
    uint16_t crc = 0;

    for (size_t i = 0; i < length; i++)
    {
        crc = crc_add(crc, data[i]);
    }
    return crc;
}

/* ---------------------------------------------------------------- encoding */

typedef struct
{
    uint8_t *encoded;
    size_t size;
    uint16_t crc;
} encoder_t;

static void put_raw(encoder_t *encoder, uint8_t byte)
{
    if (byte == START || byte == ESCAPE)
    {
        encoder->encoded[encoder->size++] = ESCAPE;
    }
    encoder->encoded[encoder->size++] = byte;
}

static void put(encoder_t *encoder, uint8_t byte)
{
    encoder->crc = crc_add(encoder->crc, byte);
    put_raw(encoder, byte);
}

size_t dan_encode(const dan_frame_t *frame, uint8_t *encoded)
{
    encoder_t encoder = {.encoded = encoded, .size = 1, .crc = 0};

    encoded[0] = START;
    put(&encoder, (uint8_t)frame->length);
    put(&encoder, (uint8_t)(frame->length >> 8));
    put(&encoder, frame->opcode);
    put(&encoder, frame->destination);
    put(&encoder, frame->source);
    for (uint16_t i = 0; i < frame->length; i++)
    {
        put(&encoder, frame->payload[i]);
    }

    const uint16_t crc = encoder.crc;
    put_raw(&encoder, (uint8_t)crc);
    put_raw(&encoder, (uint8_t)(crc >> 8));
    return encoder.size;
}

/* ---------------------------------------------------------------- decoding */

static uint16_t read_u16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | bytes[1] << 8);
}

void dan_parser_init(dan_parser_t *parser)
{
    parser->count = 0;
    parser->is_in_frame = false;
    parser->is_escaped = false;
}

static void start_frame(dan_parser_t *parser)
{
    dan_parser_init(parser);
    parser->is_in_frame = true;
}

static bool finish_frame(dan_parser_t *parser, uint16_t payload_length, dan_frame_t *frame)
{
    const uint8_t *content = parser->content;
    const uint16_t checked = HEADER_SIZE + payload_length;

    dan_parser_init(parser);
    *frame = (dan_frame_t){
        .length = payload_length,
        .opcode = content[2],
        .destination = content[3],
        .source = content[4],
        .payload = &content[HEADER_SIZE],
    };
    return dan_crc(content, checked) == read_u16(&content[checked]);
}

bool dan_parser_push(dan_parser_t *parser, uint8_t byte, dan_frame_t *frame)
{
    if (!parser->is_escaped && byte == START)
    {
        start_frame(parser);
        return false;
    }
    if (!parser->is_in_frame)
    {
        return false;
    }
    if (!parser->is_escaped && byte == ESCAPE)
    {
        parser->is_escaped = true;
        return false;
    }
    parser->is_escaped = false;
    parser->content[parser->count++] = byte;
    if (parser->count < HEADER_SIZE)
    {
        return false;
    }

    const uint16_t payload_length = read_u16(parser->content);
    if (payload_length > DAN_MAX_PAYLOAD)
    {
        dan_parser_init(parser);
        return false;
    }
    return parser->count == HEADER_SIZE + payload_length + CRC_SIZE && finish_frame(parser, payload_length, frame);
}
