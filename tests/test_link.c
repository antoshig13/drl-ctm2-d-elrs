/* The complete link state machine against a simulated ELRS transmitter. */
#include <string.h>

#include "check.h"
#include "elrs/ota_packet.h"
#include "simulation/simulation.h"

#define CONNECT_LIMIT_MS 60000U
#define RATE_INDEX_100HZ 2U
#define RATE_INDEX_50HZ 3U

static void connect(void)
{
    transmitter_switch_on();
    CHECK(simulation_run_until(LINK_CONNECTED, CONNECT_LIMIT_MS) < CONNECT_LIMIT_MS);
}

static void clear_stats(void)
{
    memset(&transmitter_stats, 0, sizeof(transmitter_stats));
    memset(&receiver_stats, 0, sizeof(receiver_stats));
}

static int percent(int part, int whole)
{
    return whole == 0 ? 0 : 100 * part / whole;
}

/* Every rate, telemetry ratio and crystal error: the link comes up and nothing gets lost. */
static void test_connects_at_every_rate(void)
{
    static const int DRIFTS_PPM[] = {-60, -20, 0, 20, 60};
    static const uint8_t RATIOS[] = {1, 2, 4, 32, 128};

    for (uint8_t rate_index = 0; rate_index < AIR_RATE_COUNT; rate_index++)
    {
        uint32_t slowest_ms = 0;
        int worst_uplink = 100;
        int worst_telemetry = 100;

        for (unsigned drift = 0; drift < 5; drift++)
        {
            for (unsigned ratio = 0; ratio < 5; ratio++)
            {
                simulation_reset(rate_index, 0);
                environment.receiver_drift_ppm = DRIFTS_PPM[drift];
                transmitter.telemetry_ratio = RATIOS[ratio];
                transmitter_switch_on();
                const uint32_t connect_ms = simulation_run_until(LINK_CONNECTED, CONNECT_LIMIT_MS);
                CHECK(connect_ms < CONNECT_LIMIT_MS);
                simulation_run_ms(3000); /* let all channels arrive */

                clear_stats();
                simulation_run_ms(20000);
                CHECK_EQUAL(LINK_CONNECTED, receiver_link_status().state);
                CHECK_EQUAL(rate_index, receiver_link_status().rate_index);
                CHECK_EQUAL(RATIOS[ratio], receiver_link_status().telemetry_ratio);
                CHECK_EQUAL(0, transmitter_stats.telemetry_late);

                const int uplink = percent(receiver_stats.channel_updates, transmitter_stats.packets_sent);
                const int telemetry = transmitter_stats.telemetry_expected == 0
                                          ? 100
                                          : percent(transmitter_stats.telemetry_received,
                                                    transmitter_stats.telemetry_expected);
                worst_uplink = uplink < worst_uplink ? uplink : worst_uplink;
                worst_telemetry = telemetry < worst_telemetry ? telemetry : worst_telemetry;
                slowest_ms = connect_ms > slowest_ms ? connect_ms : slowest_ms;
                CHECK(receiver_link_status().signal.quality_percent >= 99);
            }
        }
        printf("   %3u Hz: connected after at most %5u ms, uplink >= %d %%, telemetry >= %d %%\n",
               1000000U / air_rate_at(rate_index)->packet_interval_us, slowest_ms, worst_uplink, worst_telemetry);
        CHECK(worst_uplink >= 94); /* sync packets take a few slots */
        CHECK(worst_telemetry >= 99);
    }
}

