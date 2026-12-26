#include "drivers/fc_uart.h"

#include "board/interrupt_priorities.h"
#include "drivers/clock.h"
#include "drivers/critical_section.h"
#include "drivers/pin.h"
#include "drivers/uart_port.h"

/* A power of two, so that free-running counters can index the buffer. */
#define TX_CAPACITY 256U

#define LPUART_CLOCK_SOURCE_FLL 1U
#define LPUART_MIN_OVERSAMPLING 4U
#define LPUART_MAX_OVERSAMPLING 32U

/* One side writes, the other reads; each counter has a single writer. */
typedef struct
{
    uint8_t bytes[TX_CAPACITY];
    volatile uint32_t written;
    volatile uint32_t read;
} tx_buffer_t;

static tx_buffer_t tx;

/* ---------------------------------------------------- transmitter: LPUART0 */

typedef struct
{
    uint32_t oversampling;
    uint32_t divider;
} lpuart_baud_t;

static uint32_t absolute_difference(uint32_t a, uint32_t b)
{
    return a > b ? a - b : b - a;
}

static lpuart_baud_t find_best_baud_setting(uint32_t baud_rate)
{
    lpuart_baud_t best = {LPUART_MAX_OVERSAMPLING, 1};
    uint32_t smallest_error = UINT32_MAX;

    for (uint32_t oversampling = LPUART_MIN_OVERSAMPLING; oversampling <= LPUART_MAX_OVERSAMPLING; oversampling++)
    {
        const uint32_t samples_per_second = baud_rate * oversampling;
        const uint32_t divider = (CLOCK_CORE_HZ + samples_per_second / 2U) / samples_per_second;

        if (divider == 0U)
        {
            continue;
        }
        const uint32_t error = absolute_difference(CLOCK_CORE_HZ / (oversampling * divider), baud_rate);
        if (error <= smallest_error)
        {
            smallest_error = error;
            best = (lpuart_baud_t){oversampling, divider};
        }
    }
    return best;
}

static void open_transmitter(const fc_uart_config_t *config)
{
    const lpuart_baud_t baud = find_best_baud_setting(config->baud_rate);
    const bool is_pin_inverted = config->is_inverted != (FC_TX_HAS_INVERTER != 0);
    uint32_t control = LPUART_CTRL_TE_MASK;

    if (is_pin_inverted)
    {
        control |= LPUART_CTRL_TXINV_MASK;
    }
    if (config->format == FC_UART_8E2)
    {
        control |= LPUART_CTRL_M_MASK | LPUART_CTRL_PE_MASK; /* 9 bits including even parity */
    }

    SIM->SOPT2 = (SIM->SOPT2 & ~(SIM_SOPT2_LPUARTSRC_MASK | SIM_SOPT2_PLLFLLSEL_MASK)) |
                 SIM_SOPT2_LPUARTSRC(LPUART_CLOCK_SOURCE_FLL);
    SIM->SCGC6 |= SIM_SCGC6_LPUART0_MASK;
    LPUART0->CTRL = 0;
    tx.read = tx.written;
    LPUART0->BAUD = LPUART_BAUD_OSR(baud.oversampling - 1U) | LPUART_BAUD_SBR(baud.divider) |
                    LPUART_BAUD_BOTHEDGE(baud.oversampling < 8U ? 1U : 0U) |
                    LPUART_BAUD_SBNS(config->format == FC_UART_8E2 ? 1U : 0U);
    LPUART0->CTRL = control;
    pin_set_function(PIN_FC_TX, FC_UART_FUNCTION);
    NVIC_SetPriority(LPUART0_IRQn, IRQ_PRIORITY_SERIAL);
    NVIC_EnableIRQ(LPUART0_IRQn);
}

/* The transmit interrupt changes the same register, so keep it out. */
static void start_transmitting(void)
{
    const uint32_t interrupts = __get_PRIMASK();

    __disable_irq();
    LPUART0->CTRL |= LPUART_CTRL_TIE_MASK;
    __set_PRIMASK(interrupts);
}

bool fc_uart_write(const uint8_t *data, uint8_t length)
{
    const critical_section_t lock = critical_section_enter();
    const bool has_room = TX_CAPACITY - (tx.written - tx.read) >= length;

    if (has_room)
    {
        for (uint8_t i = 0; i < length; i++)
        {
            tx.bytes[(tx.written + i) % TX_CAPACITY] = data[i];
        }
        tx.written += length;
        start_transmitting();
    }
    critical_section_leave(lock);
    return has_room;
}

void LPUART0_IRQHandler(void)
{
    if ((LPUART0->STAT & LPUART_STAT_TDRE_MASK) == 0U)
    {
        return;
    }
    if (tx.read == tx.written)
    {
        LPUART0->CTRL &= ~LPUART_CTRL_TIE_MASK;
        return;
    }
    LPUART0->DATA = tx.bytes[tx.read % TX_CAPACITY];
    tx.read++;
}

/* --------------------------------------------------------- receiver: UART0 */

void fc_uart_listen(const fc_uart_config_t *config)
{
    uart_port_open(UART_PORT_0, &(uart_port_config_t){
                                    .baud_rate = config->baud_rate,
                                    .wiring = UART_PORT_LISTEN_ON_TX_PIN,
                                    .is_receive_inverted = config->is_inverted,
                                });
}

void fc_uart_set_receive_inversion(bool is_inverted)
{
    uart_port_set_receive_inversion(UART_PORT_0, is_inverted);
}

bool fc_uart_read(uint8_t *byte)
{
    return uart_port_read(UART_PORT_0, byte);
}

void fc_uart_open(const fc_uart_config_t *config)
{
    const critical_section_t lock = critical_section_enter(); /* the link writes from interrupts */

    open_transmitter(config);
    critical_section_leave(lock);
}
