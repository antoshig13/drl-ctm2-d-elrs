/* CRSF frames, routing, the answers to the radio's Lua script and the FC port. */
#include <string.h>

#include "check.h"
#include "crsf/crsf_parser.h"
#include "crsf/crsf_router.h"
#include "crsf/receiver_device.h"
#include "drivers/fc_uart.h"
#include "drivers/time.h"
#include "elrs/crc.h"
#include "fc/fc_port.h"

/* ------------------------------------------------------------------- fakes */

static uint32_t now_ms;
static fc_uart_config_t uart_config;
static bool is_receive_inverted;
static uint8_t uart_sent[256];
static unsigned uart_sent_length;
static const uint8_t *uart_input;
static unsigned uart_input_length;

uint32_t time_ms(void)
{
    return now_ms;
}

void fc_uart_open(const fc_uart_config_t *config)
{
    uart_config = *config;
    is_receive_inverted = config->is_inverted;
}

void fc_uart_listen(const fc_uart_config_t *config)
{
    is_receive_inverted = config->is_inverted;
}

bool fc_uart_write(const uint8_t *data, uint8_t length)
{
    memcpy(uart_sent, data, length);
    uart_sent_length = length;
    return true;
}

bool fc_uart_read(uint8_t *byte)
{
    if (uart_input_length == 0U)
    {
        return false;
    }
    *byte = *uart_input++;
    uart_input_length--;
    return true;
}

void fc_uart_set_receive_inversion(bool is_inverted)
{
    is_receive_inverted = is_inverted;
}

static device_state_t device_state;
static int binding_requests;

static device_state_t get_state(void)
{
    return device_state;
}

static void set_fc_protocol(uint8_t protocol)
{
    device_state.fc_protocol = protocol;
}

static void set_telemetry_power(int8_t power_dbm)
{
    device_state.telemetry_power_dbm = power_dbm;
}

static void set_model_id(uint8_t model_id)
{
    device_state.model_id = model_id;
}

static void set_uid(const elrs_uid_t *uid)
{
    device_state.uid = *uid;
}

static void start_binding(void)
{
    binding_requests++;
}

static const device_actions_t ACTIONS = {
    get_state, set_fc_protocol, set_telemetry_power, set_model_id, set_uid, start_binding,
};

static uint8_t fc_frame[CRSF_MAX_FRAME_SIZE];
static int fc_frame_count;
static int update_frame_count;

static void send_to_fc(const uint8_t *frame)
{
    memcpy(fc_frame, frame, crsf_frame_size(frame));
    fc_frame_count++;
}

static void on_update(const uint8_t *frame)
{
    (void)frame;
    update_frame_count++;
}

static void reset(void)
{
    static const crsf_router_outputs_t OUTPUTS = {send_to_fc, on_update};

    device_state = (device_state_t){.telemetry_power_dbm = 14, .model_id = 0xFF};
    binding_requests = 0;
    fc_frame_count = 0;
    update_frame_count = 0;
    uart_sent_length = 0;
    receiver_device_init(&ACTIONS);
    crsf_router_init(&OUTPUTS);
}

static void from_radio(crsf_type_t type, uint8_t destination, const void *payload, uint8_t length)
{
    uint8_t frame[CRSF_MAX_FRAME_SIZE];

    crsf_frame_build_extended(frame, type, destination, CRSF_ADDRESS_LUA_SCRIPT, payload, length);
    CHECK(crsf_frame_is_valid(frame, sizeof(frame)));
    crsf_router_from_transmitter(frame);
}

/* ------------------------------------------------------------------- tests */

/* A battery frame as Betaflight sends it. */
static const uint8_t BATTERY[] = {0xC8, 0x0A, 0x08, 0x00, 0xA8, 0x00, 0x0A, 0x00, 0x01, 0x2C, 0x63, 0x00};

static void make_battery_frame(uint8_t frame[CRSF_MAX_FRAME_SIZE])
{
    crsf_frame_build(frame, CRSF_TYPE_BATTERY, &BATTERY[3], 8);
    CHECK(memcmp(frame, BATTERY, 11) == 0);
    CHECK_EQUAL(12, crsf_frame_size(frame));
}