/* On its internal oscillator the receiver measures its clock against the transmitter's. */
static void check_connecting_without_the_crystal(int reception_jitter_us, bool has_reference_clock)
{
    static const int DRIFTS_PPM[] = {-20000, -10000, -3000, 0, 3000, 10000, 20000}; /* the oscillator is within 2 % */

    for (uint8_t rate_index = 0; rate_index < AIR_RATE_COUNT; rate_index++)
    {
        uint32_t slowest_ms = 0;

        for (unsigned i = 0; i < sizeof(DRIFTS_PPM) / sizeof(DRIFTS_PPM[0]); i++)
        {
            simulation_reset_without_crystal(rate_index, 0);
            environment.receiver_drift_ppm = DRIFTS_PPM[i];
            environment.reception_jitter_us = reception_jitter_us;
            environment.has_reference_clock = has_reference_clock;
            transmitter.telemetry_ratio = 4;
            transmitter_switch_on();
            const uint32_t connect_ms = simulation_run_until(LINK_CONNECTED, CONNECT_LIMIT_MS);
            CHECK(connect_ms < CONNECT_LIMIT_MS);
            simulation_run_ms(3000);

            clear_stats();
            simulation_run_ms(20000);
            CHECK_EQUAL(LINK_CONNECTED, receiver_link_status().state);
            CHECK(percent(receiver_stats.channel_updates, transmitter_stats.packets_sent) >= 94);
            CHECK(percent(transmitter_stats.telemetry_received, transmitter_stats.telemetry_expected) >= 99);
            slowest_ms = connect_ms > slowest_ms ? connect_ms : slowest_ms;
        }
        printf("   %3u Hz: connected after at most %5u ms\n",
               1000000U / air_rate_at(rate_index)->packet_interval_us, slowest_ms);
    }
}

static void test_connects_without_the_crystal(void)
{
    check_connecting_without_the_crystal(0, false);
}

/* Nor with the radio's interrupt pin: polling notices packets late. */
static void test_connects_without_crystal_and_interrupt(void)
{
    check_connecting_without_the_crystal(40, false);
}

static void test_connects_with_the_clock_of_the_radio(void)
{
    check_connecting_without_the_crystal(40, true);
}

/* The radio's oscillator comes late, stops and comes back in flight, while the temperature changes. */
static void test_holds_the_link_when_the_clock_of_the_radio_comes_and_goes(void)
{
    for (uint8_t rate_index = 0; rate_index < AIR_RATE_COUNT; rate_index++)
    {
        for (int direction = -1; direction <= 1; direction += 2)
        {
            simulation_reset_without_crystal(rate_index, rate_index);
            environment.receiver_drift_ppm = -10000 * direction;
            environment.receiver_drift_ppm_per_s = 100 * direction;
            environment.reception_jitter_us = 40;
            transmitter_switch_on();
            CHECK(simulation_run_until(LINK_CONNECTED, CONNECT_LIMIT_MS) < CONNECT_LIMIT_MS);
            simulation_run_ms(10000);

            clear_stats();
            for (int i = 0; i < 6; i++)
            {
                environment.has_reference_clock = !environment.has_reference_clock;
                simulation_run_ms(10000);
                CHECK_EQUAL(LINK_CONNECTED, receiver_link_status().state);
            }
            CHECK_EQUAL(0, receiver_link_counters().lost_connections);
            CHECK(percent(receiver_stats.channel_updates, transmitter_stats.packets_sent) >= 94);
        }
    }
}

/* 100 ppm/s is what heating or cooling by about 0.5 degrees per second does. */
static void test_holds_the_link_without_the_crystal_while_temperature_changes(void)
{
    for (uint8_t rate_index = 0; rate_index < AIR_RATE_COUNT; rate_index++)
    {
        for (int direction = -1; direction <= 1; direction += 2)
        {
            simulation_reset_without_crystal(rate_index, rate_index);
            environment.receiver_drift_ppm = -10000 * direction;
            environment.receiver_drift_ppm_per_s = 100 * direction;
            environment.reception_jitter_us = 40;
            transmitter_switch_on();
            CHECK(simulation_run_until(LINK_CONNECTED, CONNECT_LIMIT_MS) < CONNECT_LIMIT_MS);
            simulation_run_ms(3000);

            clear_stats();
            simulation_run_ms(180000);
            CHECK_EQUAL(LINK_CONNECTED, receiver_link_status().state);
            CHECK(percent(receiver_stats.channel_updates, transmitter_stats.packets_sent) >= 94);
            CHECK(percent(transmitter_stats.telemetry_received, transmitter_stats.telemetry_expected) >= 99);
        }
    }
}

static void test_reconnects_quickly_at_the_last_rate(void)
{
    simulation_reset(RATE_INDEX_50HZ, RATE_INDEX_50HZ);
    connect();
    simulation_run_ms(5000);
    transmitter_switch_off();
    CHECK(simulation_run_until(LINK_DISCONNECTED, 10000) < 5000);
    CHECK_EQUAL(false, receiver_link_status().is_armed);
    const int updates_after_loss = receiver_stats.channel_updates;
    simulation_run_ms(3000);
    CHECK_EQUAL(updates_after_loss, receiver_stats.channel_updates); /* no pulses without a link */
    transmitter_switch_on();
    CHECK(simulation_run_until(LINK_CONNECTED, 20000) < 10000);
}

