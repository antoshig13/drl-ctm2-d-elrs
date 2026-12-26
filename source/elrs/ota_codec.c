#include "elrs/ota_codec.h"

#include <stddef.h>

#define CRC14_POLYNOMIAL 0x2E57U
#define CRC16_POLYNOMIAL 0x3D65U
#define STANDARD_CRC_LENGTH offsetof(ota_standard_packet_t, crc_low)
#define FULL_CRC_LENGTH offsetof(ota_full_packet_t, crc)

#define CHANNELS_PER_GROUP 4U
#define CHANNEL_ARM 4U        /* CH5, the low latency switch */
#define FIRST_SLOW_SWITCH 5U  /* CH6 */
#define LAST_SLOW_SWITCH 11U  /* CH12 */
#define CHANNEL_ARM_COPY 13U  /* CH14 repeats the arm state */
#define WIDE_POWER_SLOT 7U
#define STANDARD_ACK_BIT 0x40U

void ota_codec_init(ota_codec_t *codec)
{
    crc_wide_init(&codec->standard_crc, 14, CRC14_POLYNOMIAL);
    crc_wide_init(&codec->full_crc, 16, CRC16_POLYNOMIAL);
    codec->crc_seed = 0;
    ota_codec_set_format(codec, OTA_STANDARD_PACKET_SIZE, SWITCH_MODE_WIDE_OR_8CH);
}

void ota_codec_set_crc_seed(ota_codec_t *codec, uint16_t crc_seed)
{
    codec->crc_seed = crc_seed;
}

static uint8_t channel_count_of_full_mode(ota_switch_mode_t switch_mode)
{
    switch (switch_mode)
    {
    case SWITCH_MODE_HYBRID_OR_16CH:
        return 16;
    case SWITCH_MODE_12CH:
        return 12;
    default:
        return 8;
    }
}

void ota_codec_set_format(ota_codec_t *codec, uint8_t packet_size, ota_switch_mode_t switch_mode)
{
    codec->is_full_resolution = (packet_size == OTA_FULL_PACKET_SIZE);
    codec->switch_mode = switch_mode;
    codec->channel_count = codec->is_full_resolution ? channel_count_of_full_mode(switch_mode) : 12;
}

ota_packet_type_t ota_codec_packet_type(const ota_packet_t *packet)
{
    return (ota_packet_type_t)packet->standard.type;
}

/* Sync packets are readable without knowing the nonce, all others are tied to it. */
static uint16_t packet_crc_seed(const ota_codec_t *codec, const ota_packet_t *packet, uint8_t nonce)
{
    const bool is_sync = ota_codec_packet_type(packet) == PACKET_TYPE_SYNC;

    return codec->crc_seed ^ (is_sync ? 0U : nonce);
}

static uint16_t standard_packet_crc(const ota_codec_t *codec, const ota_packet_t *packet, uint8_t nonce)
{
    return crc_wide_compute(&codec->standard_crc, packet->bytes, STANDARD_CRC_LENGTH,
                            packet_crc_seed(codec, packet, nonce));
}

static uint16_t full_packet_crc(const ota_codec_t *codec, const ota_packet_t *packet, uint8_t nonce)
{
    return crc_wide_compute(&codec->full_crc, packet->bytes, FULL_CRC_LENGTH, packet_crc_seed(codec, packet, nonce));
}

bool ota_codec_is_valid(const ota_codec_t *codec, ota_packet_t *packet, uint8_t nonce)
{
    if (codec->is_full_resolution)
    {
        return packet->full.crc == full_packet_crc(codec, packet, nonce);
    }

    const uint16_t received = (uint16_t)((packet->standard.crc_high << 8) | packet->standard.crc_low);
    packet->standard.crc_high = 0; /* the sender computed the checksum with these bits cleared */
    return received == standard_packet_crc(codec, packet, nonce);
}

void ota_codec_seal(const ota_codec_t *codec, ota_packet_t *packet, uint8_t nonce)
{
    if (codec->is_full_resolution)
    {
        packet->full.crc = full_packet_crc(codec, packet, nonce);
        return;
    }

    packet->standard.crc_high = 0;
    const uint16_t crc = standard_packet_crc(codec, packet, nonce);
    packet->standard.crc_high = (uint8_t)(crc >> 8) & 0x3FU;
    packet->standard.crc_low = (uint8_t)crc;
}

