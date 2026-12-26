#include "simulation/simulation.h"

#include <stdlib.h>
#include <string.h>

#include "drivers/critical_section.h"
#include "drivers/hop_timer.h"
#include "drivers/radio.h"
#include "drivers/time.h"
#include "elrs/ota_packet.h"
#include "upstream/elrs_upstream.h"

#define NEVER INT64_MAX
#define NS_PER_US 1000LL
#define NS_PER_MS 1000000LL
#define NS_PER_S 1000000000LL

/* A receiver needs most of the preamble, so it has to listen this early in a packet. */
#define LATEST_LISTEN_START_PERCENT 8

/* Rough delays of a real SX1262 and its SPI bus. */
#define RECEIVE_INTERRUPT_DELAY_NS (40 * NS_PER_US)
#define SEND_START_DELAY_NS (150 * NS_PER_US)

environment_t environment;
transmitter_config_t transmitter;
transmitter_stats_t transmitter_stats;
receiver_stats_t receiver_stats;

static int64_t now_ns;

typedef struct
{
    bool is_active;
    int64_t start_ns;
    int64_t end_ns;
    uint32_t frequency_hz;
    uint8_t rate_index;
    uint8_t bytes[OTA_MAX_PACKET_SIZE];
} air_packet_t;

/* --------------------------------------------------- receiver: fake drivers */

typedef enum
{
    RADIO_STANDBY,
    RADIO_RECEIVING,
    RADIO_SENDING,
} radio_state_t;

static struct
{
    radio_state_t state;
    radio_config_t config;
    int64_t receiving_since_ns;
    int64_t send_done_ns;
} radio;

static struct
{
    hop_timer_events_t events;
    bool is_running;
    bool is_slot_end_next;
    uint32_t interval_us;
    int32_t clock_error_ppm;
    int64_t interval_ns;
    int64_t correction_ns;
    int64_t shift_ns;
    int64_t next_ns;
} hop_timer;

static air_packet_t uplink_air;
static air_packet_t downlink_air;

/* The receiver's crystal is a little fast or slow. */
static int64_t receiver_duration(int64_t ns)
{
    const int64_t drift_ppm = environment.receiver_drift_ppm + environment.receiver_drift_ppm_per_s * now_ns / NS_PER_S;

    return ns * 1000000 / (1000000 + drift_ppm);
}

uint32_t time_us(void)
{
    const int64_t average_drift_ppb =
        environment.receiver_drift_ppm * 1000LL + environment.receiver_drift_ppm_per_s * now_ns / (2 * NS_PER_MS);

    return (uint32_t)((now_ns + now_ns / 1000 * average_drift_ppb / 1000000) / NS_PER_US);
}

uint32_t time_ms(void)
{
    return (uint32_t)(now_ns / NS_PER_MS);
}

critical_section_t critical_section_enter(void)
{
    return 0;
}

void critical_section_leave(critical_section_t previous)
{
    (void)previous;
}

void hop_timer_init(const hop_timer_events_t *events)
{
    hop_timer.events = *events;
}

void hop_timer_set_interval(uint32_t interval_us)
{
    hop_timer.interval_us = interval_us;
    hop_timer.interval_ns = interval_us * NS_PER_US + (int64_t)interval_us * hop_timer.clock_error_ppm / 1000;
}

void hop_timer_set_clock_error(int32_t error_ppm)
{
    hop_timer.clock_error_ppm = error_ppm;
    hop_timer_set_interval(hop_timer.interval_us);
}

void hop_timer_start(void)
{
    if (!hop_timer.is_running)
    {
        hop_timer.is_running = true;
        hop_timer.is_slot_end_next = true;
        hop_timer.shift_ns = 0;
        hop_timer.next_ns = now_ns + 20 * NS_PER_US;
    }
}

void hop_timer_stop(void)
{
    hop_timer.is_running = false;
    hop_timer.next_ns = NEVER;
}

void hop_timer_shift_phase(int32_t shift_us)
{
    const int64_t limit = hop_timer.interval_ns / 4;
    const int64_t shift = shift_us * NS_PER_US;

    hop_timer.shift_ns = shift > limit ? limit : (shift < -limit ? -limit : shift);
}

void hop_timer_lengthen_period(void)
{
    hop_timer.correction_ns += 200;
}

