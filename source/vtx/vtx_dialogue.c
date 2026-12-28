#include "vtx/vtx_dialogue.h"

#include <string.h>

#define TRANSMIT_SWITCHES 0xC000U /* RB15 and RB14 of the dsPIC */
#define CHANNEL_PINS 0x000FU

/* Register 6 of the synthesizer as the VTX has it. Bit 6 is the RF output, the VTX adds the power. */
#define SYNTHESIZER_ON "0x35000076"
#define SYNTHESIZER_OFF "0x35000036"

/* Register 4 differs between boards. Its lowest digit is its own number, bit 6 stops the synthesizer. */
#define CONTROL_REGISTER 4U
#define CONTROL_REGISTER_MASK 0xFU
#define CONTROL_STOP 0x40U
#define REGISTER_DIGITS 8U

/* ------------------------------------------------------------------- steps */

/* A new frequency is set before the output is switched on, so nothing goes out on the old one. */
static bool is_needed(vtx_step_t step, const vtx_setup_t *setup)
{
    switch (step)
    {
    case VTX_STEP_SET_POWER:
    case VTX_STEP_READ_POWER:
        return setup->is_on && setup->power_level != VTX_POWER_UNCHANGED;
    case VTX_STEP_SET_FREQUENCY: /* also applies the power and the RF output */
        return setup->frequency_mhz != VTX_FREQUENCY_UNKNOWN;
    case VTX_STEP_CLEAR_SWITCHES:
        return !setup->is_on;
    case VTX_STEP_READ_LOCK:
        return setup->is_on;
    case VTX_STEP_READ_CHANNEL:
        return setup->frequency_mhz == VTX_FREQUENCY_UNKNOWN;
    default:
        return true;
    }
}

vtx_step_t vtx_dialogue_next_step(vtx_step_t step, const vtx_setup_t *setup)
{
    while (step != VTX_STEP_DONE && !is_needed(step, setup))
    {
        step++;
    }
    return step;
}

/* ---------------------------------------------------------------- commands */

static void append(vtx_command_t *command, const char *text)
{
    while (*text != '\0' && command->length < VTX_COMMAND_CAPACITY)
    {
        command->text[command->length++] = *text++;
    }
}

static void append_register(vtx_command_t *command, uint32_t value)
{
    char text[] = "0x00000000";

    for (unsigned i = 0; i < REGISTER_DIGITS; i++)
    {
        text[2U + REGISTER_DIGITS - 1U - i] = "0123456789ABCDEF"[value & 0xFU];
        value >>= 4;
    }
    append(command, text);
}

static void append_number(vtx_command_t *command, uint32_t number)
{
    char digits[11];
    char *start = &digits[sizeof(digits) - 1U];

    *start = '\0';
    do
    {
        *--start = (char)('0' + number % 10U);
        number /= 10U;
    } while (number != 0U);
    append(command, start);
}

static const char *synthesizer_output(const vtx_setup_t *setup)
{
    return setup->is_on ? SYNTHESIZER_ON : SYNTHESIZER_OFF;
}

/*
 * With only the output and the switches off, a screen nearby still shows the picture. Stopping
 * the synthesizer leaves nothing that could be received.
 */
static uint32_t synthesizer_control(const vtx_setup_t *setup, const vtx_facts_t *facts)
{
    return setup->is_on ? facts->synthesizer_control & ~CONTROL_STOP : facts->synthesizer_control | CONTROL_STOP;
}

/*
 * The VTX sets its transmit switches by itself, but only while its unit type is "vTX".
 * So the type is what keeps them off.
 */
static const char *unit_type(const vtx_setup_t *setup)
{
    return setup->is_on ? "vTX" : "OFF";
}

static char power_code(const vtx_setup_t *setup)
{
    return (char)('0' + setup->power_level - 1U);
}

