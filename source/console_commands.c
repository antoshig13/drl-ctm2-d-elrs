#include "console_commands.h"

#include <string.h>

#include "config/user_config.h"
#include "drivers/console.h"
#include "ec/ec_link.h"
#include "ec/ec_settings.h"
#include "vtx/vtx_channels.h"
#include "vtx/vtx_control.h"

#define LINE_CAPACITY 40U
#define MAX_WORDS 9U

static struct
{
    char line[LINE_CAPACITY];
    uint8_t length;
    bool was_vtx_busy;
    bool was_ec_busy;
} input;

/* ----------------------------------------------------------------- answers */

static const char *vtx_result_text(vtx_result_t result)
{
    switch (result)
    {
    case VTX_RESULT_OK:
        return "ok";
    case VTX_RESULT_ARMED:
        return "refused, disarm first";
    case VTX_RESULT_OUT_OF_RANGE:
        return "refused, out of range";
    case VTX_RESULT_NO_ANSWER:
        return "the VTX does not answer";
    case VTX_RESULT_REFUSED:
        return "the VTX refused it";
    case VTX_RESULT_NO_FREQUENCY:
        return "choose a frequency first";
    case VTX_RESULT_POWER_CUT:
        return "refused, vtx on first";
    default:
        return "the VTX accepted it but did not confirm it";
    }
}

static const char *ec_result_text(ec_result_t result)
{
    switch (result)
    {
    case EC_RESULT_OK:
        return "the EC took it";
    case EC_RESULT_ARMED:
        return "refused, disarm first";
    case EC_RESULT_OUT_OF_RANGE:
        return "refused, out of range";
    case EC_RESULT_BUSY:
        return "still working on the last one";
    default:
        return "the EC does not answer";
    }
}

static void print_frequency(uint16_t frequency_mhz)
{
    const vtx_channel_name_t name = vtx_channel_name(frequency_mhz);

    if (frequency_mhz == VTX_FREQUENCY_UNKNOWN)
    {
        console_print("on an unknown channel");
        return;
    }
    console_print_number(frequency_mhz);
    console_print(" MHz ");
    console_print(name.text);
}

static void print_vtx_status(void)
{
    const vtx_status_t status = vtx_control_status();

    if (status.is_power_cut)
    {
        console_print("vtx: power cut\r\n");
        return;
    }
    console_print(status.setup.is_on ? "vtx: on, " : "vtx: off, ");
    print_frequency(status.frequency_mhz);
    if (status.setup.power_level != VTX_POWER_UNCHANGED)
    {
        console_print(", power ");
        console_print_number(status.setup.power_level);
    }
    console_print(status.is_confirmed ? ", confirmed" : ", not confirmed");
    console_print(status.is_transmitting ? ", output on" : ", output off or unknown");
    if (!status.is_answering)
    {
        console_print(", no answer");
    }
    console_print(status.is_busy ? ", working\r\n" : "\r\n");
}

static void print_bands(void)
{
    for (uint8_t i = 0; i < vtx_band_count(); i++)
    {
        const vtx_band_t *band = vtx_band_at(i);
        const char letter[] = {band->letter, ':', '\0'};

        console_print(letter);
        for (unsigned channel = 0; channel < VTX_CHANNELS_PER_BAND; channel++)
        {
            console_print(" ");
            console_print_number(band->frequencies_mhz[channel]);
        }
        console_print("\r\n");
    }
}

static void print_ec_status(uint32_t now_ms)
{
    ec_telemetry_t telemetry;

    if (!ec_link_is_heard(now_ms))
    {
        console_print("ec: silent. It only sends while the radio is connected\r\n");
        return;
    }
    ec_link_last_telemetry(&telemetry);
    console_print("ec: battery ");
    console_print_number(telemetry.battery_decivolts);
    console_print(" x 0.1 V, roll ");
    console_print_number(telemetry.roll_decidegrees / 10);
    console_print(", pitch ");
    console_print_number(telemetry.pitch_decidegrees / 10);
    console_print(", yaw ");
    console_print_number(telemetry.yaw_degrees);
    console_print(", altitude ");
    console_print_number(telemetry.altitude_m);
    console_print(" m, ");
    console_print_number(telemetry.temperature_c);
    console_print(" C\r\n");
}

