/*
 * What the ELRS link needs from a LoRa radio.
 *
 * The callbacks run in interrupt context, at the same priority as the hop timer.
 * All other functions must be called from there or inside a critical section.
 */
#ifndef DRIVERS_RADIO_H
#define DRIVERS_RADIO_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    uint32_t frequency_hz;
    uint8_t spreading_factor;
    uint8_t coding_rate_denominator;
    uint8_t preamble_symbols;
    uint8_t payload_length;
} radio_config_t;

typedef struct
{
    const uint8_t *payload;
    uint32_t received_at_us;
    int16_t rssi_dbm;
    int8_t snr_quarter_db;
} radio_packet_t;

typedef struct
{
    void (*on_packet_received)(const radio_packet_t *packet);
    void (*on_packet_sent)(void);
} radio_events_t;

typedef struct
{
    uint16_t errors;         /* as the radio reports them, 0 is good */
    int16_t rssi_dbm;        /* on the channel right now */
    uint32_t preamble_count; /* LoRa preambles heard since the start */
    uint32_t interrupts_seen; /* every interrupt flag the radio has raised */
    uint32_t handled_events;  /* packets received or sent, announced by the interrupt pin */
    uint32_t polled_events;   /* the same, found without the interrupt pin */
    uint32_t sent_packets;    /* confirmed by the radio */
    uint32_t settings;        /* sync word, IQ and modulation registers, one byte each */
    uint8_t status;           /* mode and result of the last command */
} radio_health_t;

/* False when no radio answers. */
bool radio_init(const radio_events_t *events, int8_t power_dbm);

/* Applies the settings and leaves the radio in standby. */
void radio_configure(const radio_config_t *config);

/* Leaves the radio in standby; receiving or sending makes the change effective. */
void radio_set_frequency(uint32_t frequency_hz);

void radio_start_receiving(void);

/*
 * Finds events that the interrupt pin did not announce. Call this from the main
 * loop as often as possible, it takes care of locking and of its own rate.
 */
void radio_poll(void);

/* The payload has the length given to radio_configure(). */
void radio_send(const uint8_t *payload);

void radio_set_power(int8_t power_dbm);

/* For diagnostics. Takes about 0.1 ms. */
radio_health_t radio_read_health(void);

#endif
