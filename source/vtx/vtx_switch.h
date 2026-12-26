/* Chooses video channels with a switch on the radio. Settings are in user_config.h. */
#ifndef VTX_VTX_SWITCH_H
#define VTX_VTX_SWITCH_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    uint16_t channel_value; /* of the watched radio channel */
    bool is_connected;
    bool is_armed;
} vtx_switch_input_t;

void vtx_switch_init(void);

/*
 * True when the switch has moved to another position and stayed there. Its position when
 * the link starts, and moves while armed, only count as the new starting point.
 */
bool vtx_switch_poll(const vtx_switch_input_t *input, uint32_t now_ms, uint16_t *frequency_mhz);

#endif
