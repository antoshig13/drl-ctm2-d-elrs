#include "link/receiver_link.h"

#include <stdlib.h>
#include <string.h>

#include "drivers/critical_section.h"
#include "drivers/hop_timer.h"
#include "drivers/radio.h"
#include "drivers/time.h"
#include "elrs/ota_codec.h"
#include "elrs/stubborn_receiver.h"
#include "link/clock_error.h"
#include "link/downlink.h"
#include "link/link_quality.h"
#include "link/phase_lock.h"
#include "link/signal_meter.h"

/* First payload byte of the data packet that carries the new UID while binding. */
#define BIND_MESSAGE_ID 0x09U
#define BIND_PACKAGE_INDEX 1U

/* A slot ends this long after its packet has arrived. */
#define PACKET_TO_SLOT_END_US 200

/* How many hopping cycles to wait on one rate for a first packet, or for sync after one. */
#define SEARCH_CYCLES_PER_RATE 1U
#define SEARCH_CYCLES_FIRST_RATE 5U
#define SEARCH_CYCLES_AFTER_PACKET 10U

/* The connection has to be good for this long before the timer frequency is corrected. */
#define TIME_TO_FREQUENCY_LOCK_MS 1000U

#define NO_PENDING_SWITCH_MODE (-1)

#define BIG_CLOCK_CORRECTION_PPM 500

typedef struct
{
    /* identity */
    elrs_uid_t uid;
    rf_domain_t domain;
    uint8_t model_id;
    link_events_t events;

    /* connection */
    link_state_t state;
    phase_lock_mode_t lock_mode;
    bool is_binding;
    bool has_model_match;
    bool is_armed;
    uint32_t connected_at_ms;
    uint32_t last_packet_ms;
    uint32_t last_sync_ms;

    /* rate and search */
    const air_rate_t *rate;
    uint8_t rate_index;
    uint8_t requested_rate_index;
    uint8_t search_cycles;
    uint32_t searching_since_ms;

    /* position in the packet sequence */
    uint8_t nonce;
    bool sent_telemetry_in_slot;
    hopping_t hopping;
    phase_lock_t phase_lock;
    bool is_clock_inaccurate;
    bool has_reference_clock;
    bool is_clock_measured; /* from then on the phase lock is enough to stay connected */
    clock_error_t clock_error;

    /* packet contents */
    ota_codec_t codec;
    int8_t pending_switch_mode;
    rc_channels_t channels;
    bool has_new_channels;
    bool has_all_channels;
    signal_meter_t signal;
    link_quality_t quality;
    uint8_t quality_percent;

    /* data in both directions */
    downlink_t downlink;
    stubborn_receiver_t uplink;
    uint8_t uplink_message[LINK_MAX_UPLINK_MESSAGE_LENGTH];

    bool has_new_uid;
    link_counters_t counters;
} receiver_link_t;

static receiver_link_t link;

/* ---------------------------------------------------------------- helpers */

static void forget_channels(void)
{
    for (unsigned i = 0; i < RC_CHANNEL_COUNT; i++)
    {
        link.channels.values[i] = RC_VALUE_UNSET;
    }
    link.has_new_channels = false;
    link.has_all_channels = false;
}

/* The first packets after a connection do not carry every switch yet. */
static bool have_all_channels(void)
{
    for (unsigned i = 0; i < link.codec.channel_count && !link.has_all_channels; i++)
    {
        if (link.channels.values[i] == RC_VALUE_UNSET)
        {
            return false;
        }
    }
    link.has_all_channels = true;
    return true;
}

static link_status_t snapshot(void)
{
    return (link_status_t){
        .state = link.state,
        .is_binding = link.is_binding,
        .has_model_match = link.has_model_match,
        .is_armed = link.state == LINK_CONNECTED && link.is_armed,
        .rate_index = link.rate_index,
        .telemetry_ratio = link.downlink.telemetry_ratio,
        .channel_count = link.codec.channel_count,
        .signal =
            {
                .rssi_dbm_negated = signal_meter_rssi_dbm_negated(&link.signal),
                .quality_percent = link.quality_percent,
                .snr_db = signal_meter_snr_db(&link.signal),
                .uplink_power = link.signal.uplink_power,
            },
    };
}

