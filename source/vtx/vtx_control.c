#include "vtx/vtx_control.h"

#include <string.h>

#include "config/user_config.h"
#include "drivers/uart_port.h"
#include "vtx/vtx_dialogue.h"

#define BAUD_RATE 115200U
#define LINE_CAPACITY 64U

#define ANSWER_TIMEOUT_MS 500U
#define MAX_TRIES 3U
#define SILENT_COMMAND_TIME_MS 100U

/* The VTX checks its lock once per second and switches its output back on only after that. */
#define SETTLE_TIME_MS 1500U
#define CHECK_REPEAT_MS 500U
#define CHECK_TIMEOUT_MS 5000U

#define MONITOR_PERIOD_MS 5000U
#define SEARCH_PERIOD_MS 1000U
#define SILENT_MONITORS_ALLOWED 2U

#define TIME_TO_RESTART_MS 1000U
#define TIME_TO_POWER_UP_MS 3000U /* when its greeting gets lost */
#define MAX_RESTORE_ATTEMPTS 3U

_Static_assert(USER_VTX_MAX_POWER_LEVEL <= VTX_HIGHEST_POWER_LEVEL, "the VTX has four power levels");

typedef enum
{
    JOB_NONE,
    JOB_MONITOR, /* only reads */
    JOB_CHANGE,
    JOB_RESTORE,
} job_t;

typedef enum
{
    RESTORE_NOTHING,
    RESTORE_WHEN_DISARMED, /* a change went wrong. The picture may be fine, so leave it alone in flight. */
    RESTORE_NOW,           /* the VTX has restarted and is on another channel */
} restore_t;

typedef struct
{
    job_t job;
    vtx_step_t step;
    vtx_setup_t setup; /* what the job wants */
    bool is_waiting;   /* for an answer */
    uint8_t tries;
    uint32_t sent_ms;
    uint32_t next_send_ms;
    uint32_t checks_until_ms;

    vtx_setup_t wanted; /* the last confirmed change, or the stored setup */
    bool has_queued;
    vtx_setup_t queued;
    restore_t restore;
    uint8_t restore_attempts;
    uint32_t ready_ms; /* not before the VTX has started */
    uint32_t next_job_ms;

    bool is_answering;
    uint8_t silent_monitors;
    bool is_confirmed;
    vtx_facts_t facts;
    bool is_power_cut;
    uint16_t own_frequency_mhz;   /* of the channel that its pins select, once it was read */
    uint16_t tuned_frequency_mhz; /* the last one that it took from here since it started */
    vtx_result_t result;
    bool has_confirmed_change;

    char line[LINE_CAPACITY];
    uint8_t line_length;
} vtx_t;

static vtx_t vtx;

static bool has_passed(uint32_t time_ms, uint32_t now_ms)
{
    return (int32_t)(now_ms - time_ms) >= 0;
}

/* -------------------------------------------------------------------- jobs */

/* Power, on and off need a set_freq to take effect, so without a chosen frequency its own one is sent. */
static vtx_setup_t setup_to_send(void)
{
    vtx_setup_t setup = vtx.setup;

    if (setup.frequency_mhz == VTX_FREQUENCY_UNKNOWN)
    {
        setup.frequency_mhz = vtx.own_frequency_mhz;
    }
    return setup;
}

static uint32_t pause_before(vtx_step_t step)
{
    switch (step)
    {
    case VTX_STEP_READ_POWER:
        return SILENT_COMMAND_TIME_MS;
    case VTX_STEP_READ_LOCK:
        return SETTLE_TIME_MS;
    default:
        return 0;
    }
}

static void enter_step(vtx_step_t step, uint32_t now_ms)
{
    const vtx_setup_t setup = setup_to_send();

    vtx.step = vtx_dialogue_next_step(step, &setup);
    vtx.next_send_ms = now_ms + pause_before(vtx.step);
    vtx.is_waiting = false;
    vtx.tries = 0;
    vtx.checks_until_ms = now_ms + CHECK_TIMEOUT_MS;
}

static void start_job(job_t job, const vtx_setup_t *setup, uint32_t now_ms)
{
    vtx.job = job;
    vtx.setup = *setup;
    if (job == JOB_MONITOR)
    {
        enter_step(VTX_STEP_READ_PINS, now_ms);
        return;
    }
    vtx.is_confirmed = false;
    enter_step(VTX_STEP_SET_POWER, now_ms);
}

