/* The Dan protocol and the reports to the EC. */
#include <string.h>

#include "check.h"
#include "ec/dan_frame.h"
#include "ec/ec_link.h"
#include "ec/ec_remote.h"
#include "ec/ec_settings.h"
#include "fakes/fake_uart_port.h"

static const ec_link_input_t DISCONNECTED = {.is_connected = false};
static const ec_link_input_t DISARMED = {.is_connected = true, .quality_percent = 100, .rssi_dbm = -70};
static const ec_link_input_t ARMED = {
    .is_connected = true, .is_armed = true, .quality_percent = 98, .rssi_dbm = -80};

static uint32_t now_ms;
static dan_frame_t frame;
static dan_parser_t parser;

/* ------------------------------------------------------------------ frames */

static void test_checksum(void)
{
    CHECK_EQUAL(0xBEEF, dan_crc((const uint8_t *)"123456789", 9));
}

static bool decode(const uint8_t *data, size_t length)
{
    bool is_complete = false;

    for (size_t i = 0; i < length; i++)
    {
        CHECK(!is_complete);
        is_complete = dan_parser_push(&parser, data[i], &frame);
    }
    return is_complete;
}

static void test_frames_survive_encoding(void)
{
    uint8_t payload[DAN_MAX_PAYLOAD];
    uint8_t encoded[DAN_ENCODED_SIZE(DAN_MAX_PAYLOAD)];

    dan_parser_init(&parser);
    for (int run = 0; run < 20000; run++)
    {
        const uint16_t length = (uint16_t)(rand() % (int)(DAN_MAX_PAYLOAD + 1U));

        for (uint16_t i = 0; i < length; i++)
        {
            payload[i] = rand() % 3 == 0 ? (uint8_t)(rand() % 2 == 0 ? 0xBA : 0xDA) : (uint8_t)rand();
        }
        const dan_frame_t original = {(uint8_t)rand(), (uint8_t)rand(), (uint8_t)rand(), length, payload};
        const size_t size = dan_encode(&original, encoded);

        CHECK(size <= DAN_ENCODED_SIZE(length));
        CHECK(decode(encoded, size));
        CHECK_EQUAL(original.opcode, frame.opcode);
        CHECK_EQUAL(original.destination, frame.destination);
        CHECK_EQUAL(original.source, frame.source);
        CHECK_EQUAL(length, frame.length);
        CHECK(memcmp(payload, frame.payload, length) == 0);
    }
}

static void test_damaged_frames_are_ignored(void)
{
    const uint8_t payload[] = {1, 2, 3, 4, 5};
    const dan_frame_t original = {0x21, 0x40, 0x10, sizeof(payload), payload};
    uint8_t encoded[DAN_ENCODED_SIZE(sizeof(payload))];

    dan_parser_init(&parser);
    for (int run = 0; run < 20000; run++)
    {
        const size_t size = dan_encode(&original, encoded);

        encoded[(size_t)rand() % size] ^= (uint8_t)(1 << rand() % 8);
        for (size_t i = 0; i < size; i++)
        {
            CHECK(!dan_parser_push(&parser, encoded[i], &frame));
        }
        dan_encode(&original, encoded); /* the next one is found again */
        CHECK(decode(encoded, dan_encode(&original, encoded)));
    }
}

/* ----------------------------------------------------------------- reports */

static bool take_frame(void)
{
    uint8_t byte;

    while (fake_uart_take_sent(UART_PORT_0, &byte, 1) == 1U)
    {
        if (dan_parser_push(&parser, byte, &frame))
        {
            return true;
        }
    }
    return false;
}

static void run_ms(const ec_link_input_t *input, uint32_t duration_ms)
{
    for (uint32_t i = 0; i < duration_ms; i++)
    {
        ec_link_poll(input, ++now_ms);
    }
}

static void discard_sent(void)
{
    while (take_frame())
    {
    }
}