static void configure_downlink(uint8_t telemetry_ratio)
{
    downlink_configure(&link.downlink, link.codec.is_full_resolution, link.rate->packet_interval_us, telemetry_ratio);
}

/* Sets radio, timer and packet format for a rate, tuned to the sync channel. */
static void apply_rate(uint8_t rate_index)
{
    link.rate_index = rate_index;
    link.requested_rate_index = rate_index;
    link.rate = air_rate_at(rate_index);
    link.pending_switch_mode = NO_PENDING_SWITCH_MODE;

    hop_timer_set_interval(link.rate->packet_interval_us);
    clock_error_forget_packets(&link.clock_error);
    ota_codec_set_format(&link.codec, link.rate->packet_size, SWITCH_MODE_WIDE_OR_8CH);
    configure_downlink(link.downlink.telemetry_ratio);

    radio_configure(&(radio_config_t){
        .frequency_hz = hopping_sync_frequency(&link.hopping),
        .spreading_factor = link.rate->spreading_factor,
        .coding_rate_denominator = link.rate->coding_rate_denominator,
        .preamble_symbols = link.rate->preamble_symbols,
        .payload_length = link.rate->packet_size,
    });
}

static void enter_disconnected_state(void)
{
    hop_timer_stop();
    hop_timer_reset_period();
    phase_lock_init(&link.phase_lock, link.is_clock_inaccurate);
    link_quality_reset(&link.quality);
    link.state = LINK_DISCONNECTED;
    link.lock_mode = PHASE_LOCK_ACQUIRING;
    link.quality_percent = 0;
    link.sent_telemetry_in_slot = false;
    forget_channels();
}

static void search_on_rate(uint8_t rate_index, uint8_t cycles, uint32_t now_ms)
{
    link.searching_since_ms = now_ms;
    link.search_cycles = cycles;
    apply_rate(rate_index);
    radio_start_receiving();
}

/* Keep listening on the rate of the lost connection, it is the most likely one. */
static void lose_connection(uint32_t now_ms)
{
    if (link.state == LINK_CONNECTED)
    {
        link.counters.lost_connections++;
    }
    enter_disconnected_state();
    search_on_rate(link.requested_rate_index, SEARCH_CYCLES_AFTER_PACKET, now_ms);
}

static void use_uid(const elrs_uid_t *uid)
{
    link.uid = *uid;
    ota_codec_set_crc_seed(&link.codec, uid_crc_seed(uid));
    hopping_init(&link.hopping, link.domain, uid_hopping_seed(uid));
}

/* --------------------------------------------------------- received packets */

/* A new switch encoding has to be announced twice before it is used. */
static void on_switch_mode_announced(ota_switch_mode_t mode)
{
    if (mode > SWITCH_MODE_12CH)
    {
        return;
    }
    if (mode == link.codec.switch_mode)
    {
        link.pending_switch_mode = NO_PENDING_SWITCH_MODE;
        return;
    }
    if (link.state != LINK_DISCONNECTED && link.pending_switch_mode != (int8_t)mode)
    {
        link.pending_switch_mode = (int8_t)mode;
        return;
    }
    ota_codec_set_format(&link.codec, link.rate->packet_size, mode);
    link.pending_switch_mode = NO_PENDING_SWITCH_MODE;
    forget_channels();
}

/* 0 is off, 1 is 1:128, 2 is 1:64 and so on up to 7, which is 1:2. */
static uint8_t telemetry_ratio_from_code(uint8_t code)
{
    return code == 0U ? TELEMETRY_RATIO_OFF : (uint8_t)(1U << (8U - code));
}

static void on_telemetry_ratio_announced(uint8_t telemetry_ratio)
{
    if (telemetry_ratio != link.downlink.telemetry_ratio)
    {
        configure_downlink(telemetry_ratio);
    }
}

/* With model match on, the transmitter mixes the inverted model id into the UID. */
static bool is_model_matching(uint8_t uid5)
{
    const uint8_t mixed_in = (uint8_t)~link.model_id & OTA_MODEL_MATCH_MASK;

    return uid5 == (link.uid.bytes[5] ^ mixed_in);
}

