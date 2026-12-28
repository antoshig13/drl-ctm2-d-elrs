/* VTX control against a simulated VTX: from the radio's script, a switch and the console. */
#include <string.h>

#include "check.h"
#include "config/user_config.h"
#include "console_commands.h"
#include "crsf/crsf_frame.h"
#include "drivers/console.h"
#include "ec/ec_link.h"
#include "elrs/rc_channels.h"
#include "fakes/fake_uart_port.h"
#include "fakes/fake_vtx.h"
#include "vtx/vtx_channels.h"
#include "vtx/vtx_control.h"
#include "vtx/vtx_remote.h"
#include "vtx/vtx_switch.h"

static uint32_t now_ms;
static bool is_armed;
static uint8_t answer[CRSF_MAX_FRAME_SIZE];
static int answer_count;

/* ------------------------------------------------------------------- fakes */

static char console_text[4096];
static const char *typed = "";

void console_print(const char *text)
{
    strncat(console_text, text, sizeof(console_text) - strlen(console_text) - 1U);
}

void console_print_number(int32_t number)
{
    char text[16];

    snprintf(text, sizeof(text), "%d", (int)number);
    console_print(text);
}

bool console_read(char *character)
{
    *character = *typed;
    return *typed != '\0' && *typed++ != '\0';
}

static void on_reply(const uint8_t *frame)
{
    memcpy(answer, frame, crsf_frame_size(frame));
    answer_count++;
}

static void run_ms(uint32_t duration_ms)
{
    for (uint32_t i = 0; i < duration_ms; i++)
    {
        now_ms++;
        vtx_control_poll(is_armed, now_ms);
        vtx_remote_poll(is_armed, on_reply);
        console_commands_poll(is_armed, now_ms);
        fake_vtx_run(now_ms);
    }
}

static void start(uint16_t frequency_mhz, uint8_t power_level)
{
    const vtx_setup_t setup = {frequency_mhz, power_level, true};

    fake_uart_reset();
    is_armed = false;
    answer_count = 0;
    console_text[0] = '\0';
    fake_vtx_power_on();
    vtx_remote_init();
    vtx_control_init(&setup, now_ms);
}

static vtx_result_t request_frequency(uint16_t frequency_mhz)
{
    return vtx_control_request(&(vtx_change_t){.has_frequency = true, .values.frequency_mhz = frequency_mhz}, is_armed);
}

static vtx_result_t request_power(uint8_t power_level)
{
    return vtx_control_request(&(vtx_change_t){.has_power = true, .values.power_level = power_level}, is_armed);
}

static vtx_result_t request_on(bool is_on)
{
    return vtx_control_request(&(vtx_change_t){.has_on = true, .values.is_on = is_on}, is_armed);
}

/* --------------------------------------------------------------- the driver */

static void test_leaves_the_vtx_alone_without_a_choice(void)
{
    start(VTX_FREQUENCY_UNKNOWN, VTX_POWER_UNCHANGED);
    run_ms(60000);
    CHECK_EQUAL(0, fake_vtx.tune_count);
    CHECK_EQUAL(FAKE_VTX_PIN_FREQUENCY, fake_vtx.transmitting_mhz);
    CHECK(vtx_control_status().is_answering);
    CHECK(vtx_control_status().is_transmitting);
    CHECK_EQUAL(FAKE_VTX_PIN_FREQUENCY, vtx_control_status().frequency_mhz);
    CHECK_EQUAL(VTX_FREQUENCY_UNKNOWN, vtx_control_status().setup.frequency_mhz); /* which is not to be saved */
    CHECK(vtx_control_status().is_confirmed);
    CHECK_EQUAL(VTX_RESULT_NO_FREQUENCY, request_power(1));
}