static void print_help(void)
{
    console_print("vtx              show the state\r\n"
                  "vtx list         channels in MHz, 1 to 8\r\n"
                  "vtx R1           choose a channel\r\n"
                  "vtx 5800         choose a frequency in MHz\r\n"
                  "vtx power 3      1 is the lowest\r\n"
                  "vtx on, vtx off\r\n"
                  "vtx cut          cuts its power, until vtx on\r\n"
                  "led next         next color\r\n"
                  "led color 3\r\n"
                  "led look 1 255 0 0 0 0 255    pattern, RGB of the arms, RGB of the body\r\n"
                  "led speed 3 100   color, frames per second\r\n"
                  "led off\r\n"
                  "pilot on, pilot off      restarts the EC\r\n"
                  "ec               values from the EC\r\n");
}

/* ---------------------------------------------------------------- commands */

static bool parse_number(const char *text, uint32_t *number)
{
    *number = 0;
    if (*text == '\0' || strlen(text) > 5U)
    {
        return false;
    }
    for (; *text != '\0'; text++)
    {
        if (*text < '0' || *text > '9')
        {
            return false;
        }
        *number = *number * 10U + (uint32_t)(*text - '0');
    }
    return true;
}

static bool parse_change(char *const words[MAX_WORDS], unsigned count, vtx_change_t *change)
{
    uint32_t number;

    memset(change, 0, sizeof(*change));
    if (count > 3U)
    {
        return false;
    }
    if (count == 3U)
    {
        change->has_power = strcmp(words[1], "power") == 0 && parse_number(words[2], &number) && number <= UINT8_MAX;
        change->values.power_level = change->has_power ? (uint8_t)number : 0U;
        return change->has_power;
    }
    if (strcmp(words[1], "on") == 0 || strcmp(words[1], "off") == 0)
    {
        change->has_on = true;
        change->values.is_on = strcmp(words[1], "on") == 0;
        return true;
    }
    if (strcmp(words[1], "cut") == 0)
    {
        change->cuts_power = true;
        return true;
    }
    if (parse_number(words[1], &number))
    {
        change->has_frequency = number <= UINT16_MAX;
        change->values.frequency_mhz = (uint16_t)number;
        return change->has_frequency;
    }
    change->has_frequency = vtx_channel_frequency(words[1], &change->values.frequency_mhz);
    return change->has_frequency;
}

static void run_vtx_command(char *const words[MAX_WORDS], unsigned count, bool is_armed)
{
    vtx_change_t change;

    if (count == 1U)
    {
        print_vtx_status();
    }
    else if (strcmp(words[1], "list") == 0)
    {
        print_bands();
    }
    else if (!parse_change(words, count, &change))
    {
        print_help();
    }
    else
    {
        const vtx_result_t result = vtx_control_request(&change, is_armed);

        console_print(result == VTX_RESULT_OK ? "working" : vtx_result_text(result));
        console_print("\r\n");
    }
}

static bool parse_bytes(char *const *words, unsigned count, uint8_t *bytes)
{
    uint32_t number;

    for (unsigned i = 0; i < count; i++)
    {
        if (!parse_number(words[i], &number) || number > UINT8_MAX)
        {
            return false;
        }
        bytes[i] = (uint8_t)number;
    }
    return true;
}

/* False when the line is not a command. */
static bool parse_led_command(char *const words[MAX_WORDS], unsigned count, ec_setting_t *setting,
                              uint8_t values[EC_SETTING_MAX_VALUES])
{
    if (count == 2U && strcmp(words[1], "next") == 0)
    {
        *setting = EC_SETTING_NEXT_COLOR;
        return true;
    }
    if (count == 2U && strcmp(words[1], "off") == 0)
    {
        *setting = EC_SETTING_LOOK;
        values[0] = 1; /* a pattern, all colors stay black */
        return true;
    }
    if (count == 3U && strcmp(words[1], "color") == 0)
    {
        *setting = EC_SETTING_COLOR;
        return parse_bytes(&words[2], 1, values);
    }
    if (count == 9U && strcmp(words[1], "look") == 0)
    {
        *setting = EC_SETTING_LOOK;
        return parse_bytes(&words[2], EC_SETTING_MAX_VALUES, values);
    }
    *setting = EC_SETTING_PARAMETERS;
    values[1] = EC_LED_STATE_COLORS;
    values[2] = UINT8_MAX; /* the brightness, only for GIFs */
    return count == 4U && strcmp(words[1], "speed") == 0 && parse_bytes(&words[2], 1, &values[0]) &&
           parse_bytes(&words[3], 1, &values[3]);
}

