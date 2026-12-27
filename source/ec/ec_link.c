#include "ec/ec_link.h"

#include <string.h>

#include "drivers/uart_port.h"
#include "ec/dan_frame.h"

#define BAUD_RATE 115200U

/* The first report after its start is ignored by the EC, so repeating is not optional. */
#define REPORT_PERIOD_MS 1000U

/* The link quality changes all the time. Everything else is reported at once. */
#define REPORT_MIN_PERIOD_MS 20U

#define HEARD_TIMEOUT_MS 3000U
#define CONSOLE_TIMEOUT_MS 500U

#define ADDRESS_GROUP_MASK 0xF0U
#define ADDRESS_RECEIVER 0x10U
#define ADDRESS_EC 0x40U

enum
{
    OPCODE_ACKNOWLEDGE = 0x01,
    OPCODE_RECEIVER_STATUS = 0x21,
    OPCODE_EC_TELEMETRY = 0x22,
    OPCODE_PING = 0xC4,
    OPCODE_PING_ANSWER = 0xC5,
    OPCODE_STATUS_REQUEST = 0xC6,
    OPCODE_CONSOLE_LINE = 0xCE,
    OPCODE_EC_KILLED_ITSELF = 0xE0,
};

enum
{
    FLAG_LINK = 0x0001,
    FLAG_ARMED = 0x0002,
    FLAG_FAILSAFE = 0x0008,
    FLAG_HAS_CHANNEL = 0x0040,
    FLAG_PAIRED = 0x0080,
    FLAG_RACE_READY = 0x0400, /* the EC sends telemetry only with this one */
};

#define STATUS_LENGTH 5U
#define MAX_PING_LENGTH 5U
#define TELEMETRY_LENGTH 21U
#define ACKNOWLEDGE_LENGTH 3U
#define CONSOLE_HEADER_LENGTH 2U
#define MAX_SENT_LENGTH (CONSOLE_HEADER_LENGTH + EC_CONSOLE_LINE_CAPACITY)
#define ACKNOWLEDGE_OK 0U
#define RSSI_WITHOUT_LINK_DBM (-128)

typedef struct
{
    bool is_open;
    uint8_t channel_index;
    dan_parser_t parser;
    bool was_armed; /* when the link was last there */
    uint16_t reported_flags;
    bool is_report_due;
    uint32_t last_report_ms;
    bool is_heard;
    uint32_t last_heard_ms;
    bool has_telemetry;
    ec_telemetry_t telemetry;
    bool has_kill_notice;
    ec_delivery_t console_delivery;
    uint32_t console_sent_ms;
} ec_link_t;

static ec_link_t link;

/* At most MAX_SENT_LENGTH bytes. */
static void send(uint8_t opcode, uint8_t destination, const uint8_t *payload, uint16_t length)
{
    uint8_t encoded[DAN_ENCODED_SIZE(MAX_SENT_LENGTH)];
    const dan_frame_t frame = {
        .opcode = opcode,
        .destination = destination,
        .source = ADDRESS_RECEIVER | link.channel_index,
        .length = length,
        .payload = payload,
    };

    (void)uart_port_write(UART_PORT_0, encoded, dan_encode(&frame, encoded));
}

/* --------------------------------------------------------- receiver status */

/* Without a link nothing may look armed or ready, whatever the last packet said. */
static uint16_t status_flags(const ec_link_input_t *input)
{
    if (!input->is_connected)
    {
        return FLAG_HAS_CHANNEL | (link.was_armed ? FLAG_FAILSAFE : 0);
    }
    return FLAG_LINK | FLAG_HAS_CHANNEL | FLAG_PAIRED | FLAG_RACE_READY | (input->is_armed ? FLAG_ARMED : 0);
}

static void send_status(const ec_link_input_t *input, uint16_t flags)
{
    const uint8_t payload[STATUS_LENGTH] = {
        (uint8_t)flags,
        (uint8_t)(flags >> 8),
        link.channel_index,
        input->is_connected ? input->quality_percent : 0U,
        (uint8_t)(input->is_connected ? input->rssi_dbm : RSSI_WITHOUT_LINK_DBM),
    };

    send(OPCODE_RECEIVER_STATUS, ADDRESS_EC | link.channel_index, payload, sizeof(payload));
}

static void report_status(const ec_link_input_t *input, uint32_t now_ms)
{
    if (input->is_connected)
    {
        link.was_armed = input->is_armed;
    }

    const uint16_t flags = status_flags(input);
    const uint32_t elapsed_ms = now_ms - link.last_report_ms;
    const bool is_due = link.is_report_due || flags != link.reported_flags || elapsed_ms >= REPORT_PERIOD_MS;

    if (is_due && elapsed_ms >= REPORT_MIN_PERIOD_MS)
    {
        link.is_report_due = false;
        link.reported_flags = flags;
        link.last_report_ms = now_ms;
        send_status(input, flags);
    }
}

/* --------------------------------------------------------- frames of the EC */

static int16_t read_i16(const uint8_t *bytes)
{
    return (int16_t)(uint16_t)(bytes[0] | bytes[1] << 8);
}