static void finish_change(vtx_result_t result)
{
    vtx.result = result;
    vtx.restore_attempts = 0;
    if (result == VTX_RESULT_OK)
    {
        vtx.wanted = vtx.setup;
        vtx.has_confirmed_change = true;
        vtx.restore = RESTORE_NOTHING;
    }
    else
    {
        vtx.restore = RESTORE_WHEN_DISARMED;
    }
}

static void finish_restore(vtx_result_t result)
{
    vtx.restore_attempts++;
    if (result == VTX_RESULT_OK || vtx.restore_attempts >= MAX_RESTORE_ATTEMPTS)
    {
        vtx.restore = RESTORE_NOTHING;
    }
}

/* It has started on its own channel, and nothing else was ever asked for. */
static bool is_untouched_as_wanted(void)
{
    return vtx.wanted.is_on && vtx.wanted.frequency_mhz == VTX_FREQUENCY_UNKNOWN &&
           vtx.own_frequency_mhz != VTX_FREQUENCY_UNKNOWN && vtx.tuned_frequency_mhz == VTX_FREQUENCY_UNKNOWN &&
           vtx.restore == RESTORE_NOTHING;
}

static void finish_monitor(vtx_result_t result)
{
    if (result == VTX_RESULT_OK && is_untouched_as_wanted())
    {
        vtx.is_confirmed = true;
    }
    if (result != VTX_RESULT_OK && vtx.silent_monitors < SILENT_MONITORS_ALLOWED)
    {
        vtx.silent_monitors++;
    }
    if (vtx.silent_monitors >= SILENT_MONITORS_ALLOWED)
    {
        vtx.is_answering = false;
    }
}

static void finish_job(vtx_result_t result, uint32_t now_ms)
{
    const job_t job = vtx.job;

    vtx.job = JOB_NONE;
    if (job == JOB_MONITOR)
    {
        finish_monitor(result);
    }
    else
    {
        vtx.is_confirmed = result == VTX_RESULT_OK;
        vtx.is_answering = vtx.is_answering && result != VTX_RESULT_NO_ANSWER;
        if (job == JOB_CHANGE)
        {
            finish_change(result);
        }
        else
        {
            finish_restore(result);
        }
    }

    const bool is_restore_waiting = vtx.is_answering && vtx.restore != RESTORE_NOTHING;
    vtx.next_job_ms = now_ms + (vtx.is_answering && !is_restore_waiting ? MONITOR_PERIOD_MS : SEARCH_PERIOD_MS);
}

static void send_step(uint32_t now_ms)
{
    const vtx_setup_t setup = setup_to_send();
    const vtx_command_t command = vtx_dialogue_command(vtx.step, &setup, &vtx.facts);

    (void)uart_port_write(UART_PORT_2, (const uint8_t *)command.text, command.length);
    vtx.is_waiting = true;
    vtx.sent_ms = now_ms;
    vtx.tries++;
    if (!vtx_dialogue_has_answer(vtx.step))
    {
        enter_step(vtx.step + 1U, now_ms); /* which reads back whether it worked */
    }
}

static void continue_job(uint32_t now_ms)
{
    if (!vtx.is_waiting)
    {
        if (has_passed(vtx.next_send_ms, now_ms))
        {
            send_step(now_ms);
        }
    }
    else if (now_ms - vtx.sent_ms >= ANSWER_TIMEOUT_MS)
    {
        if (vtx.tries < MAX_TRIES)
        {
            send_step(now_ms);
        }
        else
        {
            finish_job(VTX_RESULT_NO_ANSWER, now_ms);
        }
    }
}

static void handle_answer(vtx_answer_t answer, uint32_t now_ms)
{
    vtx.is_answering = true;
    vtx.silent_monitors = 0;
    if (answer == VTX_ANSWER_BAD)
    {
        finish_job(VTX_RESULT_REFUSED, now_ms);
    }
    else if (answer == VTX_ANSWER_GOOD)
    {
        if (vtx.step == VTX_STEP_SET_FREQUENCY)
        {
            vtx.tuned_frequency_mhz = setup_to_send().frequency_mhz;
        }
        enter_step(vtx.step + 1U, now_ms);
        if (vtx.step == VTX_STEP_DONE)
        {
            finish_job(VTX_RESULT_OK, now_ms);
        }
    }
    else if (has_passed(vtx.checks_until_ms, now_ms))
    {
        finish_job(VTX_RESULT_NOT_CONFIRMED, now_ms);
    }
    else
    {
        vtx.is_waiting = false;
        vtx.tries = 0;
        vtx.next_send_ms = now_ms + CHECK_REPEAT_MS;
    }
}

