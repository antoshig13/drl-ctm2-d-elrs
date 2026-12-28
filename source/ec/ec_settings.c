#include "ec/ec_settings.h"

#include <stddef.h>
#include <string.h>

#include "ec/ec_link.h"

/* What the LED controller knows. 1 and 2 are its failsafe and beacon lights. */
#define FIRST_COLOR 3U
#define LAST_COLOR 74U
#define COLOR_WITHOUT_LIGHT 67U

/*
 * The LED controller does not listen while it draws and can miss a line, so the color goes out twice.
 * The second line also sets everything else to what DRL ships: the state that shows colors, because
 * others keep the LEDs dark, one even after a power cycle; the brightness of animations from files;
 * and the speed of the patterns.
 */
#define SECOND_LINE_AFTER_MS 1000U
#define SECOND_LINE "led parameters"
#define SECOND_LINE_END " 2 200 100"

typedef struct
{
    led_state_t leds;
    led_state_t wanted; /* once the EC has taken the line */
    bool is_waiting;    /* for the EC */
    bool has_second_line;
    uint32_t second_line_ms;
} ec_settings_t;

static ec_settings_t settings;

static void append_number(char *line, uint8_t number)
{
    char digits[4]; /* of one byte, and the end */
    size_t first = sizeof(digits) - 1U;

    digits[first] = '\0';
    do
    {
        digits[--first] = (char)('0' + number % 10U);
        number /= 10U;
    } while (number != 0U);
    strcat(line, " ");
    strcat(line, &digits[first]);
}

static uint8_t color_to_show(const led_state_t *leds)
{
    if (leds->is_off)
    {
        return COLOR_WITHOUT_LIGHT;
    }
    return leds->color != 0U ? leds->color : FIRST_COLOR;
}

static bool is_in_range(ec_setting_t setting, uint8_t value)
{
    switch (setting)
    {
    case EC_SETTING_COLOR:
        return value >= FIRST_COLOR && value <= LAST_COLOR && value != COLOR_WITHOUT_LIGHT;
    case EC_SETTING_PILOT_MODE:
    case EC_SETTING_LEDS_ON:
        return value <= 1U;
    default:
        return false;
    }
}

static led_state_t changed_leds(ec_setting_t setting, uint8_t value)
{
    led_state_t leds = settings.leds;

    if (setting == EC_SETTING_COLOR)
    {
        leds.color = value;
        leds.is_off = false;
    }
    else if (setting == EC_SETTING_LEDS_ON)
    {
        leds.is_off = value == 0U;
    }
    return leds;
}

static bool send_line(const char *command, uint8_t number, const char *end, uint32_t now_ms)
{
    char line[EC_CONSOLE_LINE_CAPACITY];

    strcpy(line, command);
    append_number(line, number);
    strcat(line, end);
    return ec_link_send_console_line(line, now_ms);
}

void ec_settings_init(const led_state_t *leds)
{
    memset(&settings, 0, sizeof(settings));
    settings.leds = *leds;
}

ec_result_t ec_settings_request(ec_setting_t setting, uint8_t value, bool is_armed, uint32_t now_ms)
{
    if (!is_in_range(setting, value))
    {
        return EC_RESULT_OUT_OF_RANGE;
    }
    if (is_armed)
    {
        return EC_RESULT_ARMED;
    }
    if (ec_link_console_delivery() == EC_DELIVERY_WAITING)
    {
        return EC_RESULT_BUSY;
    }

    const bool is_for_leds = setting != EC_SETTING_PILOT_MODE;

    settings.wanted = changed_leds(setting, value);
    settings.has_second_line = is_for_leds;
    settings.second_line_ms = now_ms + SECOND_LINE_AFTER_MS;
    settings.is_waiting = is_for_leds ? send_line("led color", color_to_show(&settings.wanted), "", now_ms)
                                      : send_line("set pilot_mode", value, "", now_ms);
    return settings.is_waiting ? EC_RESULT_OK : EC_RESULT_NO_ANSWER;
}

void ec_settings_poll(bool is_armed, uint32_t now_ms)
{
    const ec_delivery_t delivery = ec_link_console_delivery();

    if (delivery == EC_DELIVERY_WAITING)
    {
        return;
    }
    if (settings.is_waiting)
    {
        settings.is_waiting = false;
        if (delivery == EC_DELIVERY_TAKEN)
        {
            settings.leds = settings.wanted;
        }
        else
        {
            settings.has_second_line = false;
        }
    }
    if (settings.has_second_line && (int32_t)(now_ms - settings.second_line_ms) >= 0)
    {
        settings.has_second_line = false;
        if (!is_armed)
        {
            (void)send_line(SECOND_LINE, color_to_show(&settings.leds), SECOND_LINE_END, now_ms);
        }
    }
}

bool ec_settings_is_busy(void)
{
    return settings.is_waiting;
}

ec_result_t ec_settings_result(void)
{
    return ec_link_console_delivery() == EC_DELIVERY_NO_ANSWER ? EC_RESULT_NO_ANSWER : EC_RESULT_OK;
}

led_state_t ec_settings_leds(void)
{
    return settings.leds;
}
