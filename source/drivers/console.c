#include "drivers/console.h"

#include "drivers/clock.h"
#include "drivers/pin.h"

#define BAUD_RATE 115200U
#define CAPACITY 512U

static struct
{
    char text[CAPACITY];
    uint32_t written;
    uint32_t sent;
} output;

void console_init(void)
{
    const uint32_t divider_in_32nds = CLOCK_CORE_HZ * 2U / BAUD_RATE;

    SIM->SCGC4 |= SIM_SCGC4_UART1_MASK;
    UART1->C2 = 0;
    UART1->BDH = (uint8_t)UART_BDH_SBR(divider_in_32nds / 32U >> 8);
    UART1->BDL = (uint8_t)(divider_in_32nds / 32U);
    UART1->C4 = (uint8_t)UART_C4_BRFA(divider_in_32nds % 32U);
    pin_set_function(PIN_CONSOLE_TX, CONSOLE_UART_FUNCTION);
    UART1->C2 = UART_C2_TE_MASK;
}

void console_print(const char *text)
{
    for (; *text != '\0' && output.written - output.sent < CAPACITY; text++)
    {
        output.text[output.written % CAPACITY] = *text;
        output.written++;
    }
}

void console_print_number(int32_t number)
{
    char digits[12];
    char *start = &digits[sizeof(digits) - 1U];
    uint32_t magnitude = number < 0 ? 0U - (uint32_t)number : (uint32_t)number;

    *start = '\0';
    do
    {
        *--start = (char)('0' + magnitude % 10U);
        magnitude /= 10U;
    } while (magnitude != 0U);
    if (number < 0)
    {
        *--start = '-';
    }
    console_print(start);
}

void console_poll(void)
{
    while (output.sent != output.written && (UART1->S1 & UART_S1_TDRE_MASK) != 0U)
    {
        UART1->D = (uint8_t)output.text[output.sent % CAPACITY];
        output.sent++;
    }
}