static bool is_from_bound_transmitter(const ota_sync_t *sync)
{
    const uint8_t uid5_difference = sync->uid5 ^ link.uid.bytes[5];

    return sync->uid4 == link.uid.bytes[4] && (uid5_difference & (uint8_t)~OTA_MODEL_MATCH_MASK) == 0U;
}

static void enter_tentative_state(uint32_t now_ms)
{
    link.state = LINK_TENTATIVE;
    link.lock_mode = PHASE_LOCK_ACQUIRING;
    link.searching_since_ms = now_ms; /* allow time for the lock to settle */
    phase_lock_restart(&link.phase_lock);
    signal_meter_restart(&link.signal);
    forget_channels();
}

/* Returns whether the hop timer has to be started. */
static bool handle_sync(const ota_sync_t *sync, uint32_t now_ms)
{
    const uint8_t announced_rate_index = air_rate_index_of(sync->rate_id);

    if (link.is_binding || !is_from_bound_transmitter(sync) || announced_rate_index == AIR_RATE_INDEX_NONE)
    {
        return false;
    }

    link.counters.sync_packets++;
    link.last_sync_ms = now_ms;
    link.requested_rate_index = announced_rate_index; /* receiver_link_poll() switches */
    on_switch_mode_announced((ota_switch_mode_t)(sync->switch_mode_low | (sync->switch_mode_high << 1)));
    on_telemetry_ratio_announced(telemetry_ratio_from_code(sync->telemetry_ratio));

    const bool has_model_match = is_model_matching(sync->uid5);
    const bool is_in_step = link.state != LINK_DISCONNECTED && link.nonce == sync->nonce &&
                            link.hopping.position == sync->hop_index && link.has_model_match == has_model_match;
    if (is_in_step)
    {
        return false;
    }

    hopping_set_position(&link.hopping, sync->hop_index);
    link.nonce = sync->nonce;
    enter_tentative_state(now_ms);
    link.has_model_match = has_model_match;
    return true;
}

static void handle_channels(const ota_packet_t *packet)
{
    if (link.state != LINK_CONNECTED || link.pending_switch_mode != NO_PENDING_SWITCH_MODE)
    {
        return;
    }

    const ota_rc_info_t info = ota_codec_read_channels(&link.codec, packet, link.nonce, &link.channels);
    link.is_armed = info.is_armed;
    if (info.has_uplink_power)
    {
        link.signal.uplink_power = info.uplink_power;
    }
    stubborn_sender_on_confirm(&link.downlink.sender, info.stubborn_ack);
    link.has_new_channels = link.has_model_match && have_all_channels();
}

static void handle_data(const ota_packet_t *packet)
{
    const ota_data_view_t data = ota_codec_read_data(&link.codec, packet);

    if (link.is_binding)
    {
        if (data.package_index == BIND_PACKAGE_INDEX && data.payload[0] == BIND_MESSAGE_ID)
        {
            link.uid = uid_from_bind_packet(&data.payload[1]);
            link.counters.bind_packets++;
            link.has_new_uid = true; /* receiver_link_poll() leaves binding mode */
        }
    }
    else if (link.state == LINK_CONNECTED)
    {
        stubborn_receiver_accept(&link.uplink, data.package_index, data.payload, data.payload_length);
    }
}

/* For slow rates the slot ends later, so that telemetry reaches the transmitter in the right slot. */
static uint32_t expected_slot_end(uint32_t received_at_us)
{
    const int32_t idle_time_us = (int32_t)link.rate->packet_interval_us - 2 * (int32_t)link.rate->time_on_air_us;
    const int32_t delay_us = idle_time_us > PACKET_TO_SLOT_END_US ? idle_time_us : PACKET_TO_SLOT_END_US;

    return received_at_us + (uint32_t)delay_us;
}

static void count_packet(const radio_packet_t *received)
{
    link.counters.packets++;
    link.counters.last_rssi_dbm = received->rssi_dbm;
    memcpy(link.counters.last_packet, received->payload, sizeof(link.counters.last_packet));
}

