/*
 * A receiver, an ELRS transmitter and the air between them, in virtual time.
 *
 * The receiver is this firmware on fake drivers. The transmitter follows the slot
 * logic of ExpressLRS tx_main.cpp and builds its packets with the original code.
 */
#ifndef TESTS_SIMULATION_H
#define TESTS_SIMULATION_H

#include <stdbool.h>
#include <stdint.h>

#include "link/receiver_link.h"

#define RECEIVER_UID ((elrs_uid_t){{0x11, 0x22, 0x33, 0x44, 0x55, 0x66}})

typedef struct
{
    elrs_uid_t uid;
    uint8_t rate_index;      /* index into our own table of rates */
    uint8_t switch_mode;
    uint8_t telemetry_ratio; /* 1 is off */
    int model_id;            /* negative: no model match */
    bool is_binding;
    uint32_t channels[16];
    bool is_armed;
} transmitter_config_t;

typedef struct
{
    int packets_sent;
    int telemetry_expected;
    int telemetry_received;
    int telemetry_late; /* arrived after the next slot had started */
    int messages_received;
    uint8_t last_message[64];
    uint8_t reported_link_quality;
    uint8_t reported_rssi;
    bool reported_model_match;
} transmitter_stats_t;

typedef struct
{
    int receiver_drift_ppm;
    int receiver_drift_ppm_per_s; /* while it warms up or cools down */
    bool has_reference_clock; /* the receiver measures its clock against the radio's oscillator */
    int reception_jitter_us; /* packets are noticed up to this much later */
    int packet_loss_percent;
    int8_t receiver_rssi_dbm;
} environment_t;

typedef struct
{
    int channel_updates;
    rc_channels_t last_channels;
    int uplink_messages;
    uint8_t last_uplink_message[LINK_MAX_UPLINK_MESSAGE_LENGTH];
} receiver_stats_t;

extern environment_t environment;
extern transmitter_config_t transmitter;
extern transmitter_stats_t transmitter_stats;
extern receiver_stats_t receiver_stats;

/* Sets everything back to a quiet, bound pair with the transmitter switched off. */
void simulation_reset(uint8_t rate_index, uint8_t first_receiver_rate_index);

/* The receiver knows that its clock is inaccurate; set environment.receiver_drift_ppm afterwards. */
void simulation_reset_without_crystal(uint8_t rate_index, uint8_t first_receiver_rate_index);
void simulation_run_ms(uint32_t duration_ms);

/* Returns the time it took, or limit_ms when the state was not reached. */
uint32_t simulation_run_until(link_state_t state, uint32_t limit_ms);

/* Applies changes of the transmitter configuration that restart its timer. */
void transmitter_switch_on(void);
void transmitter_switch_off(void);
void transmitter_send_message(const uint8_t *message, uint8_t length);
bool transmitter_is_sending_message(void);

#endif
