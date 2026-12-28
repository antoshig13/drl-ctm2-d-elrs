#include "receiver_app.h"

#include <stdbool.h>
#include <string.h>

#include "board/board.h"
#include "config/firmware_version.h"
#include "config/user_config.h"
#include "console_commands.h"
#include "crsf/crsf_router.h"
#include "crsf/receiver_device.h"
#include "diagnostics.h"
#include "drivers/clock.h"
#include "drivers/console.h"
#include "drivers/critical_section.h"
#include "drivers/radio.h"
#include "drivers/reference_clock.h"
#include "drivers/time.h"
#include "drivers/watchdog.h"
#include "ec/ec_link.h"
#include "ec/ec_remote.h"
#include "ec/ec_settings.h"
#include "fc/fc_port.h"
#include "link/receiver_link.h"
#include "status_leds.h"
#include "storage/settings.h"
#include "update/firmware_update.h"
#include "vtx/vtx_control.h"
#include "vtx/vtx_remote.h"
#include "vtx/vtx_switch.h"

#define WATCHDOG_TIMEOUT_MS 2000U
#define WATCHDOG_FEED_PERIOD_MS 100U
#define LINK_STATISTICS_PERIOD_MS 100U
#define BATTERY_REPORT_PERIOD_MS 3000U /* telemetry is slow, and VTX answers share it */

/* Three power cycles, each shorter than this, start binding. */
#define POWER_CYCLES_TO_BIND 3U
#define POWER_CYCLE_WINDOW_MS 2000U

/* Time for the last answer to reach the radio before the link goes down. */
#define DELAY_BEFORE_BINDING_MS 200U
#define DELAY_BEFORE_INSTALL_MS 1000U

typedef struct
{
    settings_t settings;
    bool must_save_settings;
    bool has_crystal;
    bool has_radio;
    link_state_t previous_state;
    uint32_t last_run_ms;
    uint32_t watchdog_fed_ms;
    uint32_t last_statistics_ms;
    uint32_t last_battery_ms;
    bool was_armed; /* when the link was last there */
    volatile uint16_t vtx_switch_value; /* written by the link's interrupts */
    bool is_binding_requested;
    uint32_t binding_requested_ms;
    bool is_install_scheduled;
    uint32_t install_scheduled_ms;
} receiver_app_t;

static receiver_app_t app;

/* ---------------------------------------------------------------- settings */

static elrs_uid_t configured_phrase_uid(void)
{
    static const char PHRASE[] = USER_BINDING_PHRASE;
    const elrs_uid_t unbound = {{0}};

    return sizeof(PHRASE) > 1U ? uid_from_binding_phrase(PHRASE, sizeof(PHRASE) - 1U) : unbound;
}

/* A binding phrase replaces the stored UID once, when it is new in this firmware. */
static void adopt_new_binding_phrase(void)
{
    const elrs_uid_t phrase_uid = configured_phrase_uid();

    if (uid_is_bound(&phrase_uid) && !uid_equals(&phrase_uid, &app.settings.phrase_uid))
    {
        app.settings.uid = phrase_uid;
        app.settings.phrase_uid = phrase_uid;
        app.must_save_settings = true;
    }
}

/* The same for the protocol. Without this, a stored one would hide the change. */
static void adopt_new_fc_protocol(void)
{
    if (app.settings.configured_fc_protocol != USER_FC_PROTOCOL)
    {
        app.settings.fc_protocol = USER_FC_PROTOCOL;
        app.settings.configured_fc_protocol = USER_FC_PROTOCOL;
        app.must_save_settings = true;
    }
}

static void load_settings(void)
{
    settings_t defaults;

    memset(&defaults, 0, sizeof(defaults));
    defaults.model_id = LINK_MODEL_ID_ANY;
    defaults.fc_protocol = USER_FC_PROTOCOL;
    defaults.configured_fc_protocol = USER_FC_PROTOCOL;
    defaults.telemetry_power_dbm = USER_TELEMETRY_POWER_DBM;
    app.settings = settings_load(&defaults);
    adopt_new_binding_phrase();
    adopt_new_fc_protocol();
}