static void store_telemetry(const uint8_t *payload)
{
    link.telemetry = (ec_telemetry_t){
        .battery_decivolts = (uint16_t)read_i16(&payload[10]),
        .yaw_degrees = read_i16(&payload[12]),
        .pitch_decidegrees = read_i16(&payload[14]),
        .roll_decidegrees = read_i16(&payload[16]),
        .altitude_m = read_i16(&payload[18]),
        .temperature_c = (int8_t)payload[20],
    };
    link.has_telemetry = true;
}

static void acknowledge(const dan_frame_t *frame)
{
    const uint8_t payload[] = {ACKNOWLEDGE_OK, frame->source, frame->opcode};

    send(OPCODE_ACKNOWLEDGE, frame->source, payload, sizeof(payload));
}

static void handle_acknowledge(const dan_frame_t *frame)
{
    if (link.console_delivery == EC_DELIVERY_WAITING && frame->length == ACKNOWLEDGE_LENGTH &&
        frame->payload[0] == ACKNOWLEDGE_OK && frame->payload[2] == OPCODE_CONSOLE_LINE)
    {
        link.console_delivery = EC_DELIVERY_TAKEN;
    }
}

static void handle_frame(const dan_frame_t *frame)
{
    switch (frame->opcode)
    {
    case OPCODE_ACKNOWLEDGE:
        handle_acknowledge(frame);
        break;
    case OPCODE_EC_TELEMETRY:
        if (frame->length == TELEMETRY_LENGTH)
        {
            store_telemetry(frame->payload);
            acknowledge(frame);
        }
        break;
    case OPCODE_PING:
        if (frame->length <= MAX_PING_LENGTH)
        {
            send(OPCODE_PING_ANSWER, frame->source, frame->payload, frame->length);
        }
        break;
    case OPCODE_STATUS_REQUEST:
        link.is_report_due = true;
        break;
    case OPCODE_EC_KILLED_ITSELF:
        link.has_kill_notice = true;
        break;
    default:
        break;
    }
}

static void receive(uint32_t now_ms)
{
    dan_frame_t frame;
    uint8_t byte;

    while (uart_port_read(UART_PORT_0, &byte))
    {
        if (dan_parser_push(&link.parser, byte, &frame) &&
            (frame.destination & ADDRESS_GROUP_MASK) == ADDRESS_RECEIVER)
        {
            link.is_heard = true;
            link.last_heard_ms = now_ms;
            handle_frame(&frame);
        }
    }
}

static void give_up_waiting(uint32_t now_ms)
{
    if (link.console_delivery == EC_DELIVERY_WAITING && now_ms - link.console_sent_ms >= CONSOLE_TIMEOUT_MS)
    {
        link.console_delivery = EC_DELIVERY_NO_ANSWER;
    }
}

/* -------------------------------------------------------- public functions */

void ec_link_open(uint8_t channel, uint32_t now_ms)
{
    memset(&link, 0, sizeof(link));
    link.is_open = true;
    link.channel_index = (uint8_t)((channel - 1U) & 7U);
    link.last_report_ms = now_ms;
    dan_parser_init(&link.parser);
    uart_port_open(UART_PORT_0, &(uart_port_config_t){.baud_rate = BAUD_RATE, .wiring = UART_PORT_TWO_WIRES});
}

void ec_link_close(void)
{
    link.is_open = false;
    if (link.console_delivery == EC_DELIVERY_WAITING)
    {
        link.console_delivery = EC_DELIVERY_NO_ANSWER;
    }
}

void ec_link_poll(const ec_link_input_t *input, uint32_t now_ms)
{
    if (link.is_open)
    {
        receive(now_ms);
        give_up_waiting(now_ms);
        report_status(input, now_ms);
    }
}

void ec_link_last_telemetry(ec_telemetry_t *telemetry)
{
    *telemetry = link.telemetry;
}

bool ec_link_take_telemetry(ec_telemetry_t *telemetry)
{
    const bool is_new = link.has_telemetry;

    ec_link_last_telemetry(telemetry);
    link.has_telemetry = false;
    return is_new;
}

bool ec_link_is_heard(uint32_t now_ms)
{
    return link.is_open && link.is_heard && now_ms - link.last_heard_ms < HEARD_TIMEOUT_MS;
}

bool ec_link_take_kill_notice(void)
{
    const bool has_notice = link.has_kill_notice;

    link.has_kill_notice = false;
    return has_notice;
}

bool ec_link_send_console_line(const char *line, uint32_t now_ms)
{
    const size_t length = strlen(line) + 1U;
    uint8_t payload[MAX_SENT_LENGTH] = {0, (uint8_t)length};

    if (!link.is_open || link.console_delivery == EC_DELIVERY_WAITING || length > EC_CONSOLE_LINE_CAPACITY)
    {
        return false;
    }
    memcpy(&payload[CONSOLE_HEADER_LENGTH], line, length);
    send(OPCODE_CONSOLE_LINE, ADDRESS_EC | link.channel_index, payload, (uint16_t)(CONSOLE_HEADER_LENGTH + length));
    link.console_delivery = EC_DELIVERY_WAITING;
    link.console_sent_ms = now_ms;
    return true;
}

ec_delivery_t ec_link_console_delivery(void)
{
    return link.console_delivery;
}
