/*
 * The LEDs and the pilot mode of the drone. Both belong to the EC, so this firmware passes
 * changes on to the EC's own console commands.
 *
 *   LEDs        the EC hands them on to the LED controller, which saves them. Only DRL's own
 *               numbered colors are used, each with its pattern and brightness. A color of
 *               our own can light every LED fully, and on the real drone the receiver lost
 *               its link then, most likely because the supply gave in.
 *               Nobody can ask for the state, so the receiver remembers what it has sent.
 *   pilot mode  on or off, saved by the EC, which then restarts. On: it takes "armed" and
 *               "failsafe" from the flight controller, steps through the LED colors when radio
 *               channel 6 goes above the middle while disarmed, and hides its start warnings.
 */
#ifndef EC_EC_SETTINGS_H
#define EC_EC_SETTINGS_H

#include <stdbool.h>
#include <stdint.h>

/* The numbers are part of the protocol with the radio's script. */
typedef enum
{
    EC_SETTING_COLOR = 2,      /* 3 to 74, which also switches the LEDs on */
    EC_SETTING_PILOT_MODE = 5, /* 0 or 1 */
    EC_SETTING_LEDS_ON = 7,    /* 0 or 1. On brings the last color back */
} ec_setting_t;

typedef enum
{
    EC_RESULT_OK,
    EC_RESULT_ARMED,
    EC_RESULT_OUT_OF_RANGE,
    EC_RESULT_NO_ANSWER,
    EC_RESULT_BUSY,
} ec_result_t;

typedef struct
{
    uint8_t color; /* 0 when none was chosen yet */
    bool is_off;
} led_state_t;

void ec_settings_init(const led_state_t *leds);

/* OK means that the change is on its way. */
ec_result_t ec_settings_request(ec_setting_t setting, uint8_t value, bool is_armed, uint32_t now_ms);

/* Call about once per millisecond. */
void ec_settings_poll(bool is_armed, uint32_t now_ms);

bool ec_settings_is_busy(void);

/* How the last change ended: OK when the EC took it, or NO_ANSWER. */
ec_result_t ec_settings_result(void);

/* What the EC has taken last. */
led_state_t ec_settings_leds(void);

#endif
