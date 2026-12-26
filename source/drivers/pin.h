/* Digital pins. */
#ifndef DRIVERS_PIN_H
#define DRIVERS_PIN_H

#include <stdbool.h>

#include "board/board_pins.h"

static inline uint32_t pin_mask(board_pin_t pin)
{
    return 1UL << pin.number;
}

static inline void pin_set_function(board_pin_t pin, uint32_t function)
{
    pin.port->PCR[pin.number] = PORT_PCR_MUX(function);
}

static inline void pin_enable_pull_up(board_pin_t pin)
{
    pin.port->PCR[pin.number] |= PORT_PCR_PE_MASK | PORT_PCR_PS_MASK;
}

static inline void pin_write(board_pin_t pin, bool is_high)
{
    if (is_high)
    {
        pin.gpio->PSOR = pin_mask(pin);
    }
    else
    {
        pin.gpio->PCOR = pin_mask(pin);
    }
}

static inline bool pin_read(board_pin_t pin)
{
    return (pin.gpio->PDIR & pin_mask(pin)) != 0U;
}

static inline void pin_make_output(board_pin_t pin, bool is_high)
{
    pin_write(pin, is_high);
    pin.gpio->PDDR |= pin_mask(pin);
    pin_set_function(pin, PIN_FUNCTION_GPIO);
}

static inline void pin_make_input(board_pin_t pin)
{
    pin.gpio->PDDR &= ~pin_mask(pin);
    pin_set_function(pin, PIN_FUNCTION_GPIO);
}

static inline void pin_enable_rising_edge_interrupt(board_pin_t pin)
{
    const uint32_t RISING_EDGE = 9U;

    pin.port->PCR[pin.number] |= PORT_PCR_IRQC(RISING_EDGE) | PORT_PCR_ISF_MASK;
}

static inline void pin_clear_interrupt(board_pin_t pin)
{
    pin.port->ISFR = pin_mask(pin);
}

#endif
