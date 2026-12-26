#include "elrs/air_rates.h"

#include "elrs/ota_packet.h"

#define BINDING_RATE_INDEX 3U

static const air_rate_t AIR_RATES[AIR_RATE_COUNT] = {
    {
        .id = RATE_ID_250HZ,
        .spreading_factor = 5,
        .coding_rate_denominator = 8,
        .preamble_symbols = 8,
        .packet_size = OTA_STANDARD_PACKET_SIZE,
        .packets_per_hop = 4,
        .packet_interval_us = 4000,
        .time_on_air_us = 3216,
        .disconnect_timeout_ms = 3500,
        .sync_timeout_ms = 2500,
        .sensitivity_dbm = -111,
    },
    {
        .id = RATE_ID_200HZ_8CH,
        .spreading_factor = 5,
        .coding_rate_denominator = 7,
        .preamble_symbols = 8,
        .packet_size = OTA_FULL_PACKET_SIZE,
        .packets_per_hop = 4,
        .packet_interval_us = 5000,
        .time_on_air_us = 4240,
        .disconnect_timeout_ms = 3500,
        .sync_timeout_ms = 2500,
        .sensitivity_dbm = -111,
    },
    {
        .id = RATE_ID_100HZ,
        .spreading_factor = 7,
        .coding_rate_denominator = 7,
        .preamble_symbols = 8,
        .packet_size = OTA_STANDARD_PACKET_SIZE,
        .packets_per_hop = 4,
        .packet_interval_us = 10000,
        .time_on_air_us = 8770,
        .disconnect_timeout_ms = 3500,
        .sync_timeout_ms = 2500,
        .sensitivity_dbm = -117,
    },
    {
        .id = RATE_ID_50HZ,
        .spreading_factor = 8,
        .coding_rate_denominator = 7,
        .preamble_symbols = 10,
        .packet_size = OTA_STANDARD_PACKET_SIZE,
        .packets_per_hop = 4,
        .packet_interval_us = 20000,
        .time_on_air_us = 18560,
        .disconnect_timeout_ms = 4000,
        .sync_timeout_ms = 2500,
        .sensitivity_dbm = -120,
    },
    {
        .id = RATE_ID_25HZ,
        .spreading_factor = 9,
        .coding_rate_denominator = 7,
        .preamble_symbols = 10,
        .packet_size = OTA_STANDARD_PACKET_SIZE,
        .packets_per_hop = 2,
        .packet_interval_us = 40000,
        .time_on_air_us = 29950,
        .disconnect_timeout_ms = 6000,
        .sync_timeout_ms = 4000,
        .sensitivity_dbm = -123,
    },
};

const air_rate_t *air_rate_at(uint8_t index)
{
    return &AIR_RATES[index % AIR_RATE_COUNT];
}

uint8_t air_rate_index_of(uint8_t rate_id)
{
    for (uint8_t index = 0; index < AIR_RATE_COUNT; index++)
    {
        if ((uint8_t)AIR_RATES[index].id == rate_id)
        {
            return index;
        }
    }
    return AIR_RATE_INDEX_NONE;
}

uint8_t air_rate_binding_index(void)
{
    return BINDING_RATE_INDEX;
}
