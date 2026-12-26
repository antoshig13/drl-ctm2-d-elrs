#include "drivers/pin_finder.h"

#include <stdbool.h>

#include "device/MK22F51212.h"

#define PINS_PER_PORT 32U
#define FUNCTION_NONE 0U
#define FUNCTION_GPIO 1U

static GPIO_Type *const GPIOS[PIN_FINDER_PORT_COUNT] = {GPIOA, GPIOB, GPIOC, GPIOD, GPIOE};
static PORT_Type *const PORTS[PIN_FINDER_PORT_COUNT] = {PORTA, PORTB, PORTC, PORTD, PORTE};

static pin_levels_t candidates;
static bool has_compared;

static bool is_unused(uint32_t pin_control)
{
    return (pin_control & PORT_PCR_MUX_MASK) == PORT_PCR_MUX(FUNCTION_NONE);
}

void pin_finder_init(void)
{
    SIM->SCGC5 |= SIM_SCGC5_PORTE_MASK;
    for (unsigned port = 0; port < PIN_FINDER_PORT_COUNT; port++)
    {
        for (unsigned pin = 0; pin < PINS_PER_PORT; pin++)
        {
            if (is_unused(PORTS[port]->PCR[pin]))
            {
                PORTS[port]->PCR[pin] = PORT_PCR_MUX(FUNCTION_GPIO);
            }
        }
    }
}

pin_levels_t pin_finder_read(void)
{
    pin_levels_t levels;

    for (unsigned port = 0; port < PIN_FINDER_PORT_COUNT; port++)
    {
        levels.ports[port] = GPIOS[port]->PDIR;
    }
    return levels;
}

void pin_finder_compare(const pin_levels_t *while_high, const pin_levels_t *while_low)
{
    for (unsigned port = 0; port < PIN_FINDER_PORT_COUNT; port++)
    {
        const uint32_t followers = while_high->ports[port] & ~while_low->ports[port];

        candidates.ports[port] = has_compared ? candidates.ports[port] & followers : followers;
    }
    has_compared = true;
}

pin_levels_t pin_finder_candidates(void)
{
    return candidates;
}
