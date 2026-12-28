#include "fakes/fake_vtx.h"

#include <stdio.h>
#include <string.h>

#include "fakes/fake_uart_port.h"
#include "vtx/vtx_control.h"

#define LOCK_CHECK_PERIOD_MS 1000U
#define SWITCHES 0xC000U
#define SYNTHESIZER_REGISTER 0x35000076U
#define CONTROL_REGISTER 0x2A270184U
#define CONTROL_STOP 0x40U

fake_vtx_t fake_vtx;

static char line[128];
static size_t line_length;
static uint32_t last_check_ms;

static void answer(const char *text)
{
    if (fake_vtx.answers_to_lose > 0)
    {
        fake_vtx.answers_to_lose--;
        return;
    }
    fake_uart_receive(UART_PORT_2, text, strlen(text));
}

/* On the real drone neither the switches nor the output of the synthesizer were enough to lose the picture. */
static void set_output(bool is_on)
{
    const bool is_running = (fake_vtx.active_control & CONTROL_STOP) == 0U;

    fake_vtx.is_transmitting = is_on;
    fake_vtx.transmitting_mhz = is_running ? fake_vtx.frequency_mhz : 0U;
}

static bool is_output_allowed(void)
{
    return strcmp(fake_vtx.unit_type, "vTX") == 0;
}

void fake_vtx_power_on(void)
{
    const char text[] = "Frequency Agile RF Board\r\n\r\nPOST results: 0x0000\r\n";

    fake_vtx = (fake_vtx_t){.is_connected = true, .frequency_mhz = FAKE_VTX_PIN_FREQUENCY, .stored_power_code = 2,
                            .active_power_code = 2, .unit_type = "vTX",
                            .stored_synthesizer = SYNTHESIZER_REGISTER,
                            .active_synthesizer = SYNTHESIZER_REGISTER,
                            .stored_control = CONTROL_REGISTER, .active_control = CONTROL_REGISTER};
    line_length = 0;
    set_output(true);
    answer(text);
}

static void tune(unsigned frequency_mhz)
{
    fake_vtx.tune_count++;
    set_output(false);
    if (!fake_vtx.refuses_frequencies)
    {
        fake_vtx.frequency_mhz = frequency_mhz;
        fake_vtx.active_power_code = fake_vtx.stored_power_code;
        fake_vtx.active_synthesizer = fake_vtx.stored_synthesizer;
        fake_vtx.active_control = fake_vtx.stored_control;
    }
    set_output(is_output_allowed());
    answer(fake_vtx.refuses_frequencies ? "NAK\n" : "ACK\n");
}

static void run_command(void)
{
    char text[64];
    unsigned a;
    unsigned b;
    unsigned c;
    unsigned d;

    fake_vtx.command_count++;
    if (sscanf(line, "set_freq %u", &a) == 1)
    {
        tune(a);
    }
    else if (sscanf(line, "wr_pwr_lvl_tbl %u %u %u %u", &a, &b, &c, &d) == 4)
    {
        const bool is_expected = a == 2U && b == 3900U && c == 6100U && d <= 3U;

        fake_vtx.stored_power_code = is_expected ? d : 99U; /* the only command without an answer */
    }
    else if (strcmp(line, "rd_pwr_lvl_tbl 2") == 0)
    {
        snprintf(text, sizeof(text), "3900.000 6100.000 %u\n", fake_vtx.stored_power_code);
        answer(text);
    }
    else if (sscanf(line, "wr_synth 6 %x", &a) == 1)
    {
        fake_vtx.stored_synthesizer = a;
        answer("ACK\n");
    }
    else if (sscanf(line, "wr_synth 4 %x", &a) == 1)
    {
        fake_vtx.stored_control = a;
        answer("ACK\n");
    }
    else if (strcmp(line, "rd_synth 4") == 0)
    {
        snprintf(text, sizeof(text), "0x%08X\n", fake_vtx.stored_control);
        answer(text);
    }
    else if (strcmp(line, "rd_synth 6") == 0)
    {
        snprintf(text, sizeof(text), "0x%08X\n", fake_vtx.stored_synthesizer);
        answer(text);
    }
    else if (sscanf(line, "rd_freq %u", &a) == 1)
    {
        snprintf(text, sizeof(text), "%u.000000 1.234000\n", a == FAKE_VTX_PIN_CHANNEL ? FAKE_VTX_PIN_FREQUENCY : 3910U);
        answer(text);
    }
    else if (sscanf(line, "wr_ut %3s", fake_vtx.unit_type) == 1)
    {
        answer("ACK\n");
    }
    else if (strcmp(line, "rd_ut") == 0)
    {
        snprintf(text, sizeof(text), "%s\n", fake_vtx.unit_type);
        answer(text);
    }
    else if (sscanf(line, "wr_gpio %x", &a) == 1)
    {
        set_output((a & SWITCHES) != 0U);
        answer("ACK\n");
    }
    else if (strcmp(line, "rd_gpio") == 0)
    {
        snprintf(text, sizeof(text), "0x%04X\n", 0x1C30U | FAKE_VTX_PIN_CHANNEL | (fake_vtx.is_transmitting ? SWITCHES : 0U));
        answer(text);
    }
    else if (strcmp(line, "rd_ld") == 0)
    {
        answer(fake_vtx.never_locks || (fake_vtx.active_control & CONTROL_STOP) != 0U ? "0\n" : "2\n");
    }
    else
    {
        answer("\r\nUnknown command.\r\n");
    }
}

/* For the tests in Python: what the receiver does with the VTX's off line. */
bool is_vtx_power_cut(void)
{
    return vtx_control_status().is_power_cut;
}

void fake_vtx_run(uint32_t now_ms)
{
    uint8_t byte;

    while (fake_uart_take_sent(UART_PORT_2, &byte, 1) == 1U)
    {
        if (!fake_vtx.is_connected)
        {
            continue;
        }
        if (byte != '\r' && byte != '\n')
        {
            line[line_length++ % sizeof(line)] = (char)byte;
        }
        else if (line_length > 0U)
        {
            line[line_length % sizeof(line)] = '\0';
            line_length = 0;
            run_command();
        }
    }
    if (now_ms - last_check_ms >= LOCK_CHECK_PERIOD_MS)
    {
        last_check_ms = now_ms;
        if (fake_vtx.never_locks || (fake_vtx.active_control & CONTROL_STOP) != 0U)
        {
            set_output(false);
        }
        else if (is_output_allowed())
        {
            set_output(true);
        }
    }
}