/* Works with any packet, because the first ones after a search cannot be verified yet. */
static void measure_clock(uint32_t received_at_us)
{
    if (link.is_clock_inaccurate && !link.has_reference_clock && (link.state != LINK_CONNECTED || !link.is_clock_measured) &&
        clock_error_on_packet(&link.clock_error, received_at_us, link.rate->packet_interval_us))
    {
        if (abs(link.clock_error.error_ppm - link.counters.clock_error_ppm) > BIG_CLOCK_CORRECTION_PPM)
        {
            phase_lock_init(&link.phase_lock, link.is_clock_inaccurate); /* what it has learned came from the wrong clock */
        }
        link.is_clock_measured = true;
        link.counters.clock_error_ppm = link.clock_error.error_ppm;
        hop_timer_set_clock_error(link.clock_error.error_ppm);
    }
}

static void on_packet_received(const radio_packet_t *received)
{
    ota_packet_t packet;
    bool must_start_timer = false;

    if (link.state == LINK_CONNECTED && link_quality_is_slot_received(&link.quality))
    {
        return; /* one packet per slot */
    }

    count_packet(received);
    measure_clock(received->received_at_us);
    memcpy(packet.bytes, received->payload, link.rate->packet_size);
    if (!ota_codec_is_valid(&link.codec, &packet, link.nonce))
    {
        return;
    }

    link.counters.valid_packets++;
    const uint32_t now_ms = time_ms();
    phase_lock_on_packet(&link.phase_lock, expected_slot_end(received->received_at_us));
    link.last_packet_ms = now_ms;
    link.search_cycles = SEARCH_CYCLES_AFTER_PACKET;

    switch (ota_codec_packet_type(&packet))
    {
    case PACKET_TYPE_RC_CHANNELS:
        handle_channels(&packet);
        break;
    case PACKET_TYPE_SYNC:
        must_start_timer = handle_sync(ota_codec_read_sync(&link.codec, &packet), now_ms);
        break;
    case PACKET_TYPE_DATA:
        handle_data(&packet);
        break;
    default:
        break;
    }

    signal_meter_add(&link.signal, received->rssi_dbm, received->snr_quarter_db);
    link_quality_mark_received(&link.quality);
    if (must_start_timer)
    {
        hop_timer_start();
    }
}

/* ---------------------------------------------------------- slots and hops */

static void deliver_channels(void)
{
    if (link.has_new_channels)
    {
        const link_status_t status = snapshot();

        link.has_new_channels = false;
        link.events.on_channels(&link.channels, &status);
    }
}

static bool is_hop_due(void)
{
    return link.nonce % link.rate->packets_per_hop == 0U;
}

static void send_telemetry(void)
{
    ota_link_stats_t stats = signal_meter_to_ota(&link.signal);
    ota_packet_t packet;

    stats.model_match = link.has_model_match;
    stats.link_quality = link.quality_percent & 0x7FU;
    downlink_build_packet(&link.downlink, &link.codec, link.nonce, link.uplink.confirm, &stats, &packet);
    radio_send(packet.bytes);
    link.sent_telemetry_in_slot = true;
    link.counters.telemetry_packets++;
}

static void on_slot_end(void)
{
    phase_lock_on_slot_end(&link.phase_lock, time_us());
    deliver_channels();

    link.nonce++;
    const bool must_hop = is_hop_due();
    if (must_hop)
    {
        radio_set_frequency(hopping_advance(&link.hopping));
    }

    if (downlink_is_telemetry_slot(&link.downlink, link.nonce))
    {
        send_telemetry();
    }
    else if (must_hop)
    {
        radio_start_receiving();
    }

    phase_lock_correct(&link.phase_lock, link.lock_mode, link.nonce);
}

static void on_slot_middle(void)
{
    link.quality_percent = link_quality_percent(&link.quality);
    if (!link.sent_telemetry_in_slot)
    {
        link_quality_start_slot(&link.quality); /* nothing is expected in telemetry slots */
    }
    link.sent_telemetry_in_slot = false;
}

static void on_packet_sent(void)
{
    radio_start_receiving();
}