static void save_settings_if_changed(void)
{
    if (app.must_save_settings)
    {
        app.must_save_settings = false;
        if (!settings_save(&app.settings))
        {
            console_print("settings could not be saved\r\n");
        }
    }
}

/* Returns whether the pilot asks for binding by switching the power on three times. */
static bool count_power_cycle(void)
{
    if (!uid_is_bound(&app.settings.uid))
    {
        return true; /* nothing to connect to anyway */
    }

    app.settings.power_on_count++;
    app.must_save_settings = true;
    if (app.settings.power_on_count >= POWER_CYCLES_TO_BIND)
    {
        app.settings.power_on_count = 0;
        return true;
    }
    return false;
}

static void forget_power_cycles(void)
{
    if (app.settings.power_on_count != 0U)
    {
        app.settings.power_on_count = 0;
        app.must_save_settings = true;
    }
}

/* ------------------------------------------------- requests from the radio */

static device_state_t get_device_state(void)
{
    return (device_state_t){
        .fc_protocol = app.settings.fc_protocol,
        .telemetry_power_dbm = app.settings.telemetry_power_dbm,
        .model_id = app.settings.model_id,
        .uid = app.settings.uid,
        .has_radio_link = app.has_radio && receiver_link_status().state != LINK_DISCONNECTED,
    };
}

/* UART0 either listens to the flight controller, which needs CRSF, or talks to the EC. */
static void open_flight_controller_ports(void)
{
    const fc_protocol_t protocol = (fc_protocol_t)app.settings.fc_protocol;
    const bool is_uart0_free = protocol == FC_PROTOCOL_SBUS || protocol == FC_PROTOCOL_INVERTED_SBUS;

    ec_link_close();
    fc_port_open(protocol);
    if (USER_EC_LINK_ENABLED && is_uart0_free)
    {
        ec_link_open(USER_EC_CHANNEL, time_ms());
    }
}

static void set_fc_protocol(uint8_t protocol)
{
    if (protocol < FC_PROTOCOL_COUNT && protocol != app.settings.fc_protocol)
    {
        app.settings.fc_protocol = protocol;
        app.must_save_settings = true;
        open_flight_controller_ports();
    }
}

static void set_telemetry_power(int8_t power_dbm)
{
    app.settings.telemetry_power_dbm = power_dbm;
    app.must_save_settings = true;
    if (app.has_radio)
    {
        const critical_section_t lock = critical_section_enter();
        radio_set_power(power_dbm);
        critical_section_leave(lock);
    }
}

static void set_model_id(uint8_t model_id)
{
    app.settings.model_id = model_id;
    app.must_save_settings = true;
    receiver_link_set_model_id(model_id);
}

static void set_uid(const elrs_uid_t *uid)
{
    app.settings.uid = *uid;
    app.must_save_settings = true;
    if (!app.has_radio)
    {
        return;
    }
    if (uid_is_bound(uid))
    {
        receiver_link_set_uid(uid);
    }
    else
    {
        receiver_link_enter_binding();
    }
}

static void request_binding(void)
{
    app.is_binding_requested = true;
    app.binding_requested_ms = time_ms();
}

static const device_actions_t DEVICE_ACTIONS = {
    .get_state = get_device_state,
    .set_fc_protocol = set_fc_protocol,
    .set_telemetry_power = set_telemetry_power,
    .set_model_id = set_model_id,
    .set_uid = set_uid,
    .start_binding = request_binding,
};

/* Without a link, the model counts as armed if it was when the link got lost. */
static bool is_armed_or_was(void)
{
    const link_status_t status = receiver_link_status();

    if (status.state == LINK_CONNECTED)
    {
        app.was_armed = status.is_armed;
    }
    return app.was_armed;
}

