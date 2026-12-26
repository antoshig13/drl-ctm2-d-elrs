/* The Dan protocol and the reports to the EC. */
#include <string.h>

#include "check.h"
#include "ec/dan_frame.h"
#include "ec/ec_link.h"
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

int main(void)
{
    srand(1);
    RUN(test_checksum);
    RUN(test_frames_survive_encoding);
    RUN(test_damaged_frames_are_ignored);
    RUN(test_reports);
    RUN(test_reports_of_a_lost_link);
    RUN(test_answers_the_ec);
    return 0;
}