static void test_survives_packet_loss(void)
{
    simulation_reset(RATE_INDEX_100HZ, 0);
    environment.packet_loss_percent = 50;
    transmitter.telemetry_ratio = 8;
    connect();
    simulation_run_ms(60000);
    CHECK_EQUAL(LINK_CONNECTED, receiver_link_status().state);
    const uint8_t quality = receiver_link_status().signal.quality_percent;
    CHECK(quality > 25 && quality < 75);
}

static void test_channels_and_switch_modes(void)
{
    for (uint8_t switch_mode = 0; switch_mode < 2; switch_mode++)
    {
        simulation_reset(RATE_INDEX_100HZ, 0);
        transmitter.switch_mode = switch_mode;
        transmitter.is_armed = true;
        for (unsigned i = 0; i < 16; i++)
        {
            transmitter.channels[i] = i % 2 ? 1792 : 191;
        }
        connect();
        simulation_run_ms(5000);
        CHECK(receiver_link_status().is_armed);
        for (unsigned i = 0; i < 4; i++)
        {
            CHECK(abs((int)receiver_stats.last_channels.values[i] - (int)transmitter.channels[i]) <= 2);
        }
        for (unsigned i = 5; i < 12; i++)
        {
            CHECK(abs((int)receiver_stats.last_channels.values[i] - (int)transmitter.channels[i]) <= 15);
        }
        transmitter.is_armed = false;
        simulation_run_ms(100);
        CHECK(!receiver_link_status().is_armed);
    }
}

static void test_full_resolution_has_all_channels(void)
{
    simulation_reset(1, 0);
    transmitter.switch_mode = SWITCH_MODE_HYBRID_OR_16CH;
    transmitter.is_armed = true;
    for (unsigned i = 0; i < 16; i++)
    {
        transmitter.channels[i] = 200 + 100 * i;
    }
    connect();
    simulation_run_ms(3000);
    CHECK_EQUAL(16, receiver_link_status().channel_count);
    for (unsigned i = 0; i < 16; i++)
    {
        CHECK_EQUAL(transmitter.channels[i] & ~1U, receiver_stats.last_channels.values[i]);
    }
}

static void test_follows_rate_change(void)
{
    simulation_reset(RATE_INDEX_50HZ, 0);
    connect();
    simulation_run_ms(2000);
    transmitter.rate_index = RATE_INDEX_100HZ;
    transmitter_switch_on();
    CHECK(simulation_run_until(LINK_DISCONNECTED, 10000) < 10000);
    CHECK(simulation_run_until(LINK_CONNECTED, CONNECT_LIMIT_MS) < CONNECT_LIMIT_MS);
    CHECK_EQUAL(RATE_INDEX_100HZ, receiver_link_status().rate_index);
}

static void test_ignores_other_transmitters(void)
{
    simulation_reset(RATE_INDEX_100HZ, RATE_INDEX_100HZ);
    transmitter.uid.bytes[5] ^= 0x80;
    transmitter_switch_on();
    CHECK_EQUAL(CONNECT_LIMIT_MS, simulation_run_until(LINK_CONNECTED, CONNECT_LIMIT_MS));
}

static void test_binding(void)
{
    const elrs_uid_t new_uid = {{0, 0, 0xA1, 0xB2, 0xC3, 0xD4}};
    uint8_t bind_message[5] = {0x09, 0xA1, 0xB2, 0xC3, 0xD4};
    elrs_uid_t received_uid;

    simulation_reset(RATE_INDEX_50HZ, 0);
    transmitter.uid = (elrs_uid_t){{0x77, 0x88, 0xA1, 0xB2, 0xC3, 0xD4}};
    transmitter.is_binding = true;
    receiver_link_enter_binding();
    CHECK(receiver_link_status().is_binding);
    simulation_run_ms(1000);
    CHECK(!receiver_link_take_new_uid(&received_uid));

    transmitter_switch_on();
    transmitter_send_message(bind_message, sizeof(bind_message));
    simulation_run_ms(1000);
    CHECK(receiver_link_take_new_uid(&received_uid));
    CHECK(uid_equals(&received_uid, &new_uid));
    CHECK(!receiver_link_status().is_binding);

    transmitter.is_binding = false;
    connect();
}