vtx_command_t vtx_dialogue_command(vtx_step_t step, const vtx_setup_t *setup, const vtx_facts_t *facts)
{
    vtx_command_t command = {.length = 0};

    switch (step)
    {
    case VTX_STEP_SET_POWER:
        /* Entry 2 of the table covers 3900 to 6100 MHz. It applies with the next set_freq. */
        append(&command, "wr_pwr_lvl_tbl 2 3900 6100 ");
        append(&command, (const char[]){power_code(setup), '\0'});
        break;
    case VTX_STEP_READ_POWER:
        append(&command, "rd_pwr_lvl_tbl 2");
        break;
    case VTX_STEP_LEARN_SYNTHESIZER:
    case VTX_STEP_READ_SYNTHESIZER:
        append(&command, "rd_synth 4");
        break;
    case VTX_STEP_SET_SYNTHESIZER: /* like register 6, it applies with the next set_freq */
        append(&command, "wr_synth 4 ");
        append_register(&command, synthesizer_control(setup, facts));
        break;
    case VTX_STEP_SET_OUTPUT:
        append(&command, "wr_synth 6 ");
        append(&command, synthesizer_output(setup));
        break;
    case VTX_STEP_READ_OUTPUT:
        append(&command, "rd_synth 6");
        break;
    case VTX_STEP_SET_FREQUENCY:
        append(&command, "set_freq ");
        append_number(&command, setup->frequency_mhz);
        break;
    case VTX_STEP_SET_TYPE:
        append(&command, "wr_ut ");
        append(&command, unit_type(setup));
        break;
    case VTX_STEP_READ_TYPE:
        append(&command, "rd_ut");
        break;
    case VTX_STEP_CLEAR_SWITCHES:
        append(&command, "wr_gpio 0");
        break;
    case VTX_STEP_READ_LOCK:
        append(&command, "rd_ld");
        break;
    case VTX_STEP_READ_CHANNEL:
        append(&command, "rd_freq ");
        append_number(&command, facts->pins.channel);
        break;
    default:
        append(&command, "rd_gpio");
        break;
    }
    append(&command, "\r\n");
    return command;
}

bool vtx_dialogue_has_answer(vtx_step_t step)
{
    return step != VTX_STEP_SET_POWER;
}

/* ----------------------------------------------------------------- answers */

static bool is_text(const char *line, const char *text)
{
    return strcmp(line, text) == 0;
}

static bool starts_with(const char *line, const char *start)
{
    return strncmp(line, start, strlen(start)) == 0;
}

static bool parse_hex_digit(char character, uint32_t *digit)
{
    const char lower = (char)(character | 0x20);

    if (character >= '0' && character <= '9')
    {
        *digit = (uint32_t)(character - '0');
        return true;
    }
    *digit = (uint32_t)(lower - 'a') + 10U;
    return lower >= 'a' && lower <= 'f';
}

/* "0xDC30", up to the end of the line. */
static bool parse_hex(const char *line, uint32_t *value)
{
    if (!starts_with(line, "0x") || line[2] == '\0')
    {
        return false;
    }
    *value = 0;
    for (line += 2; *line != '\0'; line++)
    {
        uint32_t digit;

        if (!parse_hex_digit(*line, &digit))
        {
            return false;
        }
        *value = *value << 4 | digit;
    }
    return true;
}

/* "3900.000 6100.000 2", the last number is the level. */
static vtx_answer_t judge_power(const vtx_setup_t *setup, const char *line)
{
    const size_t length = strlen(line);

    if (!starts_with(line, "3900.") || line[length - 2U] != ' ')
    {
        return VTX_ANSWER_NONE;
    }
    return line[length - 1U] == power_code(setup) ? VTX_ANSWER_GOOD : VTX_ANSWER_BAD;
}

static vtx_answer_t judge_synthesizer(const vtx_setup_t *setup, const vtx_facts_t *facts, const char *line)
{
    uint32_t control;

    if (!vtx_dialogue_read_synthesizer(line, &control))
    {
        return VTX_ANSWER_NONE;
    }
    return control == synthesizer_control(setup, facts) ? VTX_ANSWER_GOOD : VTX_ANSWER_BAD;
}

static vtx_answer_t judge_output(const vtx_setup_t *setup, const char *line)
{
    if (is_text(line, synthesizer_output(setup)))
    {
        return VTX_ANSWER_GOOD;
    }
    return starts_with(line, "0x") ? VTX_ANSWER_BAD : VTX_ANSWER_NONE;
}

