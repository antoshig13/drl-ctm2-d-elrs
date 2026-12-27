#include "ec/ec_settings.h"

#include <stddef.h>
#include <string.h>

#include "ec/ec_link.h"

#define MAX_DIGITS 3U /* of one byte */

typedef struct
{
    const char *command;
    uint8_t value_count;
} console_command_t;

static const console_command_t COMMANDS[] = {
    [EC_SETTING_NEXT_COLOR] = {"led advance", 0},
    [EC_SETTING_COLOR] = {"led color", 1},
    [EC_SETTING_BRIGHTNESS] = {"led brightness", 1},
    [EC_SETTING_PATTERN] = {"led parameters", 4},
    [EC_SETTING_PILOT_MODE] = {"set pilot_mode", 1},
};

#define COMMAND_COUNT (sizeof(COMMANDS) / sizeof(COMMANDS[0]))

static bool is_in_range(ec_setting_t setting, const uint8_t *values)
{
    switch (setting)
    {
    case EC_SETTING_NEXT_COLOR:
    case EC_SETTING_COLOR:
    case EC_SETTING_BRIGHTNESS:
        return true;
    case EC_SETTING_PATTERN:
        return values[3] != 0U;
    case EC_SETTING_PILOT_MODE:
        return values[0] <= 1U;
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
    strcat(line, &digits[first]);
}

ec_result_t ec_settings_request(ec_setting_t setting, const uint8_t values[EC_SETTING_MAX_VALUES], bool is_armed,
                                uint32_t now_ms)
{
    char line[EC_CONSOLE_LINE_CAPACITY];

    if ((size_t)setting >= COMMAND_COUNT || !is_in_range(setting, values))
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

    strcpy(line, COMMANDS[setting].command);
    for (uint8_t i = 0; i < COMMANDS[setting].value_count; i++)
    {
        strcat(line, " ");
        append_number(line, values[i]);
    }
    return ec_link_send_console_line(line, now_ms) ? EC_RESULT_OK : EC_RESULT_NO_ANSWER;
}

bool ec_settings_is_busy(void)
{
    return ec_link_console_delivery() == EC_DELIVERY_WAITING;
}

ec_result_t ec_settings_result(void)
{
    return ec_link_console_delivery() == EC_DELIVERY_NO_ANSWER ? EC_RESULT_NO_ANSWER : EC_RESULT_OK;
}
