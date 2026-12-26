#include "vtx/vtx_switch.h"

#include "config/user_config.h"
#include "elrs/rc_channels.h"

#define STABLE_TIME_MS 500U
#define NO_POSITION 0xFFU

static const uint16_t FREQUENCIES_MHZ[] = USER_VTX_SWITCH_MHZ;
#define POSITION_COUNT (sizeof(FREQUENCIES_MHZ) / sizeof(FREQUENCIES_MHZ[0]))
_Static_assert(POSITION_COUNT >= 2U && POSITION_COUNT <= 8U, "USER_VTX_SWITCH_MHZ needs 2 to 8 frequencies");

typedef struct
{
    uint8_t position; /* the last one that was acted on */
    uint8_t candidate;
    uint32_t candidate_since_ms;
} vtx_switch_t;

static vtx_switch_t selector;

void vtx_switch_init(void)
{
    selector = (vtx_switch_t){.position = NO_POSITION, .candidate = NO_POSITION};
}

static uint32_t clamp(uint32_t value)
{
    if (value < RC_VALUE_1000)
    {
        return RC_VALUE_1000;
    }
    return value > RC_VALUE_2000 ? RC_VALUE_2000 : value;
}

/* The nearest position. Halfway between two of them, the old one stays, so noise changes nothing. */
static uint8_t position_of(uint32_t value, uint8_t old_position)
{
    const uint32_t span = RC_VALUE_2000 - RC_VALUE_1000;
    const uint32_t last = POSITION_COUNT - 1U;
    const uint32_t scaled = (clamp(value) - RC_VALUE_1000) * last * 100U / span; /* 100 per position */
    const uint32_t nearest = (scaled + 50U) / 100U;
    const uint32_t distance = scaled > nearest * 100U ? scaled - nearest * 100U : nearest * 100U - scaled;

    return distance > 40U && old_position != NO_POSITION ? old_position : (uint8_t)nearest;
}

bool vtx_switch_poll(const vtx_switch_input_t *input, uint32_t now_ms, uint16_t *frequency_mhz)
{
    if (USER_VTX_SWITCH_CHANNEL == 0)
    {
        return false;
    }
    if (!input->is_connected || input->channel_value == RC_VALUE_UNSET)
    {
        vtx_switch_init();
        return false;
    }

    const uint8_t position = position_of(input->channel_value, selector.candidate);
    if (position != selector.candidate)
    {
        selector.candidate = position;
        selector.candidate_since_ms = now_ms;
        return false;
    }
    if (now_ms - selector.candidate_since_ms < STABLE_TIME_MS || position == selector.position)
    {
        return false;
    }

    const bool is_first = selector.position == NO_POSITION;
    selector.position = position;
    *frequency_mhz = FREQUENCIES_MHZ[position];
    return !is_first && !input->is_armed;
}