static void test_changes_are_confirmed(void)
{
    vtx_setup_t setup;

    start(VTX_FREQUENCY_UNKNOWN, VTX_POWER_UNCHANGED);
    run_ms(3000);
    CHECK_EQUAL(VTX_RESULT_OK, request_frequency(5800));
    CHECK(vtx_control_status().is_busy);
    run_ms(5000);
    CHECK_EQUAL(5800, fake_vtx.transmitting_mhz);
    CHECK_EQUAL(2, fake_vtx.active_power_code);
    CHECK(vtx_control_status().is_confirmed);
    CHECK_EQUAL(5800, vtx_control_status().setup.frequency_mhz);
    CHECK(vtx_control_take_confirmed_change(&setup));
    CHECK_EQUAL(5800, setup.frequency_mhz);
    CHECK(!vtx_control_take_confirmed_change(&setup));

    CHECK_EQUAL(VTX_RESULT_OK, request_power(1));
    run_ms(5000);
    CHECK_EQUAL(0, fake_vtx.active_power_code);
    CHECK_EQUAL(5800, fake_vtx.transmitting_mhz);
    CHECK_EQUAL(1, vtx_control_status().setup.power_level);
    CHECK_EQUAL(1, vtx_control_status().is_confirmed);
}

static void test_limits(void)
{
    start(5800, 2);
    run_ms(8000);
    const unsigned tunes = fake_vtx.tune_count;

    for (unsigned mhz = 0; mhz <= UINT16_MAX; mhz++)
    {
        if (mhz < USER_VTX_MIN_MHZ || mhz > USER_VTX_MAX_MHZ)
        {
            CHECK_EQUAL(VTX_RESULT_OUT_OF_RANGE, request_frequency((uint16_t)mhz));
        }
    }
    CHECK_EQUAL(VTX_RESULT_OUT_OF_RANGE, request_power(0));
    CHECK_EQUAL(VTX_RESULT_OUT_OF_RANGE, request_power(USER_VTX_MAX_POWER_LEVEL + 1));
    run_ms(8000);
    CHECK_EQUAL(tunes, fake_vtx.tune_count);
}

static void test_off_and_on(void)
{
    start(5800, 2);
    run_ms(8000);
    CHECK_EQUAL(VTX_RESULT_OK, request_on(false));
    run_ms(5000);
    CHECK(vtx_control_status().is_confirmed);
    CHECK(!vtx_control_status().setup.is_on);
    for (int i = 0; i < 60; i++)
    {
        run_ms(1000);
        CHECK_EQUAL(0, fake_vtx.transmitting_mhz);
    }

    CHECK_EQUAL(VTX_RESULT_OK, request_frequency(5658)); /* stays off */
    run_ms(5000);
    CHECK_EQUAL(0, fake_vtx.transmitting_mhz);
    CHECK(vtx_control_status().is_confirmed);

    CHECK_EQUAL(VTX_RESULT_OK, request_on(true));
    for (int i = 0; i < 8000; i++)
    {
        run_ms(1); /* nothing may go out on the old frequency */
        CHECK(fake_vtx.transmitting_mhz == 0U || fake_vtx.transmitting_mhz == 5658U);
    }
    CHECK_EQUAL(5658, fake_vtx.transmitting_mhz);
    CHECK(vtx_control_status().is_confirmed);
}

static vtx_result_t cut_power(void)
{
    return vtx_control_request(&(vtx_change_t){.cuts_power = true}, is_armed);
}

static void test_power_cut(void)
{
    start(5800, 1);
    run_ms(8000);
    is_armed = true;
    CHECK_EQUAL(VTX_RESULT_ARMED, cut_power());
    CHECK(!vtx_control_status().is_power_cut);
    is_armed = false;

    CHECK_EQUAL(VTX_RESULT_OK, cut_power());
    CHECK(vtx_control_status().is_power_cut);
    fake_vtx.is_connected = false;
    run_ms(30000);
    CHECK(vtx_control_status().is_power_cut);
    CHECK(!vtx_control_status().is_busy);
    CHECK_EQUAL(VTX_RESULT_POWER_CUT, request_frequency(5880));
    CHECK_EQUAL(VTX_RESULT_POWER_CUT, request_power(2));
    CHECK_EQUAL(VTX_RESULT_POWER_CUT, request_on(false));

    for (int has_greeting = 0; has_greeting < 2; has_greeting++)
    {
        CHECK_EQUAL(VTX_RESULT_OK, request_on(true));
        CHECK(!vtx_control_status().is_power_cut);
        run_ms(1000);
        fake_vtx_power_on();
        if (!has_greeting)
        {
            fake_uart_reset();
        }
        run_ms(8000);
        CHECK(vtx_control_status().is_confirmed);
        CHECK(vtx_control_status().setup.is_on);
        CHECK_EQUAL(5800, fake_vtx.transmitting_mhz);
        CHECK_EQUAL(0, fake_vtx.active_power_code);
        CHECK_EQUAL(VTX_RESULT_OK, cut_power());
        run_ms(1000);
    }
}

