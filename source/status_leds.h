/*
 * What the LEDs show:
 *   green   steady: connected, slow blinking: searching
 *   blue    blinking: waiting for a bind packet
 *   orange  blinking: receiving a firmware update
 *   red     steady: radio not found
 */
#ifndef STATUS_LEDS_H
#define STATUS_LEDS_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    bool is_connected;
    bool is_binding;
    bool is_updating;
    bool has_radio;
} status_leds_input_t;

void status_leds_show(const status_leds_input_t *input, uint32_t now_ms);

#endif