/* --------------------------------------------------- timeouts (main loop) */

/* Packets could also arrive by chance, when both sides cross the same channel. */
static uint8_t packets_possible_by_chance(void)
{
    const uint32_t hop = link.rate->packets_per_hop;
    const uint32_t cycle = hop * link.hopping.channel_count;

    return (uint8_t)(hop * ((LINK_QUALITY_WINDOW + cycle - 1U) / cycle));
}

static bool is_ready_to_connect(void)
{
    return phase_lock_is_settled(&link.phase_lock) && link.quality.received_count > packets_possible_by_chance();
}

static void poll_tentative(uint32_t now_ms)
{
    if (now_ms - link.last_sync_ms > link.rate->sync_timeout_ms)
    {
        lose_connection(now_ms);
    }
    else if (is_ready_to_connect())
    {
        link.state = LINK_CONNECTED;
        link.lock_mode = PHASE_LOCK_TRACKING;
        link.connected_at_ms = now_ms;
    }
}

static void poll_connected(uint32_t now_ms)
{
    const uint32_t silence_ms = now_ms - link.last_packet_ms;

    if (silence_ms > link.rate->disconnect_timeout_ms)
    {
        lose_connection(now_ms);
    }
    else if (link.lock_mode == PHASE_LOCK_TRACKING && now_ms - link.connected_at_ms > TIME_TO_FREQUENCY_LOCK_MS &&
             phase_lock_is_steady(&link.phase_lock))
    {
        link.lock_mode = PHASE_LOCK_LOCKED;
    }
}

/* 110 % of the time the transmitter needs to visit every channel. */
static uint32_t hopping_cycle_ms(void)
{
    return 11U * link.hopping.channel_count * link.rate->packets_per_hop * link.rate->packet_interval_us / 10000U;
}

static void poll_search(uint32_t now_ms)
{
    if (now_ms - link.searching_since_ms > hopping_cycle_ms() * link.search_cycles)
    {
        link_quality_init(&link.quality);
        search_on_rate((uint8_t)((link.rate_index + 1U) % AIR_RATE_COUNT), SEARCH_CYCLES_PER_RATE, now_ms);
    }
}

static void poll_binding(uint32_t now_ms)
{
    if (link.has_new_uid)
    {
        const elrs_uid_t new_uid = link.uid;

        link.is_binding = false;
        use_uid(&new_uid);
        enter_disconnected_state();
        search_on_rate(0, SEARCH_CYCLES_PER_RATE, now_ms);
    }
}

static void poll_locked(uint32_t now_ms)
{
    if (link.is_binding)
    {
        poll_binding(now_ms);
        return;
    }

    if (link.state != LINK_DISCONNECTED && link.requested_rate_index != link.rate_index)
    {
        lose_connection(now_ms); /* the transmitter announced a new rate */
        return;
    }

    switch (link.state)
    {
    case LINK_TENTATIVE:
        poll_tentative(now_ms);
        break;
    case LINK_CONNECTED:
        poll_connected(now_ms);
        break;
    default:
        poll_search(now_ms);
        break;
    }
}

/* --------------------------------------------------------- public functions */

static const radio_events_t RADIO_EVENTS = {
    .on_packet_received = on_packet_received,
    .on_packet_sent = on_packet_sent,
};

static const hop_timer_events_t HOP_TIMER_EVENTS = {
    .on_slot_end = on_slot_end,
    .on_slot_middle = on_slot_middle,
};

const radio_events_t *receiver_link_radio_events(void)
{
    return &RADIO_EVENTS;
}

void receiver_link_init(const link_settings_t *settings, const link_events_t *events)
{
    memset(&link, 0, sizeof(link));
    link.domain = settings->domain;
    link.model_id = settings->model_id;
    link.events = *events;
    link.is_clock_inaccurate = settings->is_clock_inaccurate;
    clock_error_init(&link.clock_error);
    link.requested_rate_index = settings->first_rate_index % AIR_RATE_COUNT;
    link.rate = air_rate_at(link.requested_rate_index);

    ota_codec_init(&link.codec);
    downlink_init(&link.downlink);
    signal_meter_init(&link.signal);
    link_quality_init(&link.quality);
    stubborn_receiver_init(&link.uplink, link.uplink_message, sizeof(link.uplink_message), OTA_UPLINK_RESYNC_INDEX);
    use_uid(&settings->uid);
}

