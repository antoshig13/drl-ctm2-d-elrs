/*
 * The ELRS receiver: finds the transmitter, stays in step with it, receives
 * channels and data, and sends telemetry.
 *
 * Packets and slots are handled in interrupt context. All functions below are
 * for the main loop and take care of locking themselves.
 */
#ifndef LINK_RECEIVER_LINK_H
#define LINK_RECEIVER_LINK_H

#include <stdbool.h>
#include <stdint.h>

#include "drivers/radio.h"
#include "elrs/air_rates.h"
#include "elrs/hopping.h"
#include "elrs/rc_channels.h"
#include "elrs/uid.h"

#define LINK_MAX_UPLINK_MESSAGE_LENGTH 65U

#define LINK_COUNTERS_PACKET_BYTES 8U

/* Accepts packets for any model. */
#define LINK_MODEL_ID_ANY 0xFFU

typedef enum
{
    LINK_DISCONNECTED, /* searching for a transmitter */
    LINK_TENTATIVE,    /* got a sync packet, aligning the timer */
    LINK_CONNECTED,
} link_state_t;

typedef struct
{
    uint8_t rssi_dbm_negated; /* 80 means -80 dBm */
    uint8_t quality_percent;
    int8_t snr_db;
    uint8_t uplink_power; /* CRSF power level of the transmitter */
} link_signal_t;

/* A consistent view of the link. */
typedef struct
{
    link_state_t state;
    bool is_binding;
    bool has_model_match;
    bool is_armed; /* only ever true while connected */
    uint8_t rate_index;
    uint8_t telemetry_ratio;
    uint8_t channel_count;
    link_signal_t signal;
} link_status_t;

typedef struct
{
    elrs_uid_t uid;
    rf_domain_t domain;
    uint8_t model_id;
    uint8_t first_rate_index; /* the rate to try first */
    bool is_clock_inaccurate; /* measure the clock against the transmitter's */
} link_settings_t;

typedef struct
{
    /* New channels are ready for the flight controller. Runs in interrupt context. */
    void (*on_channels)(const rc_channels_t *channels, const link_status_t *status);
} link_events_t;

/* For diagnostics. */
typedef struct
{
    uint32_t packets;       /* everything that looked like a packet to the radio */
    uint32_t valid_packets; /* with the right checksum */
    uint32_t bind_packets;
    uint32_t sync_packets;
    uint32_t telemetry_packets; /* handed to the radio for sending */
    uint32_t lost_connections;
    int32_t clock_error_ppm; /* 0 unless measured */
    int32_t last_rssi_dbm;
    uint8_t last_packet[LINK_COUNTERS_PACKET_BYTES];
} link_counters_t;

/* Hand these to radio_init(). */
const radio_events_t *receiver_link_radio_events(void);

/* Call before radio_init(), because the radio interrupt uses the link. */
void receiver_link_init(const link_settings_t *settings, const link_events_t *events);

/* Starts searching. The radio and the hop timer have to be ready. */
void receiver_link_start(uint32_t now_ms);

/*
 * The error of the receiver's clock, measured against an accurate one. It is used
 * instead of the time between packets, until that clock is lost.
 */
void receiver_link_set_clock_error(int32_t error_ppm);
void receiver_link_lose_reference_clock(void);

/* Handles timeouts and state changes. Call about once per millisecond. */
void receiver_link_poll(uint32_t now_ms);

link_status_t receiver_link_status(void);
link_counters_t receiver_link_counters(void);

void receiver_link_enter_binding(void);

/* True once after a bind packet arrived; the link has already switched to the new UID. */
bool receiver_link_take_new_uid(elrs_uid_t *uid);

/* Restarts the search with a different UID. */
void receiver_link_set_uid(const elrs_uid_t *uid);
void receiver_link_set_model_id(uint8_t model_id);

/* Copies the next message from the transmitter. False when there is none. */
bool receiver_link_take_message(uint8_t message[LINK_MAX_UPLINK_MESSAGE_LENGTH]);

/* Queues a message for the transmitter. False while the previous one is on its way. */
bool receiver_link_send_message(const uint8_t *message, uint8_t length);

#endif