static void on_private_frame(const uint8_t *frame)
{
    if (vtx_remote_handle(frame, is_armed_or_was(), crsf_router_send_to_transmitter) ||
        ec_remote_handle(frame, is_armed_or_was(), time_ms(), crsf_router_send_to_transmitter))
    {
        return;
    }
    firmware_update_handle(frame, receiver_link_status().is_armed, crsf_router_send_to_transmitter);
}

static const crsf_router_outputs_t ROUTER_OUTPUTS = {
    .send_to_flight_controller = fc_port_send_frame,
    .on_private_frame = on_private_frame,
};

/* ----------------------------------------------------------- periodic work */

static void start_requested_binding(uint32_t now_ms)
{
    if (app.is_binding_requested && now_ms - app.binding_requested_ms >= DELAY_BEFORE_BINDING_MS)
    {
        app.is_binding_requested = false;
        console_print("binding\r\n");
        receiver_link_enter_binding();
    }
}

static void store_new_binding(void)
{
    elrs_uid_t uid;

    if (receiver_link_take_new_uid(&uid))
    {
        app.settings.uid = uid;
        app.must_save_settings = true;
        console_print("bound\r\n");
    }
}

static void print_connection(const link_status_t *status)
{
    console_print("connected, ");
    console_print_number((int32_t)(1000000U / air_rate_at(status->rate_index)->packet_interval_us));
    console_print(" Hz, -");
    console_print_number(status->signal.rssi_dbm_negated);
    console_print(status->has_model_match ? " dBm\r\n" : " dBm, but for another model\r\n");
}

static void on_state_change(const link_status_t *status)
{
    if (status->state == LINK_CONNECTED)
    {
        print_connection(status);
        app.settings.rate_index = status->rate_index;
        app.must_save_settings = true;
    }
    else if (status->state == LINK_DISCONNECTED)
    {
        console_print("link lost\r\n");
    }
    if (status->state != LINK_DISCONNECTED)
    {
        forget_power_cycles();
    }
}

/* The flight controller must not see a link that belongs to a different model. */
static bool is_link_information_for_fc(const link_status_t *status)
{
    return status->state == LINK_DISCONNECTED || status->has_model_match;
}

static void send_link_statistics(const link_status_t *status, uint32_t now_ms)
{
    if (now_ms - app.last_statistics_ms >= LINK_STATISTICS_PERIOD_MS)
    {
        app.last_statistics_ms = now_ms;
        if (is_link_information_for_fc(status))
        {
            fc_port_send_link_statistics(status);
        }
    }
}

static void exchange_messages(void)
{
    static uint8_t waiting_frame[CRSF_MAX_FRAME_SIZE];
    static bool is_frame_waiting;
    uint8_t message[LINK_MAX_UPLINK_MESSAGE_LENGTH];

    /* Messages that are not CRSF, like the request to start WiFi, mean nothing to this receiver. */
    if (receiver_link_take_message(message) && crsf_frame_is_valid(message, sizeof(message)))
    {
        crsf_router_from_transmitter(message);
    }

    is_frame_waiting = is_frame_waiting || crsf_router_next_for_transmitter(waiting_frame);
    if (is_frame_waiting && receiver_link_send_message(waiting_frame, crsf_frame_size(waiting_frame)))
    {
        is_frame_waiting = false;
    }
}

static void install_received_update(const link_status_t *status, uint32_t now_ms)
{
    if (firmware_update_state() != UPDATE_STATE_READY_TO_INSTALL)
    {
        return;
    }
    if (!app.is_install_scheduled)
    {
        app.is_install_scheduled = true;
        app.install_scheduled_ms = now_ms;
        console_print("update received, restarting\r\n");
    }
    else if (now_ms - app.install_scheduled_ms >= DELAY_BEFORE_INSTALL_MS && !status->is_armed)
    {
        save_settings_if_changed();
        board_restart();
    }
}

static void follow_reference_clock(void)
{
    if (!reference_clock_poll())
    {
        return;
    }
    if (reference_clock_state() == REFERENCE_CLOCK_FOUND)
    {
        receiver_link_set_clock_error(reference_clock_error_ppm());
    }
    else
    {
        receiver_link_lose_reference_clock();
    }
}

