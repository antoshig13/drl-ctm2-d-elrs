/*
 * The LEDs and the pilot mode of the drone. Both belong to the EC, so this firmware passes
 * changes on to the EC's own console commands and keeps nothing itself.
 *
 * What the commands do was read from the EC's original firmware:
 *   LEDs        the EC hands them on to the LED controller and gets no answer, so neither the
 *               result nor the current state can be read back. Every number of a color holds a
 *               pattern, a brightness and two colors, one for the arms and one for the body
 *   pilot mode  on or off, saved by the EC, which then restarts. On: it takes "armed" and
 *               "failsafe" from the flight controller, steps through the LED colors when radio
 *               channel 6 goes above the middle while disarmed, and hides its start warnings.
 */
#ifndef EC_EC_SETTINGS_H
#define EC_EC_SETTINGS_H

#include <stdbool.h>
#include <stdint.h>

#define EC_SETTING_MAX_VALUES 7U

/* The LED controller also has states that keep the LEDs dark, one of them even after a power cycle. */
#define EC_LED_STATE_COLORS 2U

typedef enum
{
    EC_SETTING_NEXT_COLOR = 1, /* no value */
    EC_SETTING_COLOR = 2,      /* its number, up to 74 */
    /* 3 was "led brightness", which the LED controller only uses for GIFs */
    EC_SETTING_PARAMETERS = 4, /* color, state (always EC_LED_STATE_COLORS), brightness, speed (not 0) */
    EC_SETTING_PILOT_MODE = 5, /* 0 or 1 */
    EC_SETTING_LOOK = 6,       /* pattern 1 to 12, red, green, blue of the arms, the same of the body */
} ec_setting_t;

typedef enum
{
    EC_RESULT_OK,
    EC_RESULT_ARMED,
    EC_RESULT_OUT_OF_RANGE,
    EC_RESULT_NO_ANSWER,
    EC_RESULT_BUSY,
} ec_result_t;

/* OK means that the change is on its way. Unused values are ignored. */
ec_result_t ec_settings_request(ec_setting_t setting, const uint8_t values[EC_SETTING_MAX_VALUES], bool is_armed,
                                uint32_t now_ms);

bool ec_settings_is_busy(void);

/* How the last change ended: OK when the EC took it, or NO_ANSWER. */
ec_result_t ec_settings_result(void);

#endif
