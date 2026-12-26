#include "link/signal_meter.h"

#include <string.h>

#define RSSI_SMOOTHING_SHIFT 5U
#define QUARTER_DB_PER_DB 4

void signal_meter_init(signal_meter_t *meter)
{
    memset(meter, 0, sizeof(*meter));
    low_pass_filter_init(&meter->rssi_dbm, RSSI_SMOOTHING_SHIFT);
}

void signal_meter_restart(signal_meter_t *meter)
{
    meter->snr_sum_quarter_db = 0;
    meter->snr_count = 0;
}

void signal_meter_add(signal_meter_t *meter, int16_t rssi_dbm, int8_t snr_quarter_db)
{
    low_pass_filter_update(&meter->rssi_dbm, rssi_dbm);
    meter->last_snr_quarter_db = snr_quarter_db;
    meter->snr_sum_quarter_db += snr_quarter_db;
    meter->snr_count++;
}

uint8_t signal_meter_rssi_dbm_negated(const signal_meter_t *meter)
{
    const int32_t rssi_dbm = meter->rssi_dbm.value;

    return rssi_dbm < 0 ? (uint8_t)-rssi_dbm : 0U;
}

int8_t signal_meter_snr_db(const signal_meter_t *meter)
{
    return meter->last_snr_quarter_db / QUARTER_DB_PER_DB;
}

static int8_t take_snr_mean(signal_meter_t *meter)
{
    if (meter->snr_count > 0)
    {
        meter->last_snr_mean_quarter_db = (int8_t)(meter->snr_sum_quarter_db / meter->snr_count);
        signal_meter_restart(meter);
    }
    return meter->last_snr_mean_quarter_db;
}

ota_link_stats_t signal_meter_to_ota(signal_meter_t *meter)
{
    return (ota_link_stats_t){
        .rssi_1 = signal_meter_rssi_dbm_negated(meter) & 0x7FU,
        .snr = take_snr_mean(meter),
    };
}
