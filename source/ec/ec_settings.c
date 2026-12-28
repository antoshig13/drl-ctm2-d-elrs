#include "ec/ec_settings.h"

#include <stddef.h>
#include <string.h>

#include "config/user_config.h"
#include "ec/ec_link.h"

#define MAX_DIGITS 3U /* of one byte */

#define LOOK_BRIGHTNESS 255U /* the radio's script dims the colors themselves */
#define TIME_BETWEEN_LINES_MS 50U

typedef struct
{
    const char *command;
    uint8_t value_count;
} console_command_t;

static const console_command_t COMMANDS[] = {
    [EC_SETTING_NEXT_COLOR] = {"led advance", 0},
    [EC_SETTING_COLOR] = {"led color", 1},
    [EC_SETTING_PATTERN] = {"led parameters", 4},
    [EC_SETTING_PILOT_MODE] = {"set pilot_mode", 1},
};

/* A look takes two lines: one describes the color, the next one shows it. */
static struct
{
    bool has_look_to_show;
    uint32_t show_ms;
    bool is_line_taken;
} look;

static bool is_in_range(ec_setting_t setting, const uint8_t *values)
{
    switch (setting)
    {
    case EC_SETTING_NEXT_COLOR:
    case EC_SETTING_COLOR:
        return true;
    case EC_SETTING_PATTERN: /* with a 0 here, the real LEDs went dark and stayed dark */
        return values[1] != 0U && values[2] != 0U && values[3] != 0U;
    case EC_SETTING_PILOT_MODE:
        return values[0] <= 1U;
    case EC_SETTING_LOOK:
        return values[0] != 0U;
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

static bool send_look(const uint8_t *values, uint32_t now_ms)
{
    char line[EC_CONSOLE_LINE_CAPACITY] = "led custom_color";

    append_number(line, USER_LED_LOOK_COLOR);
    append_number(line, values[0]);
    append_number(line, LOOK_BRIGHTNESS);
    for (uint8_t i = 1; i < EC_SETTING_MAX_VALUES; i++)
    {
        append_number(line, values[i]);
    }
    look.is_line_taken = false;
    look.has_look_to_show = ec_link_send_console_line(line, now_ms);
    return look.has_look_to_show;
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

void ec_settings_poll(uint32_t now_ms)
{
    const ec_delivery_t delivery = ec_link_console_delivery();

    if (!look.has_look_to_show || delivery == EC_DELIVERY_WAITING)
    {
        return;
    }
    if (delivery != EC_DELIVERY_TAKEN)
    {
        look.has_look_to_show = false;
    }
    else if (!look.is_line_taken)
    {
        look.is_line_taken = true;
        look.show_ms = now_ms + TIME_BETWEEN_LINES_MS;
    }
    else if ((int32_t)(now_ms - look.show_ms) >= 0)
    {
        look.has_look_to_show = false;
        (void)send_command(EC_SETTING_COLOR, (const uint8_t[]){USER_LED_LOOK_COLOR}, now_ms);
    }
}

bool ec_settings_is_busy(void)
{
    return look.has_look_to_show || ec_link_console_delivery() == EC_DELIVERY_WAITING;
}

ec_result_t ec_settings_result(void)
{
    return ec_link_console_delivery() == EC_DELIVERY_NO_ANSWER ? EC_RESULT_NO_ANSWER : EC_RESULT_OK;
}