static void run_link(uint32_t now_ms)
{
    follow_reference_clock();
    receiver_link_poll(now_ms);
    const link_status_t status = receiver_link_status();

    if (status.state != app.previous_state)
    {
        app.previous_state = status.state;
        on_state_change(&status);
    }
    start_requested_binding(now_ms);
    store_new_binding();
    exchange_messages();
    send_link_statistics(&status, now_ms);
    install_received_update(&status, now_ms);
}

static void follow_vtx_switch(const link_status_t *status, uint32_t now_ms)
{
    const vtx_switch_input_t input = {
        .channel_value = app.vtx_switch_value,
        .is_connected = status->state == LINK_CONNECTED && status->has_model_match,
        .is_armed = status->is_armed,
    };
    vtx_change_t change = {.has_frequency = true};

    if (vtx_switch_poll(&input, now_ms, &change.values.frequency_mhz))
    {
        (void)vtx_control_request(&change, status->is_armed);
    }
}

static void run_vtx(uint32_t now_ms)
{
    const link_status_t status = receiver_link_status();
    const bool is_armed = is_armed_or_was();
    vtx_setup_t setup;

    follow_vtx_switch(&status, now_ms);
    vtx_control_poll(is_armed, now_ms);
    vtx_remote_poll(is_armed, crsf_router_send_to_transmitter);
    console_commands_poll(is_armed, now_ms);

    if (vtx_control_take_confirmed_change(&setup))
    {
        app.settings.vtx_frequency_mhz = setup.frequency_mhz;
        app.settings.vtx_power_level = setup.power_level;
        app.settings.is_vtx_off = !setup.is_on;
        app.must_save_settings = true;
    }
}

/* The radio shows the battery voltage that the EC measures. */
static void forward_battery_voltage(const ec_telemetry_t *telemetry, uint32_t now_ms)
{
    const uint8_t payload[8] = {
        (uint8_t)(telemetry->battery_decivolts >> 8),
        (uint8_t)telemetry->battery_decivolts, /* the current, the capacity and the rest are not known */
    };
    uint8_t frame[CRSF_MAX_FRAME_SIZE];

    if (now_ms - app.last_battery_ms >= BATTERY_REPORT_PERIOD_MS)
    {
        app.last_battery_ms = now_ms;
        crsf_frame_build(frame, CRSF_TYPE_BATTERY, payload, sizeof(payload));
        crsf_router_send_to_transmitter(frame);
    }
}

static void remember_leds(void)
{
    const led_state_t leds = ec_settings_leds();

    if (leds.color != app.settings.led_color || leds.is_off != (app.settings.is_led_off != 0U))
    {
        app.settings.led_color = leds.color;
        app.settings.is_led_off = leds.is_off;
        app.must_save_settings = true;
    }
}

static void run_ec_link(uint32_t now_ms)
{
    const link_status_t status = receiver_link_status();
    const uint8_t rssi_dbm_negated = status.signal.rssi_dbm_negated;
    const ec_link_input_t input = {
        .is_connected = app.has_radio && status.state == LINK_CONNECTED && status.has_model_match,
        .is_armed = status.is_armed,
        .quality_percent = status.signal.quality_percent,
        .rssi_dbm = (int8_t)(rssi_dbm_negated > 127U ? -127 : -(int)rssi_dbm_negated),
    };
    ec_telemetry_t telemetry;

    ec_link_poll(&input, now_ms);
    ec_settings_poll(is_armed_or_was(), now_ms);
    remember_leds();
    ec_remote_poll(crsf_router_send_to_transmitter);
    if (ec_link_take_telemetry(&telemetry))
    {
        forward_battery_voltage(&telemetry, now_ms);
    }
    if (ec_link_take_kill_notice())
    {
        console_print("ec: still switched off by an earlier kill on this channel\r\n");
    }
}

static void show_status(uint32_t now_ms)
{
    const link_status_t status = receiver_link_status();

    status_leds_show(
        &(status_leds_input_t){
            .is_connected = status.state == LINK_CONNECTED,
            .is_binding = status.is_binding,
            .is_updating = firmware_update_state() != UPDATE_STATE_IDLE,
            .has_radio = app.has_radio,
        },
        now_ms);
}