void hop_timer_shorten_period(void)
{
    hop_timer.correction_ns -= 200;
}

void hop_timer_reset_period(void)
{
    hop_timer.correction_ns = 0;
}

static void run_hop_timer(void)
{
    int64_t period_ns = hop_timer.interval_ns / 2 + hop_timer.correction_ns;
    const bool is_slot_end = hop_timer.is_slot_end_next;

    if (is_slot_end)
    {
        period_ns += hop_timer.shift_ns;
        hop_timer.shift_ns = 0;
    }
    hop_timer.next_ns += receiver_duration(period_ns);
    hop_timer.is_slot_end_next = !is_slot_end;
    if (is_slot_end)
    {
        hop_timer.events.on_slot_end();
    }
    else
    {
        hop_timer.events.on_slot_middle();
    }
}

static uint8_t rate_index_of(const radio_config_t *config)
{
    for (uint8_t i = 0; i < AIR_RATE_COUNT; i++)
    {
        const air_rate_t *rate = air_rate_at(i);

        if (rate->spreading_factor == config->spreading_factor && rate->packet_size == config->payload_length &&
            rate->coding_rate_denominator == config->coding_rate_denominator &&
            rate->preamble_symbols == config->preamble_symbols)
        {
            return i;
        }
    }
    abort(); /* the receiver asked for something that is not an ELRS rate */
}

void radio_configure(const radio_config_t *config)
{
    radio.config = *config;
    radio.state = RADIO_STANDBY;
}

void radio_set_frequency(uint32_t frequency_hz)
{
    radio.config.frequency_hz = frequency_hz;
    radio.state = RADIO_STANDBY;
}

void radio_start_receiving(void)
{
    radio.state = RADIO_RECEIVING;
    radio.receiving_since_ns = now_ns;
}

void radio_send(const uint8_t *payload)
{
    const air_rate_t *rate = air_rate_at(rate_index_of(&radio.config));

    downlink_air.is_active = true;
    downlink_air.start_ns = now_ns + SEND_START_DELAY_NS;
    downlink_air.end_ns = downlink_air.start_ns + rate->time_on_air_us * NS_PER_US;
    downlink_air.frequency_hz = radio.config.frequency_hz;
    downlink_air.rate_index = rate_index_of(&radio.config);
    memcpy(downlink_air.bytes, payload, rate->packet_size);
    radio.state = RADIO_SENDING;
    radio.send_done_ns = downlink_air.end_ns;
}

static bool is_lost(void)
{
    return rand() % 100 < environment.packet_loss_percent;
}

static bool is_listening_in_time(int64_t since_ns, const air_packet_t *packet)
{
    return since_ns <= packet->start_ns + (packet->end_ns - packet->start_ns) * LATEST_LISTEN_START_PERCENT / 100;
}

static void deliver_uplink_packet(void)
{
    uplink_air.is_active = false;
    if (radio.state != RADIO_RECEIVING || radio.config.frequency_hz != uplink_air.frequency_hz ||
        rate_index_of(&radio.config) != uplink_air.rate_index ||
        !is_listening_in_time(radio.receiving_since_ns, &uplink_air) || is_lost())
    {
        return;
    }
    receiver_link_radio_events()->on_packet_received(&(radio_packet_t){
        .payload = uplink_air.bytes,
        .received_at_us = time_us() + (uint32_t)(rand() % (environment.reception_jitter_us + 1)),
        .rssi_dbm = environment.receiver_rssi_dbm,
        .snr_quarter_db = 20,
    });
}

/* ------------------------------------------------------ simulated transmitter */

typedef enum
{
    PHASE_SENDING,
    PHASE_GAP_BEFORE_TELEMETRY,
    PHASE_EXPECTING_TELEMETRY,
} transmitter_phase_t;

static struct
{
    bool is_on;
    int64_t next_slot_ns;
    int64_t listening_since_ns;
    uint32_t frequency_hz;
    transmitter_phase_t phase;
    uint8_t nonce;
    bool is_data_next;
    bool got_telemetry_in_slot;
    int64_t last_sync_ns;
    uint8_t sync_slot;
    upstream_sender_t *sender;
    upstream_receiver_t *receiver;
    uint8_t outgoing[65];
    uint8_t incoming[64];
} tx;

