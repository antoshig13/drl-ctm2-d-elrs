/* Collects signal strength and signal-to-noise ratio of received packets. */
#ifndef LINK_SIGNAL_METER_H
#define LINK_SIGNAL_METER_H

#include <stdint.h>

#include "elrs/ota_packet.h"
#include "link/low_pass_filter.h"

typedef struct
{
    low_pass_filter_t rssi_dbm;
    int8_t last_snr_quarter_db;
    int32_t snr_sum_quarter_db; /* since the last report to the transmitter */
    int32_t snr_count;
    int8_t last_snr_mean_quarter_db;
    uint8_t uplink_power;
} signal_meter_t;

void signal_meter_init(signal_meter_t *meter);

/* Starts a new average for the signal-to-noise ratio. */
void signal_meter_restart(signal_meter_t *meter);

void signal_meter_add(signal_meter_t *meter, int16_t rssi_dbm, int8_t snr_quarter_db);

/* 80 means -80 dBm. */
uint8_t signal_meter_rssi_dbm_negated(const signal_meter_t *meter);
int8_t signal_meter_snr_db(const signal_meter_t *meter);

/* The averages since the previous call; the caller adds quality and model match. */
ota_link_stats_t signal_meter_to_ota(signal_meter_t *meter);

#endif