static void test_model_match(void)
{
    simulation_reset(RATE_INDEX_100HZ, RATE_INDEX_100HZ);
    transmitter.model_id = 5;
    receiver_link_set_model_id(5);
    connect();
    simulation_run_ms(3000);
    CHECK(receiver_link_status().has_model_match);
    CHECK(receiver_stats.channel_updates > 0);

    receiver_link_set_model_id(6);
    simulation_run_ms(5000);
    CHECK(!receiver_link_status().has_model_match);
    clear_stats();
    simulation_run_ms(1000);
    CHECK_EQUAL(0, receiver_stats.channel_updates); /* the wrong model must not move */
    CHECK_EQUAL(LINK_CONNECTED, receiver_link_status().state);
}

static void test_telemetry_messages(void)
{
    for (uint8_t rate_index = 0; rate_index < AIR_RATE_COUNT; rate_index++)
    {
        uint8_t message[64];
        int sent = 0;

        simulation_reset(rate_index, rate_index);
        transmitter.telemetry_ratio = 4;
        environment.receiver_rssi_dbm = -87;
        connect();
        simulation_run_ms(1000);
        clear_stats();
        for (int i = 0; i < 60000; i++)
        {
            for (unsigned byte = 0; byte < sizeof(message); byte++)
            {
                message[byte] = (uint8_t)(sent + byte * 3);
            }
            sent += receiver_link_send_message(message, sizeof(message));
            simulation_run_ms(1);
        }
        CHECK(transmitter_stats.messages_received >= sent - 2);
        CHECK(transmitter_stats.messages_received >= 8);
        CHECK_EQUAL(87, transmitter_stats.reported_rssi);
        CHECK(transmitter_stats.reported_link_quality >= 99);
        CHECK(transmitter_stats.reported_model_match);
        for (unsigned byte = 1; byte < sizeof(message); byte++)
        {
            CHECK_EQUAL((uint8_t)(transmitter_stats.last_message[0] + byte * 3), transmitter_stats.last_message[byte]);
        }
    }
}

/* This is the path of firmware updates; also with a bad link. */
static void test_uplink_messages(void)
{
    for (int loss = 0; loss <= 20; loss += 20)
    {
        uint8_t message[60];
        int sent = 0;

        simulation_reset(RATE_INDEX_50HZ, RATE_INDEX_50HZ);
        environment.packet_loss_percent = loss;
        transmitter.telemetry_ratio = 2; /* transmitters switch to this while sending data */
        connect();
        simulation_run_ms(1000);
        clear_stats();
        for (int i = 0; i < 60000; i++)
        {
            if (!transmitter_is_sending_message())
            {
                memset(message, ++sent, sizeof(message));
                transmitter_send_message(message, sizeof(message));
            }
            simulation_run_ms(1);
        }
        printf("   50 Hz, %2d %% loss: %d bytes/s\n", loss, receiver_stats.uplink_messages * (int)sizeof(message) / 60);
        CHECK(receiver_stats.uplink_messages >= sent - 2);
        CHECK(receiver_stats.uplink_messages > 30);
        CHECK(receiver_stats.last_uplink_message[0] == receiver_stats.last_uplink_message[59]);
    }
}

int main(void)
{
    srand(1);
    RUN(test_connects_at_every_rate);
    RUN(test_connects_without_the_crystal);
    RUN(test_connects_without_crystal_and_interrupt);
    RUN(test_connects_with_the_clock_of_the_radio);
    RUN(test_holds_the_link_when_the_clock_of_the_radio_comes_and_goes);
    RUN(test_holds_the_link_without_the_crystal_while_temperature_changes);
    RUN(test_reconnects_quickly_at_the_last_rate);
    RUN(test_survives_packet_loss);
    RUN(test_channels_and_switch_modes);
    RUN(test_full_resolution_has_all_channels);
    RUN(test_follows_rate_change);
    RUN(test_ignores_other_transmitters);
    RUN(test_binding);
    RUN(test_model_match);
    RUN(test_telemetry_messages);
    RUN(test_uplink_messages);
    return 0;
}