static uint8_t ratio_code(uint8_t ratio)
{
    uint8_t code = 8;

    if (ratio <= 1U)
    {
        return 0;
    }
    while (ratio > 1U)
    {
        ratio >>= 1;
        code--;
    }
    return code;
}

static void select_transmitter_identity(void)
{
    upstream_set_uid(transmitter.uid.bytes);
    if (transmitter.is_binding)
    {
        upstream_set_crc_seed(OTA_VERSION_ID);
    }
    upstream_set_nonce(tx.nonce);
}

static bool is_sync_due(const air_rate_t *rate, uint8_t position_in_hop)
{
    return !transmitter.is_binding && tx.sync_slot / 2 <= position_in_hop &&
           now_ns - tx.last_sync_ns > 600 * NS_PER_MS && rate->packets_per_hop > 0 &&
           upstream_hopping_is_on_sync_channel();
}

static void build_uplink_packet(const air_rate_t *rate, uint8_t *bytes)
{
    const uint8_t position_in_hop = tx.nonce % rate->packets_per_hop;
    const bool ack = upstream_receiver_confirm(tx.receiver);

    if (is_sync_due(rate, position_in_hop))
    {
        upstream_sync_t sync = {
            .hop_index = upstream_hopping_index(),
            .nonce = tx.nonce,
            .rate_id = rate->id,
            .switch_mode = transmitter.switch_mode,
            .telemetry_ratio = ratio_code(transmitter.telemetry_ratio),
            .uid4 = transmitter.uid.bytes[4],
            .uid5 = transmitter.uid.bytes[5],
        };
        if (transmitter.model_id >= 0)
        {
            sync.uid5 ^= (uint8_t)~transmitter.model_id & OTA_MODEL_MATCH_MASK;
        }
        upstream_pack_sync(bytes, &sync);
        tx.last_sync_ns = now_ns;
        tx.sync_slot = (uint8_t)((tx.sync_slot + 1U) % (rate->packets_per_hop * 2U));
    }
    else if (tx.is_data_next && upstream_sender_is_active(tx.sender))
    {
        upstream_pack_data(bytes, tx.sender, ack);
        tx.is_data_next = false;
    }
    else
    {
        tx.is_data_next = true;
        transmitter.channels[4] = transmitter.is_armed ? 1811 : 172;
        upstream_set_armed(transmitter.is_armed);
        upstream_pack_channels(bytes, transmitter.channels, ack);
    }
    upstream_seal(bytes);
}

static void run_transmitter_slot(void)
{
    const air_rate_t *rate = air_rate_at(transmitter.rate_index);

    tx.next_slot_ns += rate->packet_interval_us * NS_PER_US;
    if (!transmitter.is_binding)
    {
        tx.nonce++;
    }
    if (tx.phase == PHASE_GAP_BEFORE_TELEMETRY)
    {
        tx.phase = PHASE_EXPECTING_TELEMETRY;
        tx.got_telemetry_in_slot = false;
        transmitter_stats.telemetry_expected++;
        return;
    }
    tx.phase = PHASE_SENDING;

    memset(uplink_air.bytes, 0, sizeof(uplink_air.bytes));
    select_transmitter_identity();
    build_uplink_packet(rate, uplink_air.bytes);
    uplink_air.is_active = true;
    uplink_air.start_ns = now_ns;
    uplink_air.end_ns = now_ns + rate->time_on_air_us * NS_PER_US;
    uplink_air.frequency_hz = tx.frequency_hz;
    uplink_air.rate_index = transmitter.rate_index;
    transmitter_stats.packets_sent++;
}

/* What the transmitter does when a packet has been sent. Telemetry slots never end with a hop. */
static void prepare_next_transmitter_slot(void)
{
    const air_rate_t *rate = air_rate_at(transmitter.rate_index);
    const uint8_t next_nonce = (uint8_t)(tx.nonce + 1U);

    if (!transmitter.is_binding && next_nonce % rate->packets_per_hop == 0U)
    {
        tx.frequency_hz = upstream_hopping_next();
    }
    if (!transmitter.is_binding && transmitter.telemetry_ratio > 1U && next_nonce % transmitter.telemetry_ratio == 0U)
    {
        tx.phase = PHASE_GAP_BEFORE_TELEMETRY;
        tx.listening_since_ns = now_ns;
    }
}