static uint16_t last_flags(void)
{
    uint16_t flags = 0xFFFF;

    while (take_frame())
    {
        CHECK_EQUAL(0x21, frame.opcode);
        CHECK_EQUAL(0x40, frame.destination);
        CHECK_EQUAL(0x10, frame.source);
        CHECK_EQUAL(5, frame.length);
        flags = (uint16_t)(frame.payload[0] | frame.payload[1] << 8);
    }
    return flags;
}

static void open(void)
{
    fake_uart_reset();
    dan_parser_init(&parser);
    ec_link_open(1, now_ms);
}

static void test_reports(void)
{
    open();
    CHECK_EQUAL(115200, fake_uart_baud_rate(UART_PORT_0));
    run_ms(&DISCONNECTED, 100);
    CHECK_EQUAL(0x0040, last_flags());
    run_ms(&DISARMED, 100);
    CHECK_EQUAL(0x04C1, last_flags());
    CHECK_EQUAL(100, frame.payload[3]);
    CHECK_EQUAL(-70, (int8_t)frame.payload[4]);
    run_ms(&ARMED, 30);
    CHECK_EQUAL(0x04C3, last_flags());

    int count = 0;
    run_ms(&ARMED, 10000);
    while (take_frame())
    {
        count++;
    }
    CHECK(count == 10);
}

/* A lost link must never look armed or ready. Only losing it while armed is a failsafe. */
static void test_reports_of_a_lost_link(void)
{
    open();
    run_ms(&DISARMED, 100);
    discard_sent();
    run_ms(&DISCONNECTED, 5000);
    CHECK_EQUAL(0x0040, last_flags());

    run_ms(&ARMED, 100);
    discard_sent();
    const ec_link_input_t still_armed = {.is_connected = false, .is_armed = true, .quality_percent = 100};
    run_ms(&still_armed, 5000);
    CHECK_EQUAL(0x0048, last_flags());
    CHECK_EQUAL(0, frame.payload[3]);

    run_ms(&DISARMED, 100);
    CHECK_EQUAL(0x04C1, last_flags());
    run_ms(&DISCONNECTED, 100);
    CHECK_EQUAL(0x0040, last_flags());
}

static void send_from_ec(uint8_t opcode, uint8_t destination, const uint8_t *payload, uint16_t length)
{
    uint8_t encoded[DAN_ENCODED_SIZE(DAN_MAX_PAYLOAD)];
    const dan_frame_t request = {opcode, destination, 0x40, length, payload};

    fake_uart_receive(UART_PORT_0, encoded, dan_encode(&request, encoded));
}

static void test_answers_the_ec(void)
{
    ec_telemetry_t telemetry;

    open();
    run_ms(&DISARMED, 100);
    discard_sent();
    CHECK(!ec_link_is_heard(now_ms));

    send_from_ec(0xC4, 0x10, (const uint8_t[]){0xBA}, 1); /* ping */
    run_ms(&DISARMED, 1);
    CHECK(take_frame());
    CHECK_EQUAL(0xC5, frame.opcode);
    CHECK_EQUAL(0x40, frame.destination);
    CHECK_EQUAL(1, frame.length);
    CHECK_EQUAL(0xBA, frame.payload[0]);
    CHECK(ec_link_is_heard(now_ms));

    const uint8_t values[21] = {4, 1, 0, 0, 0, 0, 0, 0, 0, 0, 168, 0, 90, 0, 0xF6, 0xFF, 20, 0, 0xFE, 0xFF, 35};
    send_from_ec(0x22, 0x10, values, sizeof(values));
    run_ms(&DISARMED, 1);
    CHECK(take_frame());
    CHECK_EQUAL(0x01, frame.opcode);
    CHECK_EQUAL(3, frame.length);
    CHECK(memcmp(frame.payload, (const uint8_t[]){0, 0x40, 0x22}, 3) == 0);
    CHECK(ec_link_take_telemetry(&telemetry));
    CHECK(!ec_link_take_telemetry(&telemetry));
    CHECK_EQUAL(168, telemetry.battery_decivolts);
    CHECK_EQUAL(90, telemetry.yaw_degrees);
    CHECK_EQUAL(-10, telemetry.pitch_decidegrees);
    CHECK_EQUAL(20, telemetry.roll_decidegrees);
    CHECK_EQUAL(-2, telemetry.altitude_m);
    CHECK_EQUAL(35, telemetry.temperature_c);

    send_from_ec(0xC4, 0x51, (const uint8_t[]){1}, 1); /* for somebody else */
    send_from_ec(0xC4, 0x10, values, 21);              /* too long to be a ping */
    run_ms(&DISARMED, 1);
    CHECK(!take_frame());

    CHECK(!ec_link_take_kill_notice());
    send_from_ec(0xE0, 0x10, (const uint8_t[]){0xFF}, 1);
    run_ms(&DISARMED, 1);
    CHECK(ec_link_take_kill_notice());

    ec_link_close();
    discard_sent();
    run_ms(&DISARMED, 5000);
    CHECK(!take_frame());
}

