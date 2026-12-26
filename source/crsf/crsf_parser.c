#include "crsf/crsf_parser.h"

#define MIN_FRAME_SIZE 4U
#define MIN_SIZE_FIELD 2U

void crsf_parser_init(crsf_parser_t *parser)
{
    parser->length = 0;
}

/* Betaflight's configuration commands start with the receiver address instead of the sync byte. */
static bool is_frame_start(uint8_t byte)
{
    return byte == CRSF_SYNC_BYTE || byte == CRSF_ADDRESS_RECEIVER;
}

static bool is_size_plausible(uint8_t size_field)
{
    return size_field >= MIN_SIZE_FIELD && size_field <= CRSF_MAX_FRAME_SIZE - 2U;
}

bool crsf_parser_push(crsf_parser_t *parser, uint8_t byte)
{
    if (parser->length == 0U && !is_frame_start(byte))
    {
        return false;
    }
    if (parser->length == CRSF_OFFSET_SIZE && !is_size_plausible(byte))
    {
        /* This may already be the start of the real frame. */
        parser->length = 0;
        return is_frame_start(byte) ? crsf_parser_push(parser, byte) : false;
    }

    parser->frame[parser->length++] = byte;
    if (parser->length < MIN_FRAME_SIZE || parser->length < crsf_frame_size(parser->frame))
    {
        return false;
    }

    parser->length = 0;
    return crsf_frame_is_valid(parser->frame, CRSF_MAX_FRAME_SIZE);
}
