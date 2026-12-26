#include "elrs/rc_channels.h"

uint16_t rc_from_10bit(uint16_t value)
{
    const uint32_t span = RC_VALUE_MAX - RC_VALUE_MIN;

    return (uint16_t)((value * span * 2U / RC_10BIT_MAX + RC_VALUE_MIN * 2U + 1U) / 2U);
}

uint16_t rc_from_steps(uint16_t value, uint16_t max)
{
    return (uint16_t)((uint32_t)value * (RC_VALUE_2000 - RC_VALUE_1000) / max + RC_VALUE_1000);
}

uint16_t rc_from_switch_code(uint8_t code)
{
    static const uint16_t VALUE_OF_CODE[8] = {
        RC_VALUE_1000, 631U, 871U, 1111U, 1351U, RC_VALUE_2000, RC_VALUE_MID, RC_VALUE_MID,
    };

    return VALUE_OF_CODE[code & 0x07U];
}

uint16_t rc_from_bool(uint8_t is_high)
{
    return is_high != 0U ? RC_VALUE_2000 : RC_VALUE_1000;
}