/* ---------------------------------------------------- LEDs and pilot mode */

static uint8_t last_reply[CRSF_MAX_FRAME_SIZE];
static int reply_count;

static void on_reply(const uint8_t *reply)
{
    CHECK(crsf_frame_is_valid(reply, CRSF_MAX_FRAME_SIZE));
    memcpy(last_reply, reply, crsf_frame_size(reply));
    reply_count++;
}

static void acknowledge_line(void)
{
    send_from_ec(0x01, 0x10, (const uint8_t[]){0, 0x10, 0xCE}, 3);
}

/* The next line that the receiver sent to the EC's console, past its reports. */
static bool took_line(const char *expected)
{
    while (take_frame())
    {
        if (frame.opcode == 0xCE)
        {
            CHECK_EQUAL(0x40, frame.destination);
            CHECK_EQUAL(0, frame.payload[0]);
            CHECK_EQUAL(strlen(expected) + 1U, frame.payload[1]);
            CHECK_EQUAL(frame.length, frame.payload[1] + 2U);
            CHECK(strcmp((const char *)&frame.payload[2], expected) == 0);
            return true;
        }
    }
    return false;
}

static void test_console_lines(void)
{
    static const struct
    {
        ec_setting_t setting;
        uint8_t values[EC_SETTING_MAX_VALUES];
        const char *line;
    } CASES[] = {
        {EC_SETTING_NEXT_COLOR, {0}, "led advance"},
        {EC_SETTING_COLOR, {0}, "led color 0"},
        {EC_SETTING_COLOR, {3}, "led color 3"},
        {EC_SETTING_PARAMETERS, {74, 2, 255, 255}, "led parameters 74 2 255 255"},
        {EC_SETTING_PILOT_MODE, {1}, "set pilot_mode 1"},
        {EC_SETTING_PILOT_MODE, {0}, "set pilot_mode 0"},
    };

    open();
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]); i++)
    {
        CHECK_EQUAL(EC_RESULT_OK, ec_settings_request(CASES[i].setting, CASES[i].values, false, now_ms));
        CHECK(took_line(CASES[i].line));
        CHECK(ec_settings_is_busy());
        CHECK_EQUAL(EC_RESULT_BUSY, ec_settings_request(CASES[i].setting, CASES[i].values, false, now_ms));
        acknowledge_line();
        run_ms(&DISARMED, 1);
        CHECK(!ec_settings_is_busy());
        CHECK_EQUAL(EC_RESULT_OK, ec_settings_result());
    }
}