static void test_checksum_known_value(void)
{
    /* CRC-8/DVB-S2 of "123456789" */
    CHECK_EQUAL(0xBC, crc8_dvb_s2((const uint8_t *)"123456789", 9));
    CHECK_EQUAL(0xCBF43926, crc32_update(0, (const uint8_t *)"123456789", 9));
}

static void test_parser_finds_frames_in_noise(void)
{
    uint8_t frame[CRSF_MAX_FRAME_SIZE];
    crsf_parser_t parser;
    int found = 0;
    int sent = 0;

    make_battery_frame(frame);
    crsf_parser_init(&parser);
    for (int i = 0; i < 20000; i++)
    {
        for (int noise = rand() % 20; noise > 0; noise--)
        {
            (void)crsf_parser_push(&parser, (uint8_t)(rand() >> 5));
        }
        /* A long pause of zeros ends whatever the noise seemed to start. */
        for (int gap = 0; gap < 64; gap++)
        {
            (void)crsf_parser_push(&parser, 0);
        }
        sent++;
        for (uint8_t byte = 0; byte < crsf_frame_size(frame); byte++)
        {
            if (crsf_parser_push(&parser, frame[byte]) && memcmp(parser.frame, frame, crsf_frame_size(frame)) == 0)
            {
                found++;
            }
        }
    }
    CHECK_EQUAL(sent, found);
}

static void test_ping_is_answered(void)
{
    uint8_t answer[CRSF_MAX_FRAME_SIZE];

    reset();
    from_radio(CRSF_TYPE_DEVICE_PING, CRSF_ADDRESS_BROADCAST, "", 0);
    CHECK(crsf_router_next_for_transmitter(answer));
    CHECK(crsf_frame_is_valid(answer, sizeof(answer)));
    CHECK_EQUAL(CRSF_TYPE_DEVICE_INFO, answer[CRSF_OFFSET_TYPE]);
    CHECK_EQUAL(CRSF_ADDRESS_LUA_SCRIPT, answer[CRSF_OFFSET_DESTINATION]);
    CHECK_EQUAL(CRSF_ADDRESS_RECEIVER, answer[CRSF_OFFSET_ORIGIN]);
    const char *name = (const char *)&answer[CRSF_OFFSET_EXTENDED_PAYLOAD];
    CHECK(memcmp(&name[strlen(name) + 1], "ELRS", 4) == 0);
    CHECK_EQUAL(1, fc_frame_count); /* a broadcast also goes to the flight controller */
}

/* Collects all chunks of a parameter like the Lua script does. */
static unsigned read_parameter(uint8_t id, uint8_t entry[256])
{
    unsigned length = 0;
    uint8_t chunks_left;
    uint8_t chunk = 0;

    do
    {
        const uint8_t request[] = {id, chunk++};
        uint8_t answer[CRSF_MAX_FRAME_SIZE];

        from_radio(CRSF_TYPE_PARAMETER_READ, CRSF_ADDRESS_RECEIVER, request, sizeof(request));
        CHECK(crsf_router_next_for_transmitter(answer));
        CHECK_EQUAL(CRSF_TYPE_PARAMETER_ENTRY, answer[CRSF_OFFSET_TYPE]);
        const uint8_t *payload = &answer[CRSF_OFFSET_EXTENDED_PAYLOAD];
        CHECK_EQUAL(id, payload[0]);
        chunks_left = payload[1];
        const unsigned chunk_length = crsf_frame_extended_payload_length(answer) - 2U;
        memcpy(&entry[length], &payload[2], chunk_length);
        length += chunk_length;
    } while (chunks_left > 0U);
    return length;
}

