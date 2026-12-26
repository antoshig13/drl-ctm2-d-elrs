/*
 * Packs and unpacks over-the-air packets.
 *
 * The codec knows the packet size, the switch encoding and the checksum seed.
 * It does not know anything about timing or the radio.
 */
#ifndef ELRS_OTA_CODEC_H
#define ELRS_OTA_CODEC_H

#include <stdbool.h>
#include <stdint.h>

#include "elrs/crc.h"
#include "elrs/ota_packet.h"
#include "elrs/rc_channels.h"

typedef struct
{
    crc_wide_t standard_crc;
    crc_wide_t full_crc;
    uint16_t crc_seed;
    bool is_full_resolution;
    ota_switch_mode_t switch_mode;
    uint8_t channel_count;
} ota_codec_t;

/* What a channels packet tells the receiver besides the channels themselves. */
typedef struct
{
    bool is_armed;
    bool stubborn_ack;
    bool has_uplink_power;
    uint8_t uplink_power;
} ota_rc_info_t;

/* A view of a data packet that is the same for both packet sizes. */
typedef struct
{
    uint8_t package_index;
    const uint8_t *payload;
    uint8_t payload_length;
} ota_data_view_t;

/* Where to write the payload of an outgoing packet. */
typedef struct
{
    uint8_t *payload;
    uint8_t payload_length;
} ota_payload_slot_t;

void ota_codec_init(ota_codec_t *codec);
void ota_codec_set_crc_seed(ota_codec_t *codec, uint16_t crc_seed);
void ota_codec_set_format(ota_codec_t *codec, uint8_t packet_size, ota_switch_mode_t switch_mode);

/* Both may temporarily modify the checksum bits of the packet. */
bool ota_codec_is_valid(const ota_codec_t *codec, ota_packet_t *packet, uint8_t nonce);
void ota_codec_seal(const ota_codec_t *codec, ota_packet_t *packet, uint8_t nonce);

ota_packet_type_t ota_codec_packet_type(const ota_packet_t *packet);
ota_rc_info_t ota_codec_read_channels(ota_codec_t *codec, const ota_packet_t *packet, uint8_t nonce,
                                      rc_channels_t *channels);
const ota_sync_t *ota_codec_read_sync(const ota_codec_t *codec, const ota_packet_t *packet);
ota_data_view_t ota_codec_read_data(const ota_codec_t *codec, const ota_packet_t *packet);

/* Outgoing packets: take the payload slot, fill it, then write the header. */
ota_payload_slot_t ota_codec_data_slot(const ota_codec_t *codec, ota_packet_t *packet);
void ota_codec_write_data_header(const ota_codec_t *codec, ota_packet_t *packet, uint8_t package_index,
                                 bool stubborn_ack);
ota_payload_slot_t ota_codec_link_stats_slot(const ota_codec_t *codec, ota_packet_t *packet);
void ota_codec_write_link_stats_header(const ota_codec_t *codec, ota_packet_t *packet, uint8_t package_index,
                                       bool stubborn_ack, const ota_link_stats_t *stats);

#endif