static void deliver_downlink_packet(void)
{
    const bool is_in_time = tx.phase == PHASE_EXPECTING_TELEMETRY && !tx.got_telemetry_in_slot;

    downlink_air.is_active = false;
    if (!is_in_time)
    {
        transmitter_stats.telemetry_late++;
        return;
    }
    if (downlink_air.frequency_hz != tx.frequency_hz || downlink_air.rate_index != transmitter.rate_index ||
        !is_listening_in_time(tx.listening_since_ns, &downlink_air) || is_lost())
    {
        return;
    }

    select_transmitter_identity();
    if (!upstream_is_valid(downlink_air.bytes))
    {
        return;
    }
    const upstream_downlink_t packet = upstream_read_downlink(downlink_air.bytes);

    tx.got_telemetry_in_slot = true;
    transmitter_stats.telemetry_received++;
    upstream_sender_confirm(tx.sender, packet.stubborn_ack);
    upstream_receiver_accept(tx.receiver, packet.package_index, packet.payload, packet.payload_length);
    if (packet.is_link_stats)
    {
        transmitter_stats.reported_link_quality = packet.link_quality;
        transmitter_stats.reported_rssi = packet.rssi;
        transmitter_stats.reported_model_match = packet.model_match;
    }
    if (upstream_receiver_has_message(tx.receiver))
    {
        memcpy(transmitter_stats.last_message, tx.incoming, sizeof(tx.incoming));
        transmitter_stats.messages_received++;
        upstream_receiver_unlock(tx.receiver);
    }
}

void transmitter_switch_on(void)
{
    const air_rate_t *rate = air_rate_at(transmitter.rate_index);
    const bool is_full = rate->packet_size == OTA_FULL_PACKET_SIZE;

    upstream_set_uid(transmitter.uid.bytes);
    upstream_hopping_init(UPSTREAM_FCC915, upstream_uid_seed());
    upstream_set_format(transmitter.switch_mode, rate->packet_size);
    upstream_set_power(3);
    upstream_sender_reset(tx.sender, OTA_UPLINK_RESYNC_INDEX);
    upstream_receiver_set_max_index(tx.receiver,
                                    is_full ? OTA_FULL_DOWNLINK_RESYNC_INDEX : OTA_STANDARD_DOWNLINK_RESYNC_INDEX);
    tx.is_on = true;
    tx.phase = PHASE_SENDING;
    tx.nonce = (uint8_t)(transmitter.is_binding ? 0 : rand());
    tx.frequency_hz = upstream_hopping_sync_frequency();
    tx.next_slot_ns = now_ns + 1 + rand() % (20 * NS_PER_MS);
    tx.last_sync_ns = 0;
    tx.sync_slot = 0;
}

void transmitter_switch_off(void)
{
    tx.is_on = false;
    tx.next_slot_ns = NEVER;
}

void transmitter_send_message(const uint8_t *message, uint8_t length)
{
    memset(tx.outgoing, 0, sizeof(tx.outgoing));
    memcpy(tx.outgoing, message, length);
    upstream_sender_start(tx.sender, tx.outgoing, length);
}

bool transmitter_is_sending_message(void)
{
    return upstream_sender_is_active(tx.sender);
}

/* -------------------------------------------------------------- event loop */

static void on_channels(const rc_channels_t *channels, const link_status_t *status)
{
    (void)status;
    receiver_stats.channel_updates++;
    receiver_stats.last_channels = *channels;
}

static void reset(uint8_t rate_index, uint8_t first_receiver_rate_index, bool has_crystal)
{
    static const link_events_t EVENTS = {.on_channels = on_channels};

    now_ns = 0;
    memset(&radio, 0, sizeof(radio));
    memset(&hop_timer, 0, sizeof(hop_timer));
    memset(&uplink_air, 0, sizeof(uplink_air));
    memset(&downlink_air, 0, sizeof(downlink_air));
    memset(&transmitter_stats, 0, sizeof(transmitter_stats));
    memset(&receiver_stats, 0, sizeof(receiver_stats));
    memset(&transmitter, 0, sizeof(transmitter));
    hop_timer.next_ns = NEVER;
    tx.next_slot_ns = NEVER;
    if (tx.sender == NULL)
    {
        tx.sender = upstream_sender_create(OTA_UPLINK_RESYNC_INDEX);
        tx.receiver = upstream_receiver_create(0, tx.incoming, sizeof(tx.incoming));
    }

    environment = (environment_t){.receiver_rssi_dbm = -70};
    transmitter.uid = RECEIVER_UID;
    transmitter.rate_index = rate_index;
    transmitter.telemetry_ratio = 32;
    transmitter.model_id = -1;
    for (unsigned i = 0; i < 16; i++)
    {
        transmitter.channels[i] = 992;
    }

    receiver_link_init(
        &(link_settings_t){
            .uid = RECEIVER_UID,
            .domain = RF_DOMAIN_FCC915,
            .model_id = LINK_MODEL_ID_ANY,
            .first_rate_index = first_receiver_rate_index,
            .is_clock_inaccurate = !has_crystal,
        },
        &EVENTS);
    receiver_link_start(0);
}