static void test_parameters_can_be_read_and_written(void)
{
    uint8_t entry[256];

    reset();
    const unsigned folder_length = read_parameter(0, entry);
    CHECK_EQUAL(11, entry[1]);
    CHECK_EQUAL(0xFF, entry[folder_length - 1U]);
    for (uint8_t id = 1; id <= 5; id++)
    {
        read_parameter(id, entry);
    }
    read_parameter(1, entry);
    CHECK_EQUAL(9, entry[1]);
    CHECK(strcmp((const char *)&entry[2], "Protocol") == 0);

    from_radio(CRSF_TYPE_PARAMETER_WRITE, CRSF_ADDRESS_RECEIVER, (const uint8_t[]){1, 2}, 2);
    CHECK_EQUAL(FC_PROTOCOL_SBUS, device_state.fc_protocol);
    from_radio(CRSF_TYPE_PARAMETER_WRITE, CRSF_ADDRESS_RECEIVER, (const uint8_t[]){1, 9}, 2);
    CHECK_EQUAL(FC_PROTOCOL_SBUS, device_state.fc_protocol); /* no such option */
    from_radio(CRSF_TYPE_PARAMETER_WRITE, CRSF_ADDRESS_RECEIVER, (const uint8_t[]){2, 4}, 2);
    CHECK_EQUAL(22, device_state.telemetry_power_dbm);
}

static void test_setup_commands_need_a_lost_link(void)
{
    uint8_t frame[CRSF_MAX_FRAME_SIZE];

    reset();
    crsf_frame_build(frame, CRSF_TYPE_COMMAND, "bd", 2);
    frame[0] = CRSF_ADDRESS_RECEIVER;
    device_state.has_radio_link = true;
    crsf_router_from_flight_controller(frame);
    CHECK_EQUAL(0, binding_requests);
    device_state.has_radio_link = false;
    crsf_router_from_flight_controller(frame);
    CHECK_EQUAL(1, binding_requests);
}

static void test_routing(void)
{
    uint8_t frame[CRSF_MAX_FRAME_SIZE];
    uint8_t queued[CRSF_MAX_FRAME_SIZE];

    reset();
    from_radio(CRSF_TYPE_PRIVATE, CRSF_ADDRESS_RECEIVER, (const uint8_t[]){4}, 1);
    CHECK_EQUAL(1, update_frame_count);
    CHECK_EQUAL(0, fc_frame_count);
    from_radio(CRSF_TYPE_MSP_REQUEST, CRSF_ADDRESS_FLIGHT_CONTROLLER, (const uint8_t[]){0x30, 0, 1}, 3);
    CHECK_EQUAL(1, fc_frame_count);

    make_battery_frame(frame);
    crsf_router_from_flight_controller(frame);
    crsf_router_from_flight_controller(frame); /* the newer value replaces the older one */
    CHECK(crsf_router_next_for_transmitter(queued));
    CHECK(memcmp(frame, queued, crsf_frame_size(frame)) == 0);
    CHECK(!crsf_router_next_for_transmitter(queued));
}

static void test_urgent_frames_overtake(void)
{
    uint8_t frame[CRSF_MAX_FRAME_SIZE];

    reset();
    make_battery_frame(frame);
    crsf_router_from_flight_controller(frame);
    from_radio(CRSF_TYPE_DEVICE_PING, CRSF_ADDRESS_RECEIVER, "", 0);
    CHECK(crsf_router_next_for_transmitter(frame));
    CHECK_EQUAL(CRSF_TYPE_DEVICE_INFO, frame[CRSF_OFFSET_TYPE]);
}

/* Any valid frame with random contents must be harmless. */
static void test_random_frames_are_harmless(void)
{
    static const uint8_t DESTINATIONS[] = {0x00, 0xEC, 0xC8, 0xEA};
    uint8_t frame[CRSF_MAX_FRAME_SIZE];

    reset();
    for (int i = 0; i < 300000; i++)
    {
        uint8_t payload[60];
        const uint8_t length = (uint8_t)(rand() % 59);

        for (unsigned byte = 0; byte < sizeof(payload); byte++)
        {
            payload[byte] = (uint8_t)(rand() >> 6);
        }
        payload[0] = DESTINATIONS[rand() % 4];
        payload[2] %= 8;
        crsf_frame_build(frame, (crsf_type_t)(rand() % 2 ? 0x28 + rand() % 12 : 0x7A + rand() % 5), payload, length);
        crsf_router_from_transmitter(frame);
        crsf_router_from_flight_controller(frame);
        while (crsf_router_next_for_transmitter(frame))
        {
            CHECK(crsf_frame_is_valid(frame, sizeof(frame)));
        }
    }
}

