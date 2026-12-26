/* Channel values in CRSF units and the conversions used by the switch encodings. */
#ifndef ELRS_RC_CHANNELS_H
#define ELRS_RC_CHANNELS_H

#include <stdint.h>

#define RC_CHANNEL_COUNT 16U

#define RC_VALUE_MIN 172U  /*  988 us */
#define RC_VALUE_1000 191U /* 1000 us */
#define RC_VALUE_MID 992U  /* 1500 us */
#define RC_VALUE_2000 1792U
#define RC_VALUE_MAX 1811U    /* 2012 us */
#define RC_VALUE_UNSET 0xFFFFU /* this channel has not been received yet */

#define RC_10BIT_MAX 1023U

typedef struct
{
    uint16_t values[RC_CHANNEL_COUNT];
} rc_channels_t;

/* 0..1023 to the standard 988..2012 us range, rounded. */
uint16_t rc_from_10bit(uint16_t value);

/* 0..max to 1000..2000 us. */
uint16_t rc_from_steps(uint16_t value, uint16_t max);

/* The 6-position switch code, where 6 and 7 both mean centre. */
uint16_t rc_from_switch_code(uint8_t code);

uint16_t rc_from_bool(uint8_t is_high);

#endif