static void test_look(void)
{
    static const uint8_t PILOT[EC_SETTING_MAX_VALUES] = {1, 0, 120, 255, 255, 150, 0};
    static const uint8_t WIDEST[EC_SETTING_MAX_VALUES] = {12, 255, 255, 255, 255, 255, 255};

    open();
    CHECK_EQUAL(EC_RESULT_OK, ec_settings_request(EC_SETTING_LOOK, PILOT, false, now_ms));
    CHECK(took_line("led custom_color 0 1 255 0 120 255 255 150 0"));
    CHECK_EQUAL(EC_RESULT_BUSY, ec_settings_request(EC_SETTING_LOOK, PILOT, false, now_ms));
    acknowledge_line();
    run_ms(&DISARMED, 1);
    CHECK(!ec_settings_is_busy());
    CHECK_EQUAL(EC_RESULT_OK, ec_settings_result());

    CHECK_EQUAL(EC_RESULT_OK, ec_settings_request(EC_SETTING_LOOK, WIDEST, false, now_ms));
    CHECK(took_line("led custom_color 0 12 255 255 255 255 255 255 255"));
    run_ms(&DISARMED, 501); /* nobody answers */
    CHECK(!ec_settings_is_busy());
    CHECK_EQUAL(EC_RESULT_NO_ANSWER, ec_settings_result());
}

/* The frame that the original EC code was given on a computer. */
static void test_line_as_the_ec_takes_it(void)
{
    static const uint8_t EXPECTED[] = {0xBA, 0x0E, 0x00, 0xCE, 0x40, 0x10, 0x00, 0x0C, 0x6C, 0x65, 0x64,
                                       0x20, 0x63, 0x6F, 0x6C, 0x6F, 0x72, 0x20, 0x33, 0x00, 0x36, 0x5E};
    uint8_t sent[64];

    open();
    CHECK(ec_link_send_console_line("led color 3", now_ms));
    CHECK_EQUAL(sizeof(EXPECTED), fake_uart_take_sent(UART_PORT_0, sent, sizeof(sent)));
    CHECK(memcmp(EXPECTED, sent, sizeof(EXPECTED)) == 0);
}

static void test_refused_settings(void)
{
    const uint8_t values[EC_SETTING_MAX_VALUES] = {2, 0, 0, 0};

    open();
    CHECK_EQUAL(EC_RESULT_ARMED, ec_settings_request(EC_SETTING_COLOR, values, true, now_ms));
    CHECK_EQUAL(EC_RESULT_OUT_OF_RANGE, ec_settings_request(EC_SETTING_PILOT_MODE, values, false, now_ms));

    /* A state that is not "colors", such as the two dark ones, then speed 0, and a color that does not exist. */
    static const uint8_t WRONG_PARAMETERS[][EC_SETTING_MAX_VALUES] = {
        {3, 0, 255, 100}, {3, 1, 255, 100}, {3, 5, 255, 100}, {3, 2, 255, 0}, {75, 2, 255, 100},
    };
    for (size_t i = 0; i < sizeof(WRONG_PARAMETERS) / sizeof(WRONG_PARAMETERS[0]); i++)
    {
        CHECK_EQUAL(EC_RESULT_OUT_OF_RANGE,
                    ec_settings_request(EC_SETTING_PARAMETERS, WRONG_PARAMETERS[i], false, now_ms));
    }
    CHECK_EQUAL(EC_RESULT_OUT_OF_RANGE, ec_settings_request(EC_SETTING_LOOK, (const uint8_t[7]){0, 255}, false, now_ms));
    CHECK_EQUAL(EC_RESULT_OUT_OF_RANGE, ec_settings_request(EC_SETTING_LOOK, (const uint8_t[7]){13, 255}, false, now_ms));
    CHECK_EQUAL(EC_RESULT_OUT_OF_RANGE, ec_settings_request(EC_SETTING_COLOR, (const uint8_t[7]){75}, false, now_ms));
    CHECK_EQUAL(EC_RESULT_OUT_OF_RANGE, ec_settings_request((ec_setting_t)0, values, false, now_ms));
    CHECK_EQUAL(EC_RESULT_OUT_OF_RANGE, ec_settings_request((ec_setting_t)3, values, false, now_ms));
    CHECK(!ec_link_send_console_line("a line that is a good bit longer than what the EC link accepts", now_ms));
    CHECK(!took_line(""));

    CHECK_EQUAL(EC_RESULT_OK, ec_settings_request(EC_SETTING_COLOR, values, false, now_ms));
    send_from_ec(0x01, 0x10, (const uint8_t[]){0, 0x10, 0x21}, 3); /* for something else */
    send_from_ec(0x01, 0x10, (const uint8_t[]){5, 0x10, 0xCE}, 3); /* refused */
    run_ms(&DISARMED, 499);
    CHECK(ec_settings_is_busy());
    run_ms(&DISARMED, 1);
    CHECK_EQUAL(EC_RESULT_NO_ANSWER, ec_settings_result());

    CHECK_EQUAL(EC_RESULT_OK, ec_settings_request(EC_SETTING_COLOR, values, false, now_ms));
    ec_link_close();
    CHECK_EQUAL(EC_RESULT_NO_ANSWER, ec_settings_result());
    CHECK_EQUAL(EC_RESULT_NO_ANSWER, ec_settings_request(EC_SETTING_COLOR, values, false, now_ms));
}

