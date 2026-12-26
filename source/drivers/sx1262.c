/* Implements radio.h with the SX1262: LoRa, 500 kHz, fixed length, no hardware checksum. */
#include <stddef.h>

#include "board/interrupt_priorities.h"
#include "drivers/critical_section.h"
#include "drivers/pin.h"
#include "drivers/pin_finder.h"
#include "drivers/radio.h"
#include "drivers/sx1262_spi.h"
#include "drivers/time.h"

/* ---------------------------------------------------- commands and values */

typedef enum
{
    SET_STANDBY = 0x80,
    SET_RX = 0x82,
    SET_TX = 0x83,
    SET_RF_FREQUENCY = 0x86,
    CLEAR_DEVICE_ERRORS = 0x07,
    CALIBRATE = 0x89,
    CALIBRATE_IMAGE = 0x98,
    SET_PACKET_TYPE = 0x8A,
    SET_MODULATION_PARAMS = 0x8B,
    SET_PACKET_PARAMS = 0x8C,
    SET_TX_PARAMS = 0x8E,
    SET_BUFFER_BASE_ADDRESS = 0x8F,
    SET_FALLBACK_MODE = 0x93,
    SET_PA_CONFIG = 0x95,
    SET_DIO3_AS_TCXO_CONTROL = 0x97,
    SET_DIO2_AS_RF_SWITCH = 0x9D,
    SET_DIO_IRQ_PARAMS = 0x08,
    CLEAR_IRQ_STATUS = 0x02,
    GET_IRQ_STATUS = 0x12,
    GET_RX_BUFFER_STATUS = 0x13,
    GET_PACKET_STATUS = 0x14,
    GET_RSSI = 0x15,
    GET_DEVICE_ERRORS = 0x17,
} sx1262_command_t;

typedef enum
{
    REGISTER_IQ_POLARITY = 0x0736,
    REGISTER_SYNC_WORD_HIGH = 0x0740,
    REGISTER_SYNC_WORD_LOW = 0x0741,
    REGISTER_TX_MODULATION = 0x0889,
    REGISTER_RX_GAIN = 0x08AC,
    REGISTER_TX_CLAMP = 0x08D8,
    REGISTER_OVER_CURRENT = 0x08E7,
} sx1262_register_t;

#define STANDBY_RC 0x00U
#define STANDBY_CRYSTAL 0x01U
#define PACKET_TYPE_LORA 0x01U
#define BANDWIDTH_500_KHZ 0x06U
#define HEADER_IMPLICIT 0x01U
#define CRC_OFF 0x00U
#define IQ_STANDARD 0x00U
#define FALLBACK_TO_FREQUENCY_SYNTHESIS 0x40U
#define TCXO_VOLTAGE_3V3 0x07U
#define PA_RAMP_40_US 0x02U
#define RX_GAIN_BOOSTED 0x96U
#define OVER_CURRENT_140_MA 0x38U

#define IRQ_TX_DONE 0x0001U
#define IRQ_RX_DONE 0x0002U
#define IRQ_PREAMBLE_DETECTED 0x0004U
#define IRQ_ALL_LORA 0x02FFU
#define IRQ_ALL 0x43FFU

/* The sync word registers after a reset, 0x1424, tell whether a radio is there. */
#define SYNC_WORD_HIGH_PRIVATE 0x14U
#define SYNC_WORD_LOW_PRIVATE 0x24U

/* The transmit and receive data share one buffer. */
#define TX_BUFFER_OFFSET 0x00U
#define RX_BUFFER_OFFSET 0x80U
#define MAX_PAYLOAD_LENGTH 32U

#define CRYSTAL_HZ 32000000U
#define FREQUENCY_STEP_BITS 25U /* the frequency register counts steps of crystal / 2^25 */

#define MAX_INTERRUPTS_IN_A_ROW 4U

/* Without the interrupt pin the poll replaces it and has to be as quick as the link needs. */
#define POLL_PERIOD_US 20U
#define POLL_PERIOD_WITH_INTERRUPT_US 5000U

typedef struct
{
    radio_events_t events;
    uint8_t payload_length;
    uint32_t preamble_count;
    uint32_t interrupts_seen;
    uint32_t handled_events;
    uint32_t polled_events;
    uint32_t sent_packets;
    bool is_interrupt_working;
    bool is_event_waiting; /* seen by the poll, left for the interrupt */
    uint32_t event_seen_at_us;
    uint32_t polled_at_us;
} sx1262_t;

static sx1262_t radio;

/* --------------------------------------------------------------- set-up */

static void write_command_1(sx1262_command_t command, uint8_t parameter)
{
    sx1262_write_command((uint8_t)command, &parameter, 1);
}