static bool has_anything_to_restore(void)
{
    return vtx.wanted.frequency_mhz != VTX_FREQUENCY_UNKNOWN || !vtx.wanted.is_on;
}

/* It has lost everything. A change that was on its way starts again. */
static void handle_restart(uint32_t now_ms)
{
    if (vtx.job == JOB_CHANGE && !vtx.has_queued)
    {
        vtx.has_queued = true;
        vtx.queued = vtx.setup;
    }
    vtx.job = JOB_NONE;
    vtx.ready_ms = now_ms + TIME_TO_RESTART_MS;
    vtx.next_job_ms = vtx.ready_ms;
    vtx.is_answering = true;
    vtx.silent_monitors = 0;
    vtx.facts.pins.is_transmitting = true; /* it always starts like this */
    vtx.tuned_frequency_mhz = VTX_FREQUENCY_UNKNOWN;
    vtx.is_confirmed = false;
    vtx.restore = has_anything_to_restore() ? RESTORE_NOW : RESTORE_NOTHING;
    vtx.restore_attempts = 0;
}

/* What it says about itself is kept, whatever the job wants. */
static bool read_state(void)
{
    switch (vtx.step)
    {
    case VTX_STEP_READ_PINS:
        return vtx_dialogue_read_pins(vtx.line, &vtx.facts.pins);
    case VTX_STEP_LEARN_SYNTHESIZER:
        return vtx_dialogue_read_synthesizer(vtx.line, &vtx.facts.synthesizer_control);
    case VTX_STEP_READ_CHANNEL:
        return vtx_dialogue_read_channel(vtx.line, &vtx.own_frequency_mhz);
    default:
        return false;
    }
}

static void handle_line(uint32_t now_ms)
{
    if (vtx_dialogue_is_greeting(vtx.line))
    {
        handle_restart(now_ms);
        return;
    }
    if (vtx.job == JOB_NONE || !vtx.is_waiting)
    {
        return;
    }

    const bool is_state = read_state();
    const vtx_answer_t answer = vtx.job == JOB_MONITOR && is_state
                                    ? VTX_ANSWER_GOOD
                                    : vtx_dialogue_judge(vtx.step, &vtx.setup, &vtx.facts, vtx.line);
    if (answer != VTX_ANSWER_NONE)
    {
        handle_answer(answer, now_ms);
    }
}

static void receive(uint32_t now_ms)
{
    uint8_t byte;

    while (uart_port_read(UART_PORT_2, &byte))
    {
        if (byte != '\r' && byte != '\n')
        {
            if (vtx.line_length < LINE_CAPACITY - 1U)
            {
                vtx.line[vtx.line_length++] = (char)byte;
            }
            continue;
        }
        if (vtx.line_length > 0U)
        {
            vtx.line[vtx.line_length] = '\0';
            vtx.line_length = 0;
            handle_line(now_ms);
        }
    }
}

static bool may_restore(bool is_armed)
{
    return vtx.is_answering && (vtx.restore == RESTORE_NOW || (vtx.restore == RESTORE_WHEN_DISARMED && !is_armed));
}

static void start_next_job(bool is_armed, uint32_t now_ms)
{
    if (vtx.has_queued && is_armed)
    {
        vtx.has_queued = false;
        vtx.result = VTX_RESULT_ARMED;
    }
    if (vtx.has_queued && has_passed(vtx.ready_ms, now_ms))
    {
        vtx.has_queued = false;
        start_job(JOB_CHANGE, &vtx.queued, now_ms);
    }
    else if (has_passed(vtx.next_job_ms, now_ms))
    {
        start_job(may_restore(is_armed) ? JOB_RESTORE : JOB_MONITOR, &vtx.wanted, now_ms);
    }
}

/* -------------------------------------------------------- public functions */

