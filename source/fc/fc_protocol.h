/* Protocols of the flight controller port. The order is part of the stored settings. */
#ifndef FC_PROTOCOL_H
#define FC_PROTOCOL_H

typedef enum
{
    FC_PROTOCOL_CRSF,
    FC_PROTOCOL_INVERTED_CRSF,
    FC_PROTOCOL_SBUS,
    FC_PROTOCOL_INVERTED_SBUS,
    FC_PROTOCOL_COUNT,
} fc_protocol_t;

#endif