static void change_register_bits(sx1262_register_t address, uint8_t bits_to_clear, uint8_t bits_to_set)
{
    const uint8_t value = sx1262_read_register((uint16_t)address);

    sx1262_write_register((uint16_t)address, (uint8_t)((value & ~bits_to_clear) | bits_to_set));
}

static bool is_radio_present(void)
{
    return sx1262_read_register(REGISTER_SYNC_WORD_HIGH) == SYNC_WORD_HIGH_PRIVATE &&
           sx1262_read_register(REGISTER_SYNC_WORD_LOW) == SYNC_WORD_LOW_PRIVATE;
}

/* The radio supplies its 32 MHz oscillator from DIO3 and has to know how long it takes to start. */
static void start_oscillator_and_calibrate(void)
{
    static const uint8_t TCXO_CONTROL[] = {TCXO_VOLTAGE_3V3, 0x00, 0x01, 0x40}; /* 320 * 15.625 us = 5 ms */
    static const uint8_t NO_ERRORS[] = {0x00, 0x00};
    static const uint8_t BAND_902_928_MHZ[] = {0xE1, 0xE9};
    static const uint8_t CALIBRATE_ALL_BLOCKS = 0x7F;

    sx1262_write_command(SET_DIO3_AS_TCXO_CONTROL, TCXO_CONTROL, sizeof(TCXO_CONTROL));
    /* The oscillator was missing when the radio started, which it reports as an error. */
    sx1262_write_command(CLEAR_DEVICE_ERRORS, NO_ERRORS, sizeof(NO_ERRORS));
    write_command_1(CALIBRATE, CALIBRATE_ALL_BLOCKS);
    write_command_1(SET_STANDBY, STANDBY_CRYSTAL);
    sx1262_write_command(CALIBRATE_IMAGE, BAND_902_928_MHZ, sizeof(BAND_902_928_MHZ));
}

static void configure_power_amplifier(void)
{
    static const uint8_t SX1262_22_DBM[] = {0x04, 0x07, 0x00, 0x01};

    sx1262_write_command(SET_PA_CONFIG, SX1262_22_DBM, sizeof(SX1262_22_DBM));
    sx1262_write_register(REGISTER_OVER_CURRENT, OVER_CURRENT_140_MA);
    change_register_bits(REGISTER_TX_CLAMP, 0x00, 0x1E); /* datasheet 15.2: better antenna mismatch tolerance */
}

static void configure_interrupts(void)
{
    static const uint8_t INTERRUPTS[] = {
        IRQ_ALL_LORA >> 8, IRQ_ALL_LORA & 0xFFU, /* recorded */
        0x00, IRQ_TX_DONE | IRQ_RX_DONE,         /* on DIO1 */
        0x00, 0x00,                              /* on DIO2 */
        0x00, 0x00,                              /* on DIO3 */
    };

    sx1262_write_command(SET_DIO_IRQ_PARAMS, INTERRUPTS, sizeof(INTERRUPTS));
    pin_enable_rising_edge_interrupt(PIN_RADIO_DIO1);
    NVIC_SetPriority(RADIO_DIO1_IRQ, IRQ_PRIORITY_LINK);
    NVIC_EnableIRQ(RADIO_DIO1_IRQ);
}

bool radio_init(const radio_events_t *events, int8_t power_dbm)
{
    static const uint8_t BUFFER_OFFSETS[] = {TX_BUFFER_OFFSET, RX_BUFFER_OFFSET};

    radio.events = *events;
    sx1262_spi_init();
    sx1262_reset();
    write_command_1(SET_STANDBY, STANDBY_RC);
    if (!is_radio_present())
    {
        return false;
    }

    start_oscillator_and_calibrate();
    write_command_1(SET_DIO2_AS_RF_SWITCH, 1);
    write_command_1(SET_PACKET_TYPE, PACKET_TYPE_LORA);
    sx1262_write_command(SET_BUFFER_BASE_ADDRESS, BUFFER_OFFSETS, sizeof(BUFFER_OFFSETS));
    configure_power_amplifier();
    radio_set_power(power_dbm);
    sx1262_write_register(REGISTER_RX_GAIN, RX_GAIN_BOOSTED);
    /* Standby would switch the oscillator off and delay the next transmission. */
    write_command_1(SET_FALLBACK_MODE, FALLBACK_TO_FREQUENCY_SYNTHESIS);
    configure_interrupts();
    pin_finder_init();
    return true;
}

void radio_set_power(int8_t power_dbm)
{
    const uint8_t parameters[] = {(uint8_t)power_dbm, PA_RAMP_40_US};

    sx1262_write_command(SET_TX_PARAMS, parameters, sizeof(parameters));
}