static link_status_t good_link(void)
{
    return (link_status_t){
        .state = LINK_CONNECTED,
        .rate_index = 2,
        .channel_count = 12,
        .signal = {.rssi_dbm_negated = 80, .quality_percent = 100, .snr_db = 9, .uplink_power = 3},
    };
}

static uint16_t packed_channel(const uint8_t *packed, unsigned channel)
{
    uint16_t value = 0;

    for (unsigned bit = 0; bit < 11; bit++)
    {
        const unsigned position = channel * 11 + bit;
        value |= (uint16_t)(((packed[position / 8] >> (position % 8)) & 1U) << bit);
    }
    return value;
}

static void test_channels_to_flight_controller(void)
{
    const link_status_t status = good_link();
    rc_channels_t channels;

    for (unsigned i = 0; i < RC_CHANNEL_COUNT; i++)
    {
        channels.values[i] = (uint16_t)(172 + i * 100);
    }

    now_ms = 100;
    fc_port_open(FC_PROTOCOL_CRSF);
    CHECK_EQUAL(420000, uart_config.baud_rate);
    CHECK(!uart_config.is_inverted);
    fc_port_send_channels(&channels, &status);
    CHECK_EQUAL(26, uart_sent_length);
    CHECK(crsf_frame_is_valid(uart_sent, CRSF_MAX_FRAME_SIZE));
    CHECK_EQUAL(CRSF_TYPE_RC_CHANNELS, uart_sent[CRSF_OFFSET_TYPE]);
    for (unsigned i = 0; i < 14; i++)
    {
        CHECK_EQUAL(channels.values[i], packed_channel(&uart_sent[3], i));
    }
    CHECK_EQUAL(RC_VALUE_MAX, packed_channel(&uart_sent[3], 14)); /* link quality 100 % */

    fc_port_send_link_statistics(&status);
    CHECK_EQUAL(14, uart_sent_length);
    CHECK_EQUAL(80, uart_sent[3]);
    CHECK_EQUAL(100, uart_sent[5]);
    CHECK_EQUAL(9, uart_sent[6]);

    fc_port_open(FC_PROTOCOL_SBUS);
    CHECK_EQUAL(100000, uart_config.baud_rate);
    CHECK_EQUAL(FC_UART_8E2, uart_config.format);
    CHECK(uart_config.is_inverted);
    now_ms += 10;
    fc_port_send_channels(&channels, &status);
    CHECK_EQUAL(25, uart_sent_length);
    CHECK_EQUAL(0x0F, uart_sent[0]);
    CHECK_EQUAL(0, uart_sent[23]);
    CHECK_EQUAL(0, uart_sent[24]);
    CHECK_EQUAL(channels.values[15], packed_channel(&uart_sent[1], 15));
}

static int received_frames;

static void on_fc_frame(const uint8_t *frame)
{
    CHECK_EQUAL(CRSF_TYPE_BATTERY, frame[CRSF_OFFSET_TYPE]);
    received_frames++;
}

static void test_receive_polarity_is_found(void)
{
    uint8_t frame[CRSF_MAX_FRAME_SIZE];

    make_battery_frame(frame);
    now_ms = 0;
    received_frames = 0;
    fc_port_open(FC_PROTOCOL_CRSF);
    for (; now_ms < 5000; now_ms += 10)
    {
        if (is_receive_inverted) /* this board has an inverter in the line */
        {
            uart_input = frame;
            uart_input_length = crsf_frame_size(frame);
        }
        fc_port_poll(now_ms, on_fc_frame);
    }
    CHECK(received_frames > 350);
    CHECK(is_receive_inverted);
}

int main(void)
{
    srand(1);
    RUN(test_checksum_known_value);
    RUN(test_parser_finds_frames_in_noise);
    RUN(test_ping_is_answered);
    RUN(test_parameters_can_be_read_and_written);
    RUN(test_setup_commands_need_a_lost_link);
    RUN(test_routing);
    RUN(test_urgent_frames_overtake);
    RUN(test_random_frames_are_harmless);
    RUN(test_channels_to_flight_controller);
    RUN(test_receive_polarity_is_found);
    return 0;
}