static void test_off_without_a_choice(void)
{
    vtx_setup_t setup;

    start(VTX_FREQUENCY_UNKNOWN, VTX_POWER_UNCHANGED);
    run_ms(3000);
    CHECK_EQUAL(VTX_RESULT_OK, request_on(false));
    run_ms(5000);
    CHECK_EQUAL(0, fake_vtx.transmitting_mhz);
    CHECK(!vtx_control_status().is_transmitting);
    CHECK(vtx_control_status().is_confirmed);
    CHECK(vtx_control_take_confirmed_change(&setup));
    CHECK_EQUAL(VTX_FREQUENCY_UNKNOWN, setup.frequency_mhz);

    CHECK_EQUAL(VTX_RESULT_OK, request_on(true));
    run_ms(5000);
    CHECK_EQUAL(FAKE_VTX_PIN_FREQUENCY, fake_vtx.transmitting_mhz);
    CHECK(vtx_control_status().is_transmitting);
    CHECK(vtx_control_status().is_confirmed);
}

/* 1.1.1 could not set a power, but may have saved one while the VTX was off. */
static void test_power_chosen_while_off(void)
{
    start(5800, VTX_POWER_UNCHANGED);
    run_ms(8000);
    CHECK_EQUAL(VTX_RESULT_OK, request_on(false));
    run_ms(5000);
    CHECK_EQUAL(VTX_RESULT_OK, request_power(1));
    run_ms(5000);
    CHECK_EQUAL(VTX_RESULT_OK, request_on(true));
    run_ms(5000);
    CHECK(vtx_control_status().is_confirmed);
    CHECK_EQUAL(5800, fake_vtx.transmitting_mhz);
    CHECK_EQUAL(0, fake_vtx.active_power_code);
}

static void test_nothing_changes_while_armed(void)
{
    start(5800, 2);
    run_ms(8000);
    is_armed = true;
    const unsigned tunes = fake_vtx.tune_count;

    CHECK_EQUAL(VTX_RESULT_ARMED, request_frequency(5658));
    CHECK_EQUAL(VTX_RESULT_ARMED, request_power(1));
    CHECK_EQUAL(VTX_RESULT_ARMED, request_on(false));
    run_ms(60000);
    CHECK_EQUAL(tunes, fake_vtx.tune_count);
    CHECK_EQUAL(5800, fake_vtx.transmitting_mhz);
}

/* It comes back on the channel of its pins, in the worst case in flight. */
static void test_a_restarted_vtx_gets_its_setup_again(void)
{
    start(5800, 1);
    run_ms(8000);
    is_armed = true;
    fake_vtx_power_on();
    CHECK_EQUAL(FAKE_VTX_PIN_FREQUENCY, fake_vtx.transmitting_mhz);
    run_ms(1500);
    CHECK_EQUAL(5800, fake_vtx.transmitting_mhz);
    CHECK_EQUAL(0, fake_vtx.active_power_code);
    run_ms(5000);
    CHECK(vtx_control_status().is_confirmed);

    is_armed = false;
    CHECK_EQUAL(VTX_RESULT_OK, request_on(false));
    run_ms(5000);
    fake_vtx_power_on();
    run_ms(3000);
    CHECK_EQUAL(0, fake_vtx.transmitting_mhz);
}

