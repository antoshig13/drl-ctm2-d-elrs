/*
 * Decides what goes into each telemetry slot: link statistics at regular
 * intervals and, in between, pieces of the CRSF frame that is being sent.
 */
#ifndef LINK_DOWNLINK_H
#define LINK_DOWNLINK_H

#include <stdbool.h>
#include <stdint.h>

#include "elrs/ota_codec.h"
#include "elrs/stubborn_sender.h"

#define DOWNLINK_MAX_MESSAGE_LENGTH 64U

/* Value of the telemetry ratio when the transmitter disabled telemetry. */
#define TELEMETRY_RATIO_OFF 1U

typedef struct
{
    stubborn_sender_t sender;
    uint8_t message[DOWNLINK_MAX_MESSAGE_LENGTH];
    uint8_t telemetry_ratio; /* one telemetry slot every this many slots */
    uint8_t max_burst;       /* data packets between two link statistics packets */
    uint8_t burst_count;
    bool is_link_stats_next;
} downlink_t;

void downlink_init(downlink_t *downlink);

/* Call whenever the packet rate or the telemetry ratio changes. */
void downlink_configure(downlink_t *downlink, bool is_full_resolution, uint32_t packet_interval_us,
                        uint8_t telemetry_ratio);

bool downlink_is_idle(const downlink_t *downlink);

/* Copies the message. Only while idle. */
void downlink_start_message(downlink_t *downlink, const uint8_t *message, uint8_t length);

bool downlink_is_telemetry_slot(const downlink_t *downlink, uint8_t nonce);

/* Fills in a complete packet including its checksum. */
void downlink_build_packet(downlink_t *downlink, const ota_codec_t *codec, uint8_t nonce, bool uplink_confirm,
                           const ota_link_stats_t *stats, ota_packet_t *packet);

#endif