static void unpack_four_channels(const ota_four_channels_t *packed, uint16_t values[CHANNELS_PER_GROUP])
{
    uint32_t bits = 0;
    unsigned bit_count = 0;
    unsigned byte_index = 0;

    for (unsigned channel = 0; channel < CHANNELS_PER_GROUP; channel++)
    {
        while (bit_count < 10U)
        {
            bits |= (uint32_t)packed->raw[byte_index++] << bit_count;
            bit_count += 8U;
        }
        values[channel] = (uint16_t)(bits & RC_10BIT_MAX);
        bits >>= 10;
        bit_count -= 10U;
    }
}

/* Sticks of standard packets are 10-bit values covering 988..2012 us. */
static void read_standard_sticks(const ota_standard_packet_t *packet, rc_channels_t *channels)
{
    uint16_t sticks[CHANNELS_PER_GROUP];

    unpack_four_channels(&packet->rc.channels, sticks);
    for (unsigned i = 0; i < CHANNELS_PER_GROUP; i++)
    {
        channels->values[i] = rc_from_10bit(sticks[i]);
    }
    channels->values[CHANNEL_ARM] = rc_from_bool(packet->rc.is_armed);
    channels->values[CHANNEL_ARM_COPY] = channels->values[CHANNEL_ARM];
}

/* Hybrid: 3 bits of switch index and 3 bits of value; the last switch gets 4 bits. */
static void read_hybrid_switch(uint8_t switches, rc_channels_t *channels)
{
    const uint8_t index = (switches >> 3) & 0x07U;

    if (index >= 6U)
    {
        channels->values[LAST_SLOW_SWITCH] = rc_from_steps(switches & 0x0FU, 15);
    }
    else
    {
        channels->values[FIRST_SLOW_SWITCH + index] = rc_from_switch_code(switches & 0x07U);
    }
}

/* Wide: a 6-bit value whose switch index follows from the nonce: 0..7, then 1..7,0. */
static uint8_t wide_switch_index(uint8_t nonce)
{
    return (uint8_t)(((nonce & 0x07U) + ((nonce >> 3) & 0x01U)) % 8U);
}

static void read_wide_switch(uint8_t switches, uint8_t nonce, rc_channels_t *channels, ota_rc_info_t *info)
{
    const uint8_t index = wide_switch_index(nonce);
    const uint8_t value = switches & 0x3FU;

    if (index == WIDE_POWER_SLOT)
    {
        info->has_uplink_power = true;
        info->uplink_power = value;
    }
    else
    {
        channels->values[FIRST_SLOW_SWITCH + index] = rc_from_steps(value, 63);
    }
}

static ota_rc_info_t read_standard_channels(const ota_codec_t *codec, const ota_standard_packet_t *packet,
                                            uint8_t nonce, rc_channels_t *channels)
{
    const uint8_t switches = packet->rc.switches;
    ota_rc_info_t info = {
        .is_armed = packet->rc.is_armed != 0U,
        .stubborn_ack = (switches & STANDARD_ACK_BIT) != 0U,
    };

    read_standard_sticks(packet, channels);
    if (codec->switch_mode == SWITCH_MODE_WIDE_OR_8CH)
    {
        read_wide_switch(switches, nonce, channels, &info);
    }
    else
    {
        read_hybrid_switch(switches, channels);
    }
    return info;
}

/* Channels of full resolution packets cover the entire CRSF range in steps of two. */
static void read_full_group(const ota_four_channels_t *packed, uint16_t *destination)
{
    uint16_t values[CHANNELS_PER_GROUP];

    unpack_four_channels(packed, values);
    for (unsigned i = 0; i < CHANNELS_PER_GROUP; i++)
    {
        destination[i] = (uint16_t)(values[i] << 1);
    }
}