static void run_every_millisecond(uint32_t now_ms)
{
    if (app.has_radio)
    {
        run_link(now_ms);
    }
    run_vtx(now_ms);
    run_ec_link(now_ms);
    if (now_ms > POWER_CYCLE_WINDOW_MS)
    {
        forget_power_cycles();
    }
    save_settings_if_changed();
    if (now_ms - app.watchdog_fed_ms >= WATCHDOG_FEED_PERIOD_MS)
    {
        app.watchdog_fed_ms = now_ms;
        watchdog_feed();
    }
    show_status(now_ms);
    diagnostics_update(now_ms);
}

/* -------------------------------------------------------------- start and run */

static void on_channels(const rc_channels_t *channels, const link_status_t *status)
{
    fc_port_send_channels(channels, status);
#if USER_VTX_SWITCH_CHANNEL
    app.vtx_switch_value = channels->values[USER_VTX_SWITCH_CHANNEL - 1];
#endif
}

static void start_link(bool is_binding_wanted)
{
    static const link_events_t LINK_EVENTS = {.on_channels = on_channels};
    const link_settings_t link_settings = {
        .uid = app.settings.uid,
        .domain = USER_RF_DOMAIN,
        .model_id = app.settings.model_id,
        .first_rate_index = app.settings.rate_index,
        .is_clock_inaccurate = !app.has_crystal,
    };

    receiver_link_init(&link_settings, &LINK_EVENTS);
    app.has_radio = radio_init(receiver_link_radio_events(), app.settings.telemetry_power_dbm);
    if (!app.has_radio)
    {
        console_print("SX1262 not found\r\n");
        return;
    }
    if (!app.has_crystal)
    {
        reference_clock_start();
    }
    receiver_link_start(time_ms());
    if (is_binding_wanted)
    {
        console_print("binding\r\n");
        receiver_link_enter_binding();
    }
}

static void start_vtx_and_leds(void)
{
    const vtx_setup_t setup = {
        .frequency_mhz = app.settings.vtx_frequency_mhz,
        .power_level = app.settings.vtx_power_level,
        .is_on = app.settings.is_vtx_off == 0U,
    };

    const led_state_t leds = {.color = app.settings.led_color, .is_off = app.settings.is_led_off != 0U};

    app.vtx_switch_value = RC_VALUE_UNSET;
    vtx_switch_init();
    vtx_remote_init();
    ec_settings_init(&leds);
    ec_remote_init();
    vtx_control_init(&setup, time_ms());
}

static void print_greeting(void)
{
    console_print("\r\n" USER_DEVICE_NAME ", firmware " FIRMWARE_VERSION_TEXT "\r\n");
    if (!app.has_crystal)
    {
        console_print("using the internal oscillator\r\n");
    }
}

void receiver_app_init(void)
{
    board_init();
    /* Before anything slow, because the power may be cut on purpose to start binding. */
    load_settings();
    const bool is_binding_wanted = count_power_cycle();
    save_settings_if_changed();

    app.has_crystal = clock_init();
    time_init();
    console_init();
    print_greeting();

    receiver_device_init(&DEVICE_ACTIONS);
    crsf_router_init(&ROUTER_OUTPUTS);
    firmware_update_init();
    open_flight_controller_ports();
    start_vtx_and_leds();
    start_link(is_binding_wanted);
    diagnostics_init(app.has_crystal, app.has_radio);
    watchdog_start(WATCHDOG_TIMEOUT_MS);
}

void receiver_app_run(void)
{
    const uint32_t now_ms = time_ms();

    if (app.has_radio)
    {
        radio_poll();
    }
    console_poll();
    fc_port_poll(now_ms, crsf_router_from_flight_controller);
    if (now_ms != app.last_run_ms)
    {
        app.last_run_ms = now_ms;
        run_every_millisecond(now_ms);
    }
}
