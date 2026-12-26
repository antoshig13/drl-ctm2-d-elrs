#include "drivers/fc_uart.h"

#include "board/interrupt_priorities.h"
#include "drivers/clock.h"
#include "drivers/critical_section.h"
#include "drivers/pin.h"

/* Powers of two, so that free-running counters can index the buffers. */
#define TX_CAPACITY 256U
#define RX_CAPACITY 512U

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

typedef struct
{
    uint8_t bytes[RX_CAPACITY];
    volatile uint32_t written;
    volatile uint32_t read;
} rx_buffer_t;

static tx_buffer_t tx;
static rx_buffer_t rx;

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

/* The divider has a resolution of 1/32: clock / (16 * (SBR + BRFA / 32)). */
static void set_receiver_baud_rate(uint32_t baud_rate)
{
    const uint32_t divider_in_32nds = (CLOCK_CORE_HZ * 2U + baud_rate / 2U) / baud_rate;
    const uint32_t divider = divider_in_32nds / 32U;

    UART0->BDH = (uint8_t)UART_BDH_SBR(divider >> 8);
    UART0->BDL = (uint8_t)divider;
    UART0->C4 = (uint8_t)UART_C4_BRFA(divider_in_32nds % 32U);
}

/* The wire arrives at the TX pin of UART0. In single-wire mode the receiver listens there. */
static void open_receiver(const fc_uart_config_t *config)
{
    SIM->SCGC4 |= SIM_SCGC4_UART0_MASK;
    UART0->C2 = 0;
    set_receiver_baud_rate(config->baud_rate);
    UART0->C1 = UART_C1_LOOPS_MASK | UART_C1_RSRC_MASK;
    UART0->C3 = 0; /* TXDIR = 0: the pin is an input */
    fc_uart_set_receive_inversion(config->is_inverted);
    rx.read = rx.written;
    pin_set_function(PIN_FC_RX, FC_UART_FUNCTION);
    pin_enable_pull_up(PIN_FC_RX);
    UART0->C2 = UART_C2_TE_MASK | UART_C2_RE_MASK | UART_C2_RIE_MASK;
    NVIC_SetPriority(UART0_RX_TX_IRQn, IRQ_PRIORITY_SERIAL);
    NVIC_EnableIRQ(UART0_RX_TX_IRQn);
}

void fc_uart_set_receive_inversion(bool is_inverted)
{
    UART0->S2 = is_inverted ? UART_S2_RXINV_MASK : 0U;
}

bool fc_uart_read(uint8_t *byte)
{
    if (rx.read == rx.written)
    {
        return false;
    }
    *byte = rx.bytes[rx.read % RX_CAPACITY];
    rx.read++;
    return true;
}

void UART0_RX_TX_IRQHandler(void)
{
    const uint8_t status = UART0->S1; /* reading status and data clears all flags */
    const uint8_t byte = UART0->D;

    if ((status & UART_S1_RDRF_MASK) != 0U && rx.written - rx.read < RX_CAPACITY)
    {
        rx.bytes[rx.written % RX_CAPACITY] = byte;
        rx.written++;
    }
}

void fc_uart_open(const fc_uart_config_t *config)
{
    const critical_section_t lock = critical_section_enter(); /* the link writes from interrupts */

    open_transmitter(config);
    open_receiver(config);
    critical_section_leave(lock);
}