static void test_a_restart_during_a_change(void)
{
    for (uint32_t delay_ms = 0; delay_ms < 2500; delay_ms += 7)
    {
        start(5800, 2);
        run_ms(8000);
        CHECK_EQUAL(VTX_RESULT_OK, request_frequency(5880));
        run_ms(delay_ms);
        fake_vtx_power_on();
        run_ms(8000);
        CHECK_EQUAL(5880, fake_vtx.transmitting_mhz);
        CHECK(vtx_control_status().is_confirmed);
    }
}

static void test_a_silent_vtx(void)
{
    start(5800, 2);
    fake_vtx.is_connected = false;
    fake_uart_reset(); /* its greeting got lost */
    run_ms(10000);
    CHECK(!vtx_control_status().is_answering);
    CHECK_EQUAL(VTX_RESULT_OK, request_frequency(5880));
    run_ms(5000);
    CHECK_EQUAL(VTX_RESULT_NO_ANSWER, vtx_control_status().result);
    CHECK(!vtx_control_status().is_confirmed);
    CHECK(!vtx_control_status().is_busy);

    fake_vtx.is_connected = true;
    run_ms(10000);
    CHECK_EQUAL(5800, fake_vtx.transmitting_mhz); /* the change has failed, so the old one counts */
    CHECK(vtx_control_status().is_confirmed);
}

static void test_a_failed_change_is_not_undone_in_flight(void)
{
    start(5800, 2);
    run_ms(8000);
    fake_vtx.refuses_frequencies = true;
    CHECK_EQUAL(VTX_RESULT_OK, request_frequency(5880));
    run_ms(500);
    CHECK_EQUAL(VTX_RESULT_REFUSED, vtx_control_status().result);
    CHECK(!vtx_control_status().is_confirmed);

    fake_vtx.refuses_frequencies = false;
    is_armed = true;
    const unsigned tunes = fake_vtx.tune_count;
    run_ms(60000);
    CHECK_EQUAL(tunes, fake_vtx.tune_count);
    is_armed = false;
    run_ms(8000);
    CHECK(vtx_control_status().is_confirmed);
    CHECK_EQUAL(5800, vtx_control_status().setup.frequency_mhz);
}

static void test_no_lock_is_reported(void)
{
    start(5800, 2);
    run_ms(8000);
    fake_vtx.never_locks = true;
    CHECK_EQUAL(VTX_RESULT_OK, request_frequency(5880));
    run_ms(9000);
    CHECK_EQUAL(VTX_RESULT_NOT_CONFIRMED, vtx_control_status().result);
    run_ms(60000);
    CHECK(!vtx_control_status().is_confirmed);
    CHECK(!vtx_control_status().is_transmitting);
    CHECK(fake_vtx.tune_count < 10); /* gives up instead of retuning forever */
}

static void test_lost_answers(void)
{
    for (int lost = 1; lost < 3; lost++)
    {
        start(5800, 2);
        run_ms(8000);
        fake_vtx.answers_to_lose = lost;
        CHECK_EQUAL(VTX_RESULT_OK, request_frequency(5880));
        run_ms(8000);
        CHECK_EQUAL(5880, fake_vtx.transmitting_mhz);
        CHECK(vtx_control_status().is_confirmed);
    }
}

/* --------------------------------------------------------------- the switch */

static bool turn_switch(uint16_t value, bool is_connected, uint32_t duration_ms, uint16_t *frequency_mhz)
{
    bool is_chosen = false;

    for (uint32_t i = 0; i < duration_ms; i++)
    {
        const vtx_switch_input_t input = {(uint16_t)(value + rand() % 5 - 2), is_connected, is_armed};
        uint16_t chosen;

        if (vtx_switch_poll(&input, ++now_ms, &chosen))
        {
            CHECK(!is_chosen);
            is_chosen = true;
            *frequency_mhz = chosen;
        }
    }
    return is_chosen;
}

