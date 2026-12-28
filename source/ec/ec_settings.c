#include "ec/ec_settings.h"

#include <stddef.h>
#include <string.h>

#include "ec/ec_link.h"

#define MAX_DIGITS 3U /* of one byte */

/* What the LED controller knows. */
#define LAST_COLOR 74U
#define LAST_PATTERN 12U
#define CUSTOM_COLOR 0U /* the one to overwrite, the others are DRL's own */

#define LOOK_BRIGHTNESS 255U /* the radio's script dims the colors themselves */

typedef struct
{
    const char *command;
    uint8_t value_count;
} console_command_t;

static const console_command_t COMMANDS[] = {
    [EC_SETTING_NEXT_COLOR] = {"led advance", 0},
    [EC_SETTING_COLOR] = {"led color", 1},
    [EC_SETTING_PARAMETERS] = {"led parameters", 4},
    [EC_SETTING_PILOT_MODE] = {"set pilot_mode", 1},
};

static bool is_in_range(ec_setting_t setting, const uint8_t *values)
{
    switch (setting)
    {
    case EC_SETTING_NEXT_COLOR:
        return true;
    case EC_SETTING_COLOR:
        return values[0] <= LAST_COLOR;
    case EC_SETTING_PARAMETERS:
        return values[0] <= LAST_COLOR && values[1] == EC_LED_STATE_COLORS && values[3] != 0U;
    case EC_SETTING_PILOT_MODE:
        return values[0] <= 1U;
    case EC_SETTING_LOOK:
        return values[0] != 0U && values[0] <= LAST_PATTERN;
    default:
        return false;
    }
}

static void append_number(char *line, uint8_t number)
{
    char digits[MAX_DIGITS + 1U] = {0};
    size_t first = MAX_DIGITS;

    do
    {
        digits[--first] = (char)('0' + number % 10U);
        number /= 10U;
    } while (number != 0U);
    strcat(line, " ");
    strcat(line, &digits[first]);
}

static bool send_command(ec_setting_t setting, const uint8_t *values, uint32_t now_ms)
{
    char line[EC_CONSOLE_LINE_CAPACITY];

    strcpy(line, COMMANDS[setting].command);
    for (uint8_t i = 0; i < COMMANDS[setting].value_count; i++)
    {
        append_number(line, values[i]);
    }
    return ec_link_send_console_line(line, now_ms);
}

/* The LEDs show a custom color at once. */
static bool send_look(const uint8_t *values, uint32_t now_ms)
{
    char line[EC_CONSOLE_LINE_CAPACITY] = "led custom_color";

    append_number(line, CUSTOM_COLOR);
    append_number(line, values[0]);
    append_number(line, LOOK_BRIGHTNESS);
    for (uint8_t i = 1; i < EC_SETTING_MAX_VALUES; i++)
    {
        append_number(line, values[i]);
    }
    return ec_link_send_console_line(line, now_ms);
}

ec_result_t ec_settings_request(ec_setting_t setting, const uint8_t values[EC_SETTING_MAX_VALUES], bool is_armed,
                                uint32_t now_ms)
{
    if (!is_in_range(setting, values))
    {
        return EC_RESULT_OUT_OF_RANGE;
    }
    if (is_armed)
    {
        return EC_RESULT_ARMED;
    }
    if (ec_settings_is_busy())
    {
        return EC_RESULT_BUSY;
    }

    const bool is_sent = setting == EC_SETTING_LOOK ? send_look(values, now_ms) : send_command(setting, values, now_ms);
    return is_sent ? EC_RESULT_OK : EC_RESULT_NO_ANSWER;
}

bool ec_settings_is_busy(void)
{
    return ec_link_console_delivery() == EC_DELIVERY_WAITING;
}

ec_result_t ec_settings_result(void)
{
    return ec_link_console_delivery() == EC_DELIVERY_NO_ANSWER ? EC_RESULT_NO_ANSWER : EC_RESULT_OK;
}