static vtx_answer_t judge_type(const vtx_setup_t *setup, const char *line)
{
    if (is_text(line, unit_type(setup)))
    {
        return VTX_ANSWER_GOOD;
    }
    return is_text(line, "vTX") || is_text(line, "OFF") ? VTX_ANSWER_BAD : VTX_ANSWER_NONE;
}

/* 1 and 2 both mean locked. */
static vtx_answer_t judge_lock(const char *line)
{
    if (is_text(line, "0"))
    {
        return VTX_ANSWER_NOT_YET;
    }
    return is_text(line, "1") || is_text(line, "2") ? VTX_ANSWER_GOOD : VTX_ANSWER_NONE;
}

static vtx_answer_t judge_pins(const vtx_setup_t *setup, const char *line)
{
    const uint32_t expected = setup->is_on ? TRANSMIT_SWITCHES : 0U;
    uint32_t pins;

    if (!parse_hex(line, &pins))
    {
        return VTX_ANSWER_NONE;
    }
    return (pins & TRANSMIT_SWITCHES) == expected ? VTX_ANSWER_GOOD : VTX_ANSWER_NOT_YET;
}

static vtx_answer_t judge_channel(const char *line)
{
    uint16_t frequency_mhz;

    return vtx_dialogue_read_channel(line, &frequency_mhz) ? VTX_ANSWER_GOOD : VTX_ANSWER_NONE;
}

static vtx_answer_t judge_acknowledgement(const char *line)
{
    if (is_text(line, "ACK"))
    {
        return VTX_ANSWER_GOOD;
    }
    return is_text(line, "NAK") ? VTX_ANSWER_BAD : VTX_ANSWER_NONE;
}

vtx_answer_t vtx_dialogue_judge(vtx_step_t step, const vtx_setup_t *setup, const vtx_facts_t *facts, const char *line)
{
    uint32_t control;

    switch (step)
    {
    case VTX_STEP_READ_POWER:
        return judge_power(setup, line);
    case VTX_STEP_LEARN_SYNTHESIZER:
        return vtx_dialogue_read_synthesizer(line, &control) ? VTX_ANSWER_GOOD : VTX_ANSWER_NONE;
    case VTX_STEP_READ_SYNTHESIZER:
        return judge_synthesizer(setup, facts, line);
    case VTX_STEP_READ_OUTPUT:
        return judge_output(setup, line);
    case VTX_STEP_READ_TYPE:
        return judge_type(setup, line);
    case VTX_STEP_READ_LOCK:
        return judge_lock(line);
    case VTX_STEP_READ_PINS:
        return judge_pins(setup, line);
    case VTX_STEP_READ_CHANNEL:
        return judge_channel(line);
    default:
        return judge_acknowledgement(line);
    }
}

bool vtx_dialogue_read_pins(const char *line, vtx_pins_t *pins)
{
    uint32_t value;

    if (!parse_hex(line, &value))
    {
        return false;
    }
    pins->is_transmitting = (value & TRANSMIT_SWITCHES) != 0U;
    pins->channel = (uint8_t)(value & CHANNEL_PINS);
    return true;
}

/* "0x2A280184" */
bool vtx_dialogue_read_synthesizer(const char *line, uint32_t *control)
{
    uint32_t value;

    if (strlen(line) != 2U + REGISTER_DIGITS || !parse_hex(line, &value) ||
        (value & CONTROL_REGISTER_MASK) != CONTROL_REGISTER)
    {
        return false;
    }
    *control = value;
    return true;
}

/* "5665.000000 1.234000", the frequency and the gain. Only the whole MHz count. */
bool vtx_dialogue_read_channel(const char *line, uint16_t *frequency_mhz)
{
    uint16_t number = 0;
    unsigned length = 0;

    while (length < 4U && line[length] >= '0' && line[length] <= '9')
    {
        number = (uint16_t)(number * 10U + (uint16_t)(line[length] - '0'));
        length++;
    }
    if (length != 4U || line[length] != '.' || strchr(line, ' ') == NULL)
    {
        return false;
    }
    *frequency_mhz = number;
    return true;
}

bool vtx_dialogue_is_greeting(const char *line)
{
    return strstr(line, "POST results") != NULL;
}