void simulation_reset(uint8_t rate_index, uint8_t first_receiver_rate_index)
{
    reset(rate_index, first_receiver_rate_index, true);
}

void simulation_reset_without_crystal(uint8_t rate_index, uint8_t first_receiver_rate_index)
{
    reset(rate_index, first_receiver_rate_index, false);
}

static int64_t earliest(int64_t a, int64_t b)
{
    return a < b ? a : b;
}

/* As drivers/reference_clock.c does ten times per second, with the coarseness of its timer. */
static void measure_receiver_clock(void)
{
    const int resolution_ppm = 40;
    const int64_t drift_ppm = environment.receiver_drift_ppm + environment.receiver_drift_ppm_per_s * now_ns / NS_PER_S;

    if (time_ms() % 100U != 0U)
    {
        return;
    }
    if (environment.has_reference_clock)
    {
        receiver_link_set_clock_error((int32_t)drift_ppm + (time_ms() % 200U == 0U ? resolution_ppm : -resolution_ppm));
    }
    else
    {
        receiver_link_lose_reference_clock();
    }
}

static void poll_receiver(void)
{
    uint8_t message[LINK_MAX_UPLINK_MESSAGE_LENGTH];

    measure_receiver_clock();
    receiver_link_poll(time_ms());
    if (receiver_link_take_message(message))
    {
        receiver_stats.uplink_messages++;
        memcpy(receiver_stats.last_uplink_message, message, sizeof(message));
    }
}

static void run_next_event(int64_t end_ns)
{
    const int64_t next_poll_ns = (now_ns / NS_PER_MS + 1) * NS_PER_MS;
    const int64_t uplink_end_ns = uplink_air.is_active ? uplink_air.end_ns : NEVER;
    const int64_t downlink_end_ns = downlink_air.is_active ? downlink_air.end_ns : NEVER;
    const int64_t uplink_received_ns = uplink_air.is_active ? uplink_end_ns + RECEIVE_INTERRUPT_DELAY_NS : NEVER;
    int64_t next_ns = earliest(next_poll_ns, uplink_received_ns);

    next_ns = earliest(next_ns, earliest(downlink_end_ns, hop_timer.next_ns));
    next_ns = earliest(next_ns, earliest(tx.next_slot_ns, end_ns));
    now_ns = next_ns;

    if (next_ns == uplink_received_ns)
    {
        deliver_uplink_packet();
        prepare_next_transmitter_slot();
    }
    else if (next_ns == downlink_end_ns)
    {
        deliver_downlink_packet();
        if (radio.state == RADIO_SENDING)
        {
            receiver_link_radio_events()->on_packet_sent();
        }
    }
    else if (next_ns == hop_timer.next_ns)
    {
        run_hop_timer();
    }
    else if (next_ns == tx.next_slot_ns)
    {
        run_transmitter_slot();
    }
    else if (next_ns == next_poll_ns)
    {
        poll_receiver();
    }
}

void simulation_run_ms(uint32_t duration_ms)
{
    const int64_t end_ns = now_ns + duration_ms * NS_PER_MS;

    while (now_ns < end_ns)
    {
        run_next_event(end_ns);
    }
}

uint32_t simulation_run_until(link_state_t state, uint32_t limit_ms)
{
    uint32_t elapsed_ms = 0;

    while (receiver_link_status().state != state && elapsed_ms < limit_ms)
    {
        simulation_run_ms(1);
        elapsed_ms++;
    }
    return elapsed_ms;
}