static void test_switch(void)
{
    uint16_t frequency_mhz = 0;

    is_armed = false;
    vtx_switch_init();
    CHECK(!turn_switch(992, true, 5000, &frequency_mhz)); /* an unused channel stays in the middle */
    CHECK(turn_switch(193, true, 1000, &frequency_mhz));
    CHECK_EQUAL(5658, frequency_mhz);
    CHECK(turn_switch(1790, true, 1000, &frequency_mhz));
    CHECK_EQUAL(5917, frequency_mhz);
    CHECK(turn_switch(511, true, 1000, &frequency_mhz));
    CHECK_EQUAL(5695, frequency_mhz);
    CHECK(!turn_switch(1790, true, 300, &frequency_mhz)); /* only passing through */
    CHECK(!turn_switch(511, true, 1000, &frequency_mhz));

    is_armed = true;
    CHECK(!turn_switch(193, true, 1000, &frequency_mhz));
    is_armed = false;
    CHECK(!turn_switch(193, true, 1000, &frequency_mhz)); /* disarming does not catch up */
    CHECK(!turn_switch(1790, false, 1000, &frequency_mhz));
    CHECK(!turn_switch(1790, true, 1000, &frequency_mhz)); /* nor does a new connection */
    CHECK(turn_switch(193, true, 1000, &frequency_mhz));
}

/* ------------------------------------------------------- the radio's script */

static bool from_script(const uint8_t *payload, uint8_t length)
{
    uint8_t frame[CRSF_MAX_FRAME_SIZE];

    crsf_frame_build_extended(frame, CRSF_TYPE_PRIVATE, CRSF_ADDRESS_RECEIVER, CRSF_ADDRESS_LUA_SCRIPT, payload,
                              length);
    return vtx_remote_handle(frame, is_armed, on_reply);
}

static void check_answer(uint8_t number, uint8_t result, uint8_t flags, uint16_t mhz, uint8_t power)
{
    const uint8_t *payload = &answer[CRSF_OFFSET_EXTENDED_PAYLOAD];

    CHECK(crsf_frame_is_valid(answer, sizeof(answer)));
    CHECK_EQUAL(CRSF_ADDRESS_LUA_SCRIPT, answer[CRSF_OFFSET_DESTINATION]);
    CHECK_EQUAL(0x90, payload[0]);
    CHECK_EQUAL(number, payload[1]);
    CHECK_EQUAL(result, payload[2]);
    CHECK_EQUAL(flags, payload[3]);
    CHECK_EQUAL(mhz, payload[4] | payload[5] << 8);
    CHECK_EQUAL(power | USER_VTX_MAX_POWER_LEVEL << 4, payload[6]);
}

static void test_requests_of_the_script(void)
{
    const uint8_t set_5880[] = {0x11, 7, 1, 5880 & 0xFF, 5880 >> 8, 0, 0};
    const uint8_t set_9999[] = {0x11, 8, 1, 9999 & 0xFF, 9999 >> 8, 0, 0};
    const uint8_t set_off[] = {0x11, 9, 4, 0, 0, 0, 0};

    start(5800, 2);
    run_ms(8000);
    CHECK_EQUAL(0, answer_count);
    CHECK(!from_script((const uint8_t[]){0x01, 2, 3}, 3)); /* a firmware update */
    CHECK(from_script((const uint8_t[]){0x10}, 1));
    check_answer(0, 0, 2 | 4 | 8 | 16, 5800, 2);

    const unsigned tunes = fake_vtx.tune_count;
    answer_count = 0;
    CHECK(from_script(set_5880, sizeof(set_5880)));
    check_answer(7, 0, 1 | 2 | 4 | 8 | 16, 5800, 2);
    CHECK(from_script(set_5880, sizeof(set_5880))); /* repeated by the radio */
    run_ms(1000);
    CHECK(from_script(set_5880, sizeof(set_5880)));
    run_ms(5000);
    CHECK_EQUAL(4, answer_count); /* the last one by itself */
    check_answer(7, 0, 2 | 4 | 8 | 16, 5880, 2);
    CHECK_EQUAL(tunes + 1U, fake_vtx.tune_count);

    CHECK(from_script(set_9999, sizeof(set_9999)));
    check_answer(8, VTX_RESULT_OUT_OF_RANGE, 2 | 4 | 8 | 16, 5880, 2);

    is_armed = true;
    CHECK(from_script(set_off, sizeof(set_off)));
    check_answer(9, VTX_RESULT_ARMED, 2 | 4 | 8 | 16 | 32, 5880, 2);
    is_armed = false;
    CHECK(from_script(set_off, sizeof(set_off))); /* the refusal was for good */
    run_ms(5000);
    CHECK_EQUAL(5880, fake_vtx.transmitting_mhz);
}

