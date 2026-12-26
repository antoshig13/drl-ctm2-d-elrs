/* Finds CRSF frames in a byte stream. */
#ifndef CRSF_PARSER_H
#define CRSF_PARSER_H

#include <stdbool.h>
#include <stdint.h>

#include "crsf/crsf_frame.h"

typedef struct
{
    uint8_t frame[CRSF_MAX_FRAME_SIZE];
    uint8_t length;
} crsf_parser_t;

void crsf_parser_init(crsf_parser_t *parser);

/*
 * True when this byte completes a valid frame. The frame stays in parser->frame
 * until the next byte is pushed.
 */
bool crsf_parser_push(crsf_parser_t *parser, uint8_t byte);

#endif