static bool parse_pilot_command(char *const words[MAX_WORDS], unsigned count, ec_setting_t *setting,
                                uint8_t values[EC_SETTING_MAX_VALUES])
{
    *setting = EC_SETTING_PILOT_MODE;
    values[0] = count == 2U && strcmp(words[1], "on") == 0;
    return values[0] != 0U || (count == 2U && strcmp(words[1], "off") == 0);
}

static void change_ec_setting(ec_setting_t setting, const uint8_t *values, bool is_armed, uint32_t now_ms)
{
    const ec_result_t result = ec_settings_request(setting, values, is_armed, now_ms);

    console_print(result == EC_RESULT_OK ? "working" : ec_result_text(result));
    console_print("\r\n");
}

static unsigned split_words(char *line, char *words[MAX_WORDS])
{
    unsigned count = 0;
    bool is_in_word = false;

    for (; *line != '\0'; line++)
    {
        if (*line == ' ')
        {
            *line = '\0';
            is_in_word = false;
        }
        else if (!is_in_word)
        {
            if (count == MAX_WORDS)
            {
                break;
            }
            words[count++] = line;
            is_in_word = true;
        }
    }
    return count;
}

static void run_line(char *line, bool is_armed, uint32_t now_ms)
{
    char *words[MAX_WORDS] = {NULL};
    const unsigned count = split_words(line, words);
    ec_setting_t setting;
    uint8_t values[EC_SETTING_MAX_VALUES] = {0};

    if (count == 0U)
    {
        return;
    }
    if (strcmp(words[0], "vtx") == 0)
    {
        run_vtx_command(words, count, is_armed);
    }
    else if (strcmp(words[0], "ec") == 0)
    {
        print_ec_status(now_ms);
    }
    else if ((strcmp(words[0], "led") == 0 && parse_led_command(words, count, &setting, values)) ||
             (strcmp(words[0], "pilot") == 0 && parse_pilot_command(words, count, &setting, values)))
    {
        change_ec_setting(setting, values, is_armed, now_ms);
    }
    else
    {
        print_help();
    }
}

static void read_input(bool is_armed, uint32_t now_ms)
{
    char character;

    while (console_read(&character))
    {
        if (character == '\r' || character == '\n')
        {
            console_print("\r\n");
            input.line[input.length] = '\0';
            input.length = 0;
            run_line(input.line, is_armed, now_ms);
        }
        else if ((character == '\b' || character == 0x7F) && input.length > 0U)
        {
            input.length--;
            console_print("\b \b");
        }
        else if (character >= ' ' && character < 0x7F && input.length < LINE_CAPACITY - 1U)
        {
            const char echo[] = {character, '\0'};

            input.line[input.length++] = character;
            console_print(echo);
        }
    }
}

static void print_end_of_vtx_change(void)
{
    const vtx_status_t status = vtx_control_status();

    if (input.was_vtx_busy && !status.is_busy)
    {
        if (status.result != VTX_RESULT_OK)
        {
            console_print("vtx: ");
            console_print(vtx_result_text(status.result));
            console_print("\r\n");
        }
        print_vtx_status();
    }
    input.was_vtx_busy = status.is_busy;
}

static void print_end_of_ec_change(void)
{
    const bool is_busy = ec_settings_is_busy();

    if (input.was_ec_busy && !is_busy)
    {
        console_print("ec: ");
        console_print(ec_result_text(ec_settings_result()));
        console_print("\r\n");
    }
    input.was_ec_busy = is_busy;
}

/* -------------------------------------------------------- public functions */

void console_commands_poll(bool is_armed, uint32_t now_ms)
{
    print_end_of_vtx_change();
    print_end_of_ec_change();
    read_input(is_armed, now_ms);
}