static ota_rc_info_t read_full_channels(ota_codec_t *codec, const ota_full_packet_t *packet, rc_channels_t *channels)
{
    const bool is_high_aux = packet->rc.is_high_aux != 0U;
    unsigned first_low = 0;
    unsigned first_high = is_high_aux ? 8U : 4U;

    if (codec->switch_mode == SWITCH_MODE_HYBRID_OR_16CH)
    {
        first_low = is_high_aux ? 8U : 0U;
        first_high = first_low + CHANNELS_PER_GROUP;
    }
    else
    {
        if (is_high_aux)
        {
            codec->channel_count = 12; /* the transmitter alternates, so this is 12 channel mode */
        }
        channels->values[CHANNEL_ARM_COPY] = rc_from_bool(packet->rc.is_armed);
    }

    read_full_group(&packet->rc.channels_low, &channels->values[first_low]);
    read_full_group(&packet->rc.channels_high, &channels->values[first_high]);

    return (ota_rc_info_t){
        .is_armed = packet->rc.is_armed != 0U,
        .stubborn_ack = packet->rc.stubborn_ack != 0U,
        .has_uplink_power = true,
        .uplink_power = (uint8_t)(packet->rc.uplink_power + 1U),
    };
}

ota_rc_info_t ota_codec_read_channels(ota_codec_t *codec, const ota_packet_t *packet, uint8_t nonce,
                                      rc_channels_t *channels)
{
    return codec->is_full_resolution ? read_full_channels(codec, &packet->full, channels)
                                     : read_standard_channels(codec, &packet->standard, nonce, channels);
}

const ota_sync_t *ota_codec_read_sync(const ota_codec_t *codec, const ota_packet_t *packet)
{
    return codec->is_full_resolution ? &packet->full.sync.sync : &packet->standard.sync;
}

ota_data_view_t ota_codec_read_data(const ota_codec_t *codec, const ota_packet_t *packet)
{
    if (codec->is_full_resolution)
    {
        return (ota_data_view_t){packet->full.data.package_index, packet->full.data.payload, OTA_FULL_DATA_SIZE};
    }
    return (ota_data_view_t){packet->standard.data.package_index, packet->standard.data.payload,
                             OTA_STANDARD_DATA_SIZE};
}

ota_payload_slot_t ota_codec_data_slot(const ota_codec_t *codec, ota_packet_t *packet)
{
    if (codec->is_full_resolution)
    {
        return (ota_payload_slot_t){packet->full.data.payload, sizeof(packet->full.data.payload)};
    }
    return (ota_payload_slot_t){packet->standard.data.payload, sizeof(packet->standard.data.payload)};
}

void ota_codec_write_data_header(const ota_codec_t *codec, ota_packet_t *packet, uint8_t package_index,
                                 bool stubborn_ack)
{
    if (codec->is_full_resolution)
    {
        packet->full.data.type = PACKET_TYPE_DATA;
        packet->full.data.package_index = package_index & 0x1FU;
        packet->full.data.stubborn_ack = stubborn_ack;
        return;
    }
    packet->standard.type = PACKET_TYPE_DATA;
    packet->standard.data.package_index = package_index & 0x7FU;
    packet->standard.data.stubborn_ack = stubborn_ack;
}

ota_payload_slot_t ota_codec_link_stats_slot(const ota_codec_t *codec, ota_packet_t *packet)
{
    if (codec->is_full_resolution)
    {
        return (ota_payload_slot_t){packet->full.link_stats.payload, sizeof(packet->full.link_stats.payload)};
    }
    return (ota_payload_slot_t){packet->standard.link_stats.payload, sizeof(packet->standard.link_stats.payload)};
}

void ota_codec_write_link_stats_header(const ota_codec_t *codec, ota_packet_t *packet, uint8_t package_index,
                                       bool stubborn_ack, const ota_link_stats_t *stats)
{
    if (codec->is_full_resolution)
    {
        packet->full.link_stats.type = PACKET_TYPE_LINK_STATS;
        packet->full.link_stats.package_index = package_index & 0x1FU;
        packet->full.link_stats.stubborn_ack = stubborn_ack;
        packet->full.link_stats.stats = *stats;
        return;
    }
    packet->standard.type = PACKET_TYPE_LINK_STATS;
    packet->standard.link_stats.package_index = package_index & 0x7FU;
    packet->standard.link_stats.stubborn_ack = stubborn_ack;
    packet->standard.link_stats.stats = *stats;
}