void receiver_link_start(uint32_t now_ms)
{
    const critical_section_t lock = critical_section_enter();

    hop_timer_init(&HOP_TIMER_EVENTS);
    enter_disconnected_state();
    search_on_rate(link.requested_rate_index, SEARCH_CYCLES_FIRST_RATE, now_ms);
    critical_section_leave(lock);
}

void receiver_link_set_clock_error(int32_t error_ppm)
{
    const critical_section_t lock = critical_section_enter();

    if (!link.has_reference_clock)
    {
        link.has_reference_clock = true;
        hop_timer_reset_period(); /* the phase lock has corrected the same error */
    }
    link.is_clock_measured = true;
    link.counters.clock_error_ppm = error_ppm;
    hop_timer_set_clock_error(error_ppm);
    critical_section_leave(lock);
}

/* The last error stays in use, and the phase lock follows what changes. */
void receiver_link_lose_reference_clock(void)
{
    const critical_section_t lock = critical_section_enter();

    link.has_reference_clock = false;
    critical_section_leave(lock);
}

void receiver_link_poll(uint32_t now_ms)
{
    const critical_section_t lock = critical_section_enter();

    poll_locked(now_ms);
    critical_section_leave(lock);
}

link_status_t receiver_link_status(void)
{
    const critical_section_t lock = critical_section_enter();
    const link_status_t status = snapshot();

    critical_section_leave(lock);
    return status;
}

link_counters_t receiver_link_counters(void)
{
    const critical_section_t lock = critical_section_enter();
    const link_counters_t counters = link.counters;

    critical_section_leave(lock);
    return counters;
}

/* Bind packets use a fixed checksum seed and never leave the sync channel. */
void receiver_link_enter_binding(void)
{
    const critical_section_t lock = critical_section_enter();

    if (!link.is_binding)
    {
        enter_disconnected_state();
        link.is_binding = true;
        link.has_new_uid = false;
        link.nonce = 0;
        ota_codec_set_crc_seed(&link.codec, OTA_VERSION_ID);
        apply_rate(air_rate_binding_index());
        radio_start_receiving();
    }
    critical_section_leave(lock);
}

bool receiver_link_take_new_uid(elrs_uid_t *uid)
{
    const critical_section_t lock = critical_section_enter();
    const bool is_available = link.has_new_uid && !link.is_binding;

    if (is_available)
    {
        *uid = link.uid;
        link.has_new_uid = false;
    }
    critical_section_leave(lock);
    return is_available;
}

void receiver_link_set_uid(const elrs_uid_t *uid)
{
    const critical_section_t lock = critical_section_enter();

    link.is_binding = false;
    link.has_new_uid = false;
    use_uid(uid);
    lose_connection(time_ms());
    critical_section_leave(lock);
}

void receiver_link_set_model_id(uint8_t model_id)
{
    const critical_section_t lock = critical_section_enter();

    link.model_id = model_id; /* takes effect with the next sync packet */
    critical_section_leave(lock);
}

bool receiver_link_take_message(uint8_t message[LINK_MAX_UPLINK_MESSAGE_LENGTH])
{
    const critical_section_t lock = critical_section_enter();
    const bool is_available = stubborn_receiver_has_message(&link.uplink);

    if (is_available)
    {
        memcpy(message, link.uplink_message, LINK_MAX_UPLINK_MESSAGE_LENGTH);
        stubborn_receiver_release(&link.uplink);
    }
    critical_section_leave(lock);
    return is_available;
}

bool receiver_link_send_message(const uint8_t *message, uint8_t length)
{
    const critical_section_t lock = critical_section_enter();
    const bool is_accepted = downlink_is_idle(&link.downlink) && length <= DOWNLINK_MAX_MESSAGE_LENGTH;

    if (is_accepted)
    {
        downlink_start_message(&link.downlink, message, length);
    }
    critical_section_leave(lock);
    return is_accepted;
}
