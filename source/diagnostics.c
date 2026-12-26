#include "diagnostics.h"

#include <string.h>

#include "config/firmware_version.h"
#include "device/MK22F51212.h"
#include "drivers/clock.h"
#include "drivers/critical_section.h"
#include "drivers/pin_finder.h"
#include "drivers/radio.h"
#include "drivers/reference_clock.h"
#include "link/receiver_link.h"

#define MAGIC_1 0x47414944U /* the letters "DIAG" */
#define MAGIC_2 0x34585243U /* the letters "CRX4" */

/* A packet lasts at least 3 ms on the air. */
#define RADIO_SAMPLE_PERIOD_MS 2U

/* A connected link has little time to spare for this. */
#define RADIO_SAMPLE_PERIOD_CONNECTED_MS 1000U

#define CRYSTAL_SAMPLE_PERIOD_MS 500U

#define WEAKEST_RSSI_DBM (-128)

/* The layout is known to tools/read_diagnostics.py. */
typedef struct
{
    uint32_t magic_1;
    uint32_t magic_2;
    uint32_t firmware_version;
    uint32_t reset_cause; /* RCM_SRS0 and RCM_SRS1 */
    uint32_t uptime_ms;
    uint32_t has_crystal; /* at the start */
    uint32_t is_crystal_ticking;
    uint32_t has_radio;
    uint32_t radio_errors;
    int32_t rssi_dbm; /* of whatever is on the channel now */
    int32_t strongest_rssi_dbm;
    uint32_t preambles;
    uint32_t link_state;
    uint32_t is_binding;
    uint32_t rate_index;
    link_counters_t counters;
    uint32_t interrupts_seen;
    uint32_t handled_events;
    uint32_t polled_events;
    uint32_t radio_settings;
    uint32_t radio_status;
    pin_levels_t interrupt_pin_candidates;
    uint32_t sent_packets;
    uint32_t telemetry_ratio; /* one packet in this many is telemetry, 1 is none at all */
    uint32_t uplink_quality_percent;
    uint32_t reference_clock_state;
} diagnostics_t;

static volatile diagnostics_t diagnostics;

void diagnostics_init(bool has_crystal, bool has_radio)
{
    diagnostics.firmware_version = FIRMWARE_VERSION_NUMBER;
    diagnostics.reset_cause = RCM->SRS0 | ((uint32_t)RCM->SRS1 << 8);
    diagnostics.has_crystal = has_crystal;
    diagnostics.has_radio = has_radio;
    diagnostics.strongest_rssi_dbm = WEAKEST_RSSI_DBM;
    diagnostics.magic_2 = MAGIC_2;
    diagnostics.magic_1 = MAGIC_1;
}

static void sample_radio(void)
{
    const critical_section_t lock = critical_section_enter();
    const radio_health_t health = radio_read_health();
    critical_section_leave(lock);

    diagnostics.radio_errors = health.errors;
    diagnostics.preambles = health.preamble_count;
    diagnostics.rssi_dbm = health.rssi_dbm;
    diagnostics.interrupts_seen = health.interrupts_seen;
    diagnostics.handled_events = health.handled_events;
    diagnostics.polled_events = health.polled_events;
    diagnostics.sent_packets = health.sent_packets;
    diagnostics.radio_settings = health.settings;
    diagnostics.radio_status = health.status;
    diagnostics.interrupt_pin_candidates = pin_finder_candidates();
    if (health.rssi_dbm > diagnostics.strongest_rssi_dbm)
    {
        diagnostics.strongest_rssi_dbm = health.rssi_dbm;
    }
}

static uint32_t radio_sample_period_ms(link_state_t state)
{
    return state == LINK_DISCONNECTED ? RADIO_SAMPLE_PERIOD_MS : RADIO_SAMPLE_PERIOD_CONNECTED_MS;
}

void diagnostics_update(uint32_t now_ms)
{
    const link_status_t status = receiver_link_status();

    diagnostics.uptime_ms = now_ms;
    diagnostics.link_state = (uint32_t)status.state;
    diagnostics.is_binding = status.is_binding;
    diagnostics.rate_index = status.rate_index;
    diagnostics.telemetry_ratio = status.telemetry_ratio;
    diagnostics.uplink_quality_percent = status.signal.quality_percent;
    diagnostics.reference_clock_state = (uint32_t)reference_clock_state();
    diagnostics.counters = receiver_link_counters();
    if (diagnostics.has_radio && now_ms % radio_sample_period_ms(status.state) == 0U)
    {
        sample_radio();
    }
    if (now_ms % CRYSTAL_SAMPLE_PERIOD_MS == 0U)
    {
        diagnostics.is_crystal_ticking = clock_is_crystal_ticking();
    }
}