/* -------------------------------------------------------------- the console */

static bool type_line(const char *text, const char *expected)
{
    console_text[0] = '\0';
    typed = text;
    run_ms(5000);
    return strstr(console_text, expected) != NULL;
}

static void test_console(void)
{
    start(VTX_FREQUENCY_UNKNOWN, VTX_POWER_UNCHANGED);
    run_ms(3000);
    CHECK(type_line("vtx\r", "on, 5665 MHz E3, confirmed"));
    CHECK(type_line("vtx r1\r\n", "5658 MHz R1, confirmed, output on"));
    CHECK_EQUAL(5658, fake_vtx.transmitting_mhz);
    CHECK(type_line("  vtx   5801 \r", "5801 MHz , confirmed"));
    CHECK(type_line("vtx poww\b\bwer 1\r", "power 1, confirmed"));
    CHECK_EQUAL(0, fake_vtx.active_power_code);
    CHECK(type_line("vtx off\r", "vtx: off"));
    CHECK_EQUAL(0, fake_vtx.transmitting_mhz);
    CHECK(type_line("vtx on\r", "output on"));
    CHECK(type_line("vtx 2015\r", "out of range"));
    CHECK(type_line("vtx R9\r", "choose a channel"));
    CHECK(type_line("vtx power 999999\r", "choose a channel"));
    CHECK(type_line("vtx list\r", "R: 5658 5695"));
    CHECK(type_line("ec\r", "silent"));
    CHECK(type_line("vtx R1 and much more than fits into one line of this console\r", "choose a channel"));
    is_armed = true;
    CHECK(type_line("vtx R2\r", "disarm first"));
}

static void test_channel_table(void)
{
    uint16_t frequency_mhz;

    for (uint8_t band = 0; band < vtx_band_count(); band++)
    {
        for (unsigned channel = 0; channel < VTX_CHANNELS_PER_BAND; channel++)
        {
            const char name[] = {vtx_band_at(band)->letter, (char)('1' + channel), '\0'};

            CHECK(vtx_channel_frequency(name, &frequency_mhz));
            CHECK(frequency_mhz >= USER_VTX_MIN_MHZ && frequency_mhz <= USER_VTX_MAX_MHZ);
        }
    }
    CHECK(strcmp(vtx_channel_name(5880).text, "R7") == 0);
    CHECK(strcmp(vtx_channel_name(5801).text, "") == 0);
}

int main(void)
{
    srand(1);
    RUN(test_leaves_the_vtx_alone_without_a_choice);
    RUN(test_changes_are_confirmed);
    RUN(test_limits);
    RUN(test_off_and_on);
    RUN(test_power_cut);
    RUN(test_off_without_a_choice);
    RUN(test_power_chosen_while_off);
    RUN(test_nothing_changes_while_armed);
    RUN(test_a_restarted_vtx_gets_its_setup_again);
    RUN(test_a_restart_during_a_change);
    RUN(test_a_silent_vtx);
    RUN(test_a_failed_change_is_not_undone_in_flight);
    RUN(test_no_lock_is_reported);
    RUN(test_lost_answers);
    RUN(test_switch);
    RUN(test_requests_of_the_script);
    RUN(test_console);
    RUN(test_channel_table);
    return 0;
}
