#include "status_leds.h"

#include "board/board.h"

#define FAST_BLINK_HALF_PERIOD_MS 100U
#define SLOW_BLINK_HALF_PERIOD_MS 500U

static bool blink(uint32_t now_ms, uint32_t half_period_ms)
{
    return (now_ms / half_period_ms) % 2U == 0U;
}

void status_leds_show(const status_leds_input_t *input, uint32_t now_ms)
{
    const bool fast = blink(now_ms, FAST_BLINK_HALF_PERIOD_MS);
    const bool slow = blink(now_ms, SLOW_BLINK_HALF_PERIOD_MS);
    const bool is_searching = input->has_radio && !input->is_binding;

    board_set_led(LED_GREEN, input->is_connected || (is_searching && slow));
    board_set_led(LED_BLUE, input->is_binding && fast);
    board_set_led(LED_ORANGE, input->is_updating && fast);
    board_set_led(LED_RED, !input->has_radio);
}
