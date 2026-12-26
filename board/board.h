/* Board start-up and the status LEDs. */
#ifndef BOARD_H
#define BOARD_H

#include <stdbool.h>

typedef enum
{
    LED_GREEN,
    LED_ORANGE,
    LED_BLUE,
    LED_RED,
    LED_COUNT,
} board_led_t;

/* Switches on the pin clocks and turns all LEDs off. Call this first. */
void board_init(void);

void board_set_led(board_led_t led, bool is_on);

void board_restart(void);

#endif
