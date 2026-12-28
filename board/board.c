#include "board/board.h"

#include "drivers/pin.h"

static board_pin_t led_pin(board_led_t led)
{
    switch (led)
    {
    case LED_GREEN:
        return PIN_LED_GREEN;
    case LED_ORANGE:
        return PIN_LED_ORANGE;
    case LED_BLUE:
        return PIN_LED_BLUE;
    default:
        return PIN_LED_RED;
    }
}

static bool led_pin_level(bool is_on)
{
    return is_on != LEDS_ARE_ACTIVE_LOW;
}

void board_init(void)
{
    SIM->SCGC5 |= SIM_SCGC5_PORTA_MASK | SIM_SCGC5_PORTB_MASK | SIM_SCGC5_PORTC_MASK | SIM_SCGC5_PORTD_MASK;
    for (int led = 0; led < LED_COUNT; led++)
    {
        pin_make_output(led_pin((board_led_t)led), led_pin_level(false));
    }
    /* Never leave these two floating: the VTX may stay off, and SBUS may lose its polarity. */
    pin_make_output(PIN_VTX_OFF, false);
    pin_make_output(PIN_FC_TX_INVERT, FC_TX_HAS_INVERTER != 0);
}

void board_set_led(board_led_t led, bool is_on)
{
    pin_write(led_pin(led), led_pin_level(is_on));
}

void board_cut_vtx_power(bool is_cut)
{
    pin_write(PIN_VTX_OFF, is_cut);
}

void board_restart(void)
{
    NVIC_SystemReset();
}
