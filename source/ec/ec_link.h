/*
 * The link to the EC, the second processor on the flight controller board. The
 * receiver reports its state, and the EC sends telemetry back.
 *
 * What the EC does with a report was read from its original firmware:
 *   armed      telemetry and the race functions run
 *   failsafe   stops its telemetry and infrared until the drone is powered off
 *   killed     the same, raises a pin, and remembers the channel for the next start
 * This firmware therefore reports a failsafe only when the link is lost while
 * armed, like the original receiver, and never reports a kill.
 */
#ifndef EC_EC_LINK_H
#define EC_EC_LINK_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    bool is_connected; /* to the pilot's own transmitter, with the right model */
    bool is_armed;
    uint8_t quality_percent;
    int8_t rssi_dbm;
} ec_link_input_t;

typedef struct
{
    uint16_t battery_decivolts;
    int16_t yaw_degrees;
    int16_t pitch_decidegrees;
    int16_t roll_decidegrees;
    int16_t altitude_m;
    int8_t temperature_c;
} ec_telemetry_t;

typedef enum
{
    EC_DELIVERY_NONE, /* nothing was sent yet */
    EC_DELIVERY_WAITING,
    EC_DELIVERY_TAKEN,
    EC_DELIVERY_NO_ANSWER,
} ec_delivery_t;

#define EC_CONSOLE_LINE_CAPACITY 40U /* with the zero at the end, the EC takes up to 64 */

/* Takes over UART0. The channel is the race channel, 1 to 8. */
void ec_link_open(uint8_t channel, uint32_t now_ms);

/* Gives UART0 back. */
void ec_link_close(void);

/* Call about once per millisecond. Does nothing while closed. */
void ec_link_poll(const ec_link_input_t *input, uint32_t now_ms);

/* True once for every new set of values. */
bool ec_link_take_telemetry(ec_telemetry_t *telemetry);

/* All zeros before the first ones arrive. */
void ec_link_last_telemetry(ec_telemetry_t *telemetry);

/* Whether a valid frame arrived within the last seconds. */
bool ec_link_is_heard(uint32_t now_ms);

/* True once when the EC says that it has switched itself off because of an earlier kill. */
bool ec_link_take_kill_notice(void);

/*
 * Runs a line on the EC's console, as if it was typed on its USB port. Any command works,
 * so only fixed texts belong here and never something from the radio. False when the link is
 * closed or the last line is still on its way.
 */
bool ec_link_send_console_line(const char *line, uint32_t now_ms);

/* Of the last line. The EC confirms that it took a line before it runs it, not what came out of it. */
ec_delivery_t ec_link_console_delivery(void);

#endif