static bool request_from_script(uint8_t number, uint8_t setting, uint8_t value, bool is_armed)
{
    const uint8_t payload[] = {0x12, number, setting, value, 0, 0, 0};
    uint8_t request[CRSF_MAX_FRAME_SIZE];

    crsf_frame_build_extended(request, CRSF_TYPE_PRIVATE, CRSF_ADDRESS_RECEIVER, CRSF_ADDRESS_LUA_SCRIPT, payload,
                              sizeof(payload));
    return ec_remote_handle(request, is_armed, now_ms, on_reply);
}

static bool took_reply(uint8_t number, uint8_t result)
{
    const bool is_right = reply_count == 1 && last_reply[3] == CRSF_ADDRESS_LUA_SCRIPT && last_reply[5] == 0x91 &&
                          last_reply[6] == number && last_reply[7] == result;

    reply_count = 0;
    return is_right;
}

static void test_requests_from_the_script(void)
{
    open();
    ec_remote_init();
    reply_count = 0;

    CHECK(request_from_script(1, EC_SETTING_NEXT_COLOR, 0, false));
    CHECK(took_line("led advance"));
    CHECK(request_from_script(1, EC_SETTING_NEXT_COLOR, 0, false)); /* repeated by the radio */
    ec_remote_poll(on_reply);
    CHECK_EQUAL(0, reply_count);
    acknowledge_line();
    run_ms(&DISARMED, 1);
    ec_remote_poll(on_reply);
    CHECK(took_reply(1, EC_RESULT_OK));
    CHECK(request_from_script(1, EC_SETTING_NEXT_COLOR, 0, false)); /* the answer got lost */
    CHECK(took_reply(1, EC_RESULT_OK));
    CHECK(!took_line("led advance"));

    CHECK(request_from_script(2, EC_SETTING_NEXT_COLOR, 0, false)); /* the button again */
    CHECK(took_line("led advance"));
    run_ms(&DISARMED, 500);
    ec_remote_poll(on_reply);
    CHECK(took_reply(2, EC_RESULT_NO_ANSWER));

    CHECK(request_from_script(3, EC_SETTING_PILOT_MODE, 1, true));
    CHECK(took_reply(3, EC_RESULT_ARMED));
    CHECK(!took_line(""));

    uint8_t other[CRSF_MAX_FRAME_SIZE];
    crsf_frame_build_extended(other, CRSF_TYPE_PRIVATE, CRSF_ADDRESS_RECEIVER, CRSF_ADDRESS_LUA_SCRIPT,
                              (const uint8_t[]){0x10}, 1);
    CHECK(!ec_remote_handle(other, false, now_ms, on_reply));
}

int main(void)
{
    srand(1);
    RUN(test_checksum);
    RUN(test_frames_survive_encoding);
    RUN(test_damaged_frames_are_ignored);
    RUN(test_reports);
    RUN(test_reports_of_a_lost_link);
    RUN(test_answers_the_ec);
    RUN(test_console_lines);
    RUN(test_look);
    RUN(test_line_as_the_ec_takes_it);
    RUN(test_refused_settings);
    RUN(test_requests_from_the_script);
    return 0;
}