/* ------------------------------------------------------------- operation */

static void clear_interrupts(uint16_t interrupts)
{
    const uint8_t parameters[] = {(uint8_t)(interrupts >> 8), (uint8_t)interrupts};

    sx1262_write_command(CLEAR_IRQ_STATUS, parameters, sizeof(parameters));
}

static void set_modulation(const radio_config_t *config)
{
    const uint8_t parameters[] = {
        config->spreading_factor,
        BANDWIDTH_500_KHZ,
        config->coding_rate_denominator - 4U, /* 4/5 is 1, 4/8 is 4 */
        0x00,                                 /* no low data rate optimisation */
    };

    sx1262_write_command(SET_MODULATION_PARAMS, parameters, sizeof(parameters));
    change_register_bits(REGISTER_TX_MODULATION, 0x04, 0x00); /* datasheet 15.1: for 500 kHz */
}

static void set_packet_format(const radio_config_t *config)
{
    const uint8_t parameters[] = {
        0x00, config->preamble_symbols, HEADER_IMPLICIT, config->payload_length, CRC_OFF, IQ_STANDARD,
    };

    sx1262_write_command(SET_PACKET_PARAMS, parameters, sizeof(parameters));
    change_register_bits(REGISTER_IQ_POLARITY, 0x00, 0x04); /* datasheet 15.4: for standard IQ */
}

void radio_configure(const radio_config_t *config)
{
    radio.payload_length = config->payload_length;
    write_command_1(SET_STANDBY, STANDBY_CRYSTAL);
    set_modulation(config);
    set_packet_format(config);
    radio_set_frequency(config->frequency_hz);
    clear_interrupts(IRQ_ALL);
}

/* The synthesiser only picks up a new frequency when it is started from standby. */
void radio_set_frequency(uint32_t frequency_hz)
{
    const uint32_t steps = (uint32_t)(((uint64_t)frequency_hz << FREQUENCY_STEP_BITS) / CRYSTAL_HZ);
    const uint8_t parameters[] = {
        (uint8_t)(steps >> 24), (uint8_t)(steps >> 16), (uint8_t)(steps >> 8), (uint8_t)steps,
    };

    write_command_1(SET_STANDBY, STANDBY_CRYSTAL);
    sx1262_write_command(SET_RF_FREQUENCY, parameters, sizeof(parameters));
}

void radio_start_receiving(void)
{
    static const uint8_t WITHOUT_END[] = {0xFF, 0xFF, 0xFF};

    sx1262_write_command(SET_RX, WITHOUT_END, sizeof(WITHOUT_END));
}

void radio_send(const uint8_t *payload)
{
    static const uint8_t NO_TIMEOUT[] = {0x00, 0x00, 0x00};

    write_command_1(SET_STANDBY, STANDBY_CRYSTAL); /* stops a reception in progress */
    sx1262_write_buffer(TX_BUFFER_OFFSET, payload, radio.payload_length);
    sx1262_write_command(SET_TX, NO_TIMEOUT, sizeof(NO_TIMEOUT));
}

/* ------------------------------------------------------------ interrupts */

/* The packet strength is only right above the noise floor, below it the SNR has to be added. */
static void read_signal(radio_packet_t *packet)
{
    uint8_t status[2]; /* average RSSI in -0.5 dBm, SNR in 0.25 dB */

    sx1262_read_command(GET_PACKET_STATUS, status, sizeof(status));
    packet->snr_quarter_db = (int8_t)status[1];
    packet->rssi_dbm = (int16_t)(-(int16_t)(status[0] / 2U));
    if (packet->snr_quarter_db < 0)
    {
        packet->rssi_dbm += packet->snr_quarter_db / 4;
    }
}

static void handle_reception(uint32_t received_at_us)
{
    uint8_t payload[MAX_PAYLOAD_LENGTH];
    uint8_t buffer_status[2]; /* length and offset of the packet */
    radio_packet_t packet = {.payload = payload, .received_at_us = received_at_us};

    sx1262_read_command(GET_RX_BUFFER_STATUS, buffer_status, sizeof(buffer_status));
    sx1262_read_buffer(buffer_status[1], payload, radio.payload_length);
    read_signal(&packet);
    radio.events.on_packet_received(&packet);
}

static uint16_t read_interrupts(void)
{
    uint8_t status[2];

    sx1262_read_command(GET_IRQ_STATUS, status, sizeof(status));
    const uint16_t interrupts = (uint16_t)((status[0] << 8) | status[1]);
    radio.interrupts_seen |= interrupts;
    return interrupts;
}