void vtx_control_init(const vtx_setup_t *setup, uint32_t now_ms)
{
    memset(&vtx, 0, sizeof(vtx));
    vtx.wanted = *setup;
    vtx.setup = *setup;
    vtx.ready_ms = now_ms + TIME_TO_RESTART_MS;
    vtx.next_job_ms = vtx.ready_ms;
    vtx.restore = has_anything_to_restore() ? RESTORE_NOW : RESTORE_NOTHING;
    uart_port_open(UART_PORT_2, &(uart_port_config_t){.baud_rate = BAUD_RATE, .wiring = UART_PORT_TWO_WIRES});
}

static vtx_setup_t latest_setup(void)
{
    if (vtx.has_queued)
    {
        return vtx.queued;
    }
    return vtx.job == JOB_CHANGE ? vtx.setup : vtx.wanted;
}

static vtx_result_t check_change(const vtx_change_t *change, const vtx_setup_t *setup, bool is_armed)
{
    if (is_armed)
    {
        return VTX_RESULT_ARMED;
    }
    if (change->cuts_power)
    {
        return VTX_RESULT_OK;
    }
    if (vtx.is_power_cut && !setup->is_on)
    {
        return VTX_RESULT_POWER_CUT;
    }
    if (change->has_frequency &&
        (setup->frequency_mhz < USER_VTX_MIN_MHZ || setup->frequency_mhz > USER_VTX_MAX_MHZ))
    {
        return VTX_RESULT_OUT_OF_RANGE;
    }
    if (change->has_power && (setup->power_level < 1U || setup->power_level > USER_VTX_MAX_POWER_LEVEL))
    {
        return VTX_RESULT_OUT_OF_RANGE;
    }
    if (setup->power_level != VTX_POWER_UNCHANGED && setup->frequency_mhz == VTX_FREQUENCY_UNKNOWN)
    {
        return VTX_RESULT_NO_FREQUENCY;
    }
    return VTX_RESULT_OK;
}

static void cut_power(void)
{
    vtx.is_power_cut = true;
    vtx.job = JOB_NONE;
    vtx.has_queued = false;
    vtx.wanted.is_on = false;
    vtx.restore = RESTORE_NOTHING;
    vtx.is_answering = false;
    vtx.is_confirmed = false;
    vtx.facts.pins.is_transmitting = false;
}

vtx_result_t vtx_control_request(const vtx_change_t *change, bool is_armed)
{
    vtx_setup_t setup = latest_setup();

    if (change->has_frequency)
    {
        setup.frequency_mhz = change->values.frequency_mhz;
    }
    if (change->has_power)
    {
        setup.power_level = change->values.power_level;
    }
    if (change->has_on)
    {
        setup.is_on = change->values.is_on;
    }

    const vtx_result_t result = check_change(change, &setup, is_armed);
    if (result == VTX_RESULT_OK && change->cuts_power)
    {
        cut_power();
    }
    else if (result == VTX_RESULT_OK)
    {
        vtx.is_power_cut = false; /* everything else is refused before */
        vtx.has_queued = true;
        vtx.queued = setup;
    }
    vtx.result = result;
    return result;
}

void vtx_control_poll(bool is_armed, uint32_t now_ms)
{
    if (vtx.is_power_cut)
    {
        vtx.ready_ms = now_ms + TIME_TO_POWER_UP_MS; /* from the moment it gets its power back */
        vtx.next_job_ms = vtx.ready_ms;
        return;
    }
    receive(now_ms);
    if (vtx.job == JOB_NONE)
    {
        start_next_job(is_armed, now_ms);
    }
    if (vtx.job != JOB_NONE)
    {
        continue_job(now_ms);
    }
}

vtx_status_t vtx_control_status(void)
{
    return (vtx_status_t){
        .is_busy = vtx.has_queued || vtx.job == JOB_CHANGE || vtx.job == JOB_RESTORE,
        .is_answering = vtx.is_answering,
        .is_confirmed = vtx.is_confirmed,
        .is_transmitting = vtx.facts.pins.is_transmitting,
        .is_power_cut = vtx.is_power_cut,
        .setup = vtx.wanted,
        .frequency_mhz = vtx.tuned_frequency_mhz != VTX_FREQUENCY_UNKNOWN ? vtx.tuned_frequency_mhz
                                                                          : vtx.own_frequency_mhz,
        .result = vtx.result,
    };
}

bool vtx_control_take_confirmed_change(vtx_setup_t *setup)
{
    const bool has_change = vtx.has_confirmed_change;

    vtx.has_confirmed_change = false;
    *setup = vtx.wanted;
    return has_change;
}
