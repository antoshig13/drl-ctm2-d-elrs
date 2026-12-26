#include "link/downlink.h"

#include <string.h>

/* Link statistics have to reach the transmitter at least this often. */
#define LINK_STATS_PERIOD_MS 512U

void downlink_init(downlink_t *downlink)
{
    stubborn_sender_init(&downlink->sender, OTA_STANDARD_DOWNLINK_RESYNC_INDEX);
    downlink->telemetry_ratio = TELEMETRY_RATIO_OFF;
    downlink->max_burst = 1;
    downlink->burst_count = 0;
    downlink->is_link_stats_next = true;
}

static uint8_t max_burst_for(uint32_t packet_interval_us, uint8_t telemetry_ratio)
{
    const uint32_t packets_per_second = 1000000U / packet_interval_us;
    const uint32_t slots = LINK_STATS_PERIOD_MS * packets_per_second / telemetry_ratio / 1000U;

    return slots > 1U ? (uint8_t)(slots - 1U) : 1U;
}

void downlink_configure(downlink_t *downlink, bool is_full_resolution, uint32_t packet_interval_us,
                        uint8_t telemetry_ratio)
{
    downlink->telemetry_ratio = telemetry_ratio;
    downlink->max_burst = max_burst_for(packet_interval_us, telemetry_ratio);
    stubborn_sender_set_resync_index(&downlink->sender, is_full_resolution ? OTA_FULL_DOWNLINK_RESYNC_INDEX
                                                                           : OTA_STANDARD_DOWNLINK_RESYNC_INDEX);
    stubborn_sender_set_telemetry_rate(&downlink->sender, telemetry_ratio, downlink->max_burst);
}

bool downlink_is_idle(const downlink_t *downlink)
{
    return stubborn_sender_is_idle(&downlink->sender);
}

void downlink_start_message(downlink_t *downlink, const uint8_t *message, uint8_t length)
{
    memcpy(downlink->message, message, length);
    stubborn_sender_start(&downlink->sender, downlink->message, length);
}

bool downlink_is_telemetry_slot(const downlink_t *downlink, uint8_t nonce)
{
    return downlink->telemetry_ratio != TELEMETRY_RATIO_OFF && nonce % downlink->telemetry_ratio == 0U;
}

static void build_link_stats_packet(downlink_t *downlink, const ota_codec_t *codec, bool uplink_confirm,
                                    const ota_link_stats_t *stats, ota_packet_t *packet)
{
    const ota_payload_slot_t slot = ota_codec_link_stats_slot(codec, packet);
    const uint8_t package = stubborn_sender_next_payload(&downlink->sender, slot.payload, slot.payload_length);

    ota_codec_write_link_stats_header(codec, packet, package, uplink_confirm, stats);
    downlink->is_link_stats_next = false;
    downlink->burst_count = 1;
}

static void build_data_packet(downlink_t *downlink, const ota_codec_t *codec, bool uplink_confirm,
                              ota_packet_t *packet)
{
    const ota_payload_slot_t slot = ota_codec_data_slot(codec, packet);
    const uint8_t package = stubborn_sender_next_payload(&downlink->sender, slot.payload, slot.payload_length);

    ota_codec_write_data_header(codec, packet, package, uplink_confirm);
    if (downlink->burst_count < downlink->max_burst)
    {
        downlink->burst_count++;
    }
    else
    {
        downlink->is_link_stats_next = true;
    }
}

void downlink_build_packet(downlink_t *downlink, const ota_codec_t *codec, uint8_t nonce, bool uplink_confirm,
                           const ota_link_stats_t *stats, ota_packet_t *packet)
{
    memset(packet, 0, sizeof(*packet));
    if (downlink->is_link_stats_next || downlink_is_idle(downlink))
    {
        build_link_stats_packet(downlink, codec, uplink_confirm, stats, packet);
    }
    else
    {
        build_data_packet(downlink, codec, uplink_confirm, packet);
    }
    ota_codec_seal(codec, packet, nonce);
}