static uint16_t take_interrupts(void)
{
    const uint16_t interrupts = read_interrupts();

    clear_interrupts(interrupts);
    if ((interrupts & IRQ_PREAMBLE_DETECTED) != 0U)
    {
        radio.preamble_count++;
    }
    return interrupts;
}

static void handle_events(uint16_t interrupts, uint32_t happened_at_us)
{
    if ((interrupts & IRQ_TX_DONE) != 0U)
    {
        radio.sent_packets++;
        radio.events.on_packet_sent();
    }
    if ((interrupts & IRQ_RX_DONE) != 0U)
    {
        handle_reception(happened_at_us);
    }
}

void PORTD_IRQHandler(void)
{
    const uint32_t now_us = time_us();

    pin_clear_interrupt(PIN_RADIO_DIO1);
    /* DIO1 stays high, without a new edge, when an event arrives while an older one is handled. */
    for (unsigned i = 0; i < MAX_INTERRUPTS_IN_A_ROW && pin_read(PIN_RADIO_DIO1); i++)
    {
        const uint16_t interrupts = take_interrupts();

        if ((interrupts & (IRQ_TX_DONE | IRQ_RX_DONE)) != 0U)
        {
            radio.is_interrupt_working = true;
            radio.handled_events++;
        }
        handle_events(interrupts, now_us);
        time_delay_us(1); /* DIO1 needs a moment to fall */
    }
}

/* -------------------------------------------------------------- polling */

static void take_unannounced_event(uint32_t happened_at_us)
{
    const pin_levels_t while_high = pin_finder_read();
    const uint16_t interrupts = take_interrupts();
    time_delay_us(1);
    const pin_levels_t while_low = pin_finder_read();

    pin_finder_compare(&while_high, &while_low);
    radio.is_interrupt_working = false;
    radio.polled_events++;
    handle_events(interrupts, happened_at_us);
}

static void look_for_event(uint32_t now_us)
{
    if ((read_interrupts() & (IRQ_TX_DONE | IRQ_RX_DONE)) == 0U)
    {
        radio.is_event_waiting = false;
    }
    else if (!radio.is_event_waiting)
    {
        /* It may have happened just now. The interrupt gets its chance until the next poll. */
        radio.is_event_waiting = true;
        radio.event_seen_at_us = now_us;
    }
    else
    {
        radio.is_event_waiting = false;
        take_unannounced_event(radio.event_seen_at_us);
    }
}

void radio_poll(void)
{
    const uint32_t period_us = radio.is_interrupt_working ? POLL_PERIOD_WITH_INTERRUPT_US : POLL_PERIOD_US;
    const uint32_t now_us = time_us();

    if (!radio.is_event_waiting && now_us - radio.polled_at_us < period_us)
    {
        return;
    }
    radio.polled_at_us = now_us;

    const critical_section_t lock = critical_section_enter();
    if (!pin_read(PIN_RADIO_BUSY))
    {
        look_for_event(now_us);
    }
    critical_section_leave(lock);
}

/* ---------------------------------------------------------- diagnostics */

/* A preamble does not raise DIO1. Taking it here leaves the other events alone. */
static void count_preamble(void)
{
    if ((read_interrupts() & IRQ_PREAMBLE_DETECTED) != 0U)
    {
        clear_interrupts(IRQ_PREAMBLE_DETECTED);
        radio.preamble_count++;
    }
}

static uint32_t read_settings(void)
{
    return ((uint32_t)sx1262_read_register(REGISTER_SYNC_WORD_HIGH) << 24) |
           ((uint32_t)sx1262_read_register(REGISTER_SYNC_WORD_LOW) << 16) |
           ((uint32_t)sx1262_read_register(REGISTER_IQ_POLARITY) << 8) | sx1262_read_register(REGISTER_TX_MODULATION);
}

radio_health_t radio_read_health(void)
{
    uint8_t errors[2];
    uint8_t negated_half_dbm;

    count_preamble();
    sx1262_read_command(GET_DEVICE_ERRORS, errors, sizeof(errors));
    sx1262_read_command(GET_RSSI, &negated_half_dbm, sizeof(negated_half_dbm));
    return (radio_health_t){
        .errors = (uint16_t)((errors[0] << 8) | errors[1]),
        .rssi_dbm = (int16_t)(-(int16_t)(negated_half_dbm / 2U)),
        .preamble_count = radio.preamble_count,
        .interrupts_seen = radio.interrupts_seen,
        .handled_events = radio.handled_events,
        .polled_events = radio.polled_events,
        .sent_packets = radio.sent_packets,
        .settings = read_settings(),
        .status = sx1262_last_status(),
    };
}
