#include "fc/fc_port.h"

#include <string.h>

#include "crsf/crsf_frame.h"
#include "crsf/crsf_parser.h"
#include "drivers/fc_uart.h"
#include "drivers/time.h"

#define CRSF_BAUD_RATE 420000U
#define SBUS_BAUD_RATE 100000U

/* An SBUS frame takes 3 ms, and flight controllers expect one every 7 ms or more. */
#define SBUS_MIN_PERIOD_MS 7U
#define SBUS_FRAME_SIZE 25U
#define SBUS_HEADER 0x0FU
#define SBUS_FOOTER 0x00U

/* Without a valid frame for this long, listen with the opposite polarity. */
#define POLARITY_SEARCH_PERIOD_MS 1000U

#define CHANNEL_LINK_QUALITY 14U
#define CHANNEL_RSSI 15U
#define CHANNELS_WITHOUT_LINK_INFO 16U
#define STRONGEST_RSSI_DBM (-50)

typedef struct
{
    fc_protocol_t protocol;
    crsf_parser_t parser;
    bool is_receive_inverted;
    uint32_t last_frame_received_ms;
    uint32_t last_sbus_frame_ms;
} fc_port_t;

static fc_port_t port;

static bool is_crsf(void)
{
    return port.protocol == FC_PROTOCOL_CRSF || port.protocol == FC_PROTOCOL_INVERTED_CRSF;
}

static fc_uart_config_t uart_config_for(fc_protocol_t protocol)
{
    switch (protocol)
    {
    case FC_PROTOCOL_INVERTED_CRSF:
        return (fc_uart_config_t){CRSF_BAUD_RATE, FC_UART_8N1, true};
    case FC_PROTOCOL_SBUS: /* the standard polarity of SBUS is inverted */
        return (fc_uart_config_t){SBUS_BAUD_RATE, FC_UART_8E2, true};
    case FC_PROTOCOL_INVERTED_SBUS:
        return (fc_uart_config_t){SBUS_BAUD_RATE, FC_UART_8E2, false};
    default:
        return (fc_uart_config_t){CRSF_BAUD_RATE, FC_UART_8N1, false};
    }
}

void fc_port_open(fc_protocol_t protocol)
{
    const fc_uart_config_t config = uart_config_for(protocol);

    port.protocol = protocol;
    port.is_receive_inverted = config.is_inverted;
    port.last_frame_received_ms = time_ms();
    port.last_sbus_frame_ms = time_ms();
    crsf_parser_init(&port.parser);
    fc_uart_open(&config);
    if (is_crsf())
    {
        fc_uart_listen(&config);
    }
}

/* ---------------------------------------------------------------- channels */

/* Flight controllers use these to show the link in flight without telemetry. */
static void add_link_info(uint16_t values[RC_CHANNEL_COUNT], const link_status_t *status)
{
    const int32_t weakest_dbm = air_rate_at(status->rate_index)->sensitivity_dbm;
    int32_t rssi_dbm = -(int32_t)status->signal.rssi_dbm_negated;

    if (rssi_dbm < weakest_dbm)
    {
        rssi_dbm = weakest_dbm;
    }
    else if (rssi_dbm > STRONGEST_RSSI_DBM)
    {
        rssi_dbm = STRONGEST_RSSI_DBM;
    }

    const int32_t rssi_10bit = (rssi_dbm - weakest_dbm) * (int32_t)RC_10BIT_MAX / (STRONGEST_RSSI_DBM - weakest_dbm);
    values[CHANNEL_LINK_QUALITY] = rc_from_10bit((uint16_t)(status->signal.quality_percent * RC_10BIT_MAX / 100U));
    values[CHANNEL_RSSI] = rc_from_10bit((uint16_t)rssi_10bit);
}

static void send_crsf_channels(uint16_t values[RC_CHANNEL_COUNT], const link_status_t *status)
{
    uint8_t packed[CRSF_PACKED_CHANNELS_SIZE];
    uint8_t frame[CRSF_MAX_FRAME_SIZE];

    if (status->channel_count < CHANNELS_WITHOUT_LINK_INFO)
    {
        add_link_info(values, status);
    }
    crsf_pack_channels(values, packed);
    const uint8_t size = crsf_frame_build(frame, CRSF_TYPE_RC_CHANNELS, packed, sizeof(packed));
    (void)fc_uart_write(frame, size);
}

static void send_sbus_channels(const uint16_t values[RC_CHANNEL_COUNT])
{
    uint8_t frame[SBUS_FRAME_SIZE] = {SBUS_HEADER};
    const uint32_t now_ms = time_ms();

    if (now_ms - port.last_sbus_frame_ms < SBUS_MIN_PERIOD_MS)
    {
        return;
    }
    port.last_sbus_frame_ms = now_ms;
    crsf_pack_channels(values, &frame[1]);
    /* The flags stay zero: a lost link ends the frames, which triggers the failsafe. */
    frame[SBUS_FRAME_SIZE - 1U] = SBUS_FOOTER;
    (void)fc_uart_write(frame, sizeof(frame));
}

void fc_port_send_channels(const rc_channels_t *channels, const link_status_t *status)
{
    uint16_t values[RC_CHANNEL_COUNT];

    for (unsigned i = 0; i < RC_CHANNEL_COUNT; i++)
    {
        values[i] = channels->values[i] == RC_VALUE_UNSET ? 0U : channels->values[i];
    }

    if (is_crsf())
    {
        send_crsf_channels(values, status);
    }
    else
    {
        send_sbus_channels(values);
    }
}

/* ------------------------------------------------------------ other frames */

void fc_port_send_link_statistics(const link_status_t *status)
{
    const uint8_t payload[] = {
        status->signal.rssi_dbm_negated,
        0, /* no second antenna */
        status->signal.quality_percent,
        (uint8_t)status->signal.snr_db,
        0, /* active antenna */
        (uint8_t)air_rate_at(status->rate_index)->id,
        status->signal.uplink_power,
        0, /* the downlink is only known to the transmitter */
        0,
        0,
    };
    uint8_t frame[CRSF_MAX_FRAME_SIZE];

    if (is_crsf())
    {
        const uint8_t size = crsf_frame_build(frame, CRSF_TYPE_LINK_STATISTICS, payload, sizeof(payload));
        (void)fc_uart_write(frame, size);
    }
}

void fc_port_send_frame(const uint8_t *frame)
{
    uint8_t copy[CRSF_MAX_FRAME_SIZE];

    if (is_crsf())
    {
        memcpy(copy, frame, crsf_frame_size(frame));
        copy[0] = CRSF_SYNC_BYTE; /* frames from the radio may start with an address */
        (void)fc_uart_write(copy, crsf_frame_size(copy));
    }
}

/* --------------------------------------------------------------- reception */

/* The board may or may not invert this direction, so try both. */
static void search_polarity(uint32_t now_ms)
{
    if (now_ms - port.last_frame_received_ms > POLARITY_SEARCH_PERIOD_MS)
    {
        port.last_frame_received_ms = now_ms;
        port.is_receive_inverted = !port.is_receive_inverted;
        fc_uart_set_receive_inversion(port.is_receive_inverted);
    }
}

void fc_port_poll(uint32_t now_ms, void (*on_frame)(const uint8_t *frame))
{
    uint8_t byte;

    if (!is_crsf())
    {
        return; /* SBUS has no way back, and UART0 talks to the EC */
    }
    while (fc_uart_read(&byte))
    {
        if (crsf_parser_push(&port.parser, byte))
        {
            port.last_frame_received_ms = now_ms;
            on_frame(port.parser.frame);
        }
    }
    search_polarity(now_ms);
}
