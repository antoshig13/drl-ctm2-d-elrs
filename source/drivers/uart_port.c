#include "drivers/uart_port.h"

#include "board/interrupt_priorities.h"
#include "drivers/clock.h"
#include "drivers/pin.h"

/* Powers of two, so that free-running counters can index the buffers. */
#define TX_CAPACITY 256U
#define RX_CAPACITY 512U

#define RECEIVE_FLAGS (UART_S1_RDRF_MASK | UART_S1_OR_MASK | UART_S1_NF_MASK | UART_S1_FE_MASK | UART_S1_PF_MASK)

/* One side writes, the other reads; each counter has a single writer. */
typedef struct
{
    uint8_t tx[TX_CAPACITY];
    volatile uint32_t tx_written;
    volatile uint32_t tx_read;
    uint8_t rx[RX_CAPACITY];
    volatile uint32_t rx_written;
    volatile uint32_t rx_read;
} buffers_t;

static buffers_t buffers[UART_PORT_COUNT];

static UART_Type *uart_of(uart_port_id_t id)
{
    return id == UART_PORT_0 ? UART0 : UART2;
}

/* Keeps every interrupt out, because the port's own one changes the same register. */
static uint32_t lock(void)
{
    const uint32_t interrupts = __get_PRIMASK();

    __disable_irq();
    return interrupts;
}

static void unlock(uint32_t interrupts)
{
    __set_PRIMASK(interrupts);
}

/* The original firmware raises this pin while the EC port transmits. */
static void show_transmitting(uart_port_id_t id, bool is_transmitting)
{
    if (id == UART_PORT_0)
    {
        pin_write(PIN_EC_TX_ACTIVE, is_transmitting);
    }
}

/* ---------------------------------------------------------------- opening */

static void enable_clock(uart_port_id_t id)
{
    SIM->SCGC4 |= id == UART_PORT_0 ? SIM_SCGC4_UART0_MASK : SIM_SCGC4_UART2_MASK;
}

/* UART0 runs from the core clock, UART2 from the bus clock. The divider has a resolution of 1/32. */
static void set_baud_rate(uart_port_id_t id, uint32_t baud_rate)
{
    UART_Type *uart = uart_of(id);
    const uint32_t clock_hz = id == UART_PORT_0 ? CLOCK_CORE_HZ : CLOCK_BUS_HZ;
    const uint32_t divider_in_32nds = (clock_hz * 2U + baud_rate / 2U) / baud_rate;
    const uint32_t divider = divider_in_32nds / 32U;

    uart->BDH = (uint8_t)UART_BDH_SBR(divider >> 8);
    uart->BDL = (uint8_t)divider;
    uart->C4 = (uint8_t)UART_C4_BRFA(divider_in_32nds % 32U);
}

static void connect_pins(uart_port_id_t id, uart_port_wiring_t wiring)
{
    if (id == UART_PORT_2)
    {
        pin_set_function(PIN_VTX_TX, VTX_UART_FUNCTION);
        pin_set_function(PIN_VTX_RX, VTX_UART_FUNCTION);
        pin_enable_pull_up(PIN_VTX_RX);
    }
    else if (wiring == UART_PORT_LISTEN_ON_TX_PIN)
    {
        pin_make_input(PIN_EC_RX);
        pin_make_input(PIN_EC_TX_ACTIVE);
        pin_set_function(PIN_FC_RX, FC_UART_FUNCTION);
        pin_enable_pull_up(PIN_FC_RX);
    }
    else
    {
        pin_make_output(PIN_EC_TX_ACTIVE, false);
        pin_set_function(PIN_EC_TX, EC_UART_FUNCTION);
        pin_set_function(PIN_EC_RX, EC_UART_FUNCTION);
        pin_enable_pull_up(PIN_EC_RX);
    }
}

void uart_port_open(uart_port_id_t id, const uart_port_config_t *config)
{
    UART_Type *uart = uart_of(id);
    buffers_t *buffer = &buffers[id];
    const IRQn_Type irq = id == UART_PORT_0 ? UART0_RX_TX_IRQn : UART2_RX_TX_IRQn;
    const uint32_t interrupts = lock();

    enable_clock(id);
    uart->C2 = 0;
    set_baud_rate(id, config->baud_rate);
    /* In single-wire mode the receiver listens on the TX pin. TXDIR = 0: that pin is an input. */
    uart->C1 = config->wiring == UART_PORT_LISTEN_ON_TX_PIN ? UART_C1_LOOPS_MASK | UART_C1_RSRC_MASK : 0U;
    uart->C3 = 0;
    uart_port_set_receive_inversion(id, config->is_receive_inverted);
    buffer->rx_read = buffer->rx_written;
    buffer->tx_read = buffer->tx_written;
    /* The transmitter first: its idle level has to be there when the pin is connected. */
    uart->C2 = UART_C2_TE_MASK | UART_C2_RE_MASK | UART_C2_RIE_MASK;
    connect_pins(id, config->wiring);
    unlock(interrupts);
    NVIC_SetPriority(irq, IRQ_PRIORITY_SERIAL);
    NVIC_EnableIRQ(irq);
}

void uart_port_set_receive_inversion(uart_port_id_t id, bool is_inverted)
{
    uart_of(id)->S2 = is_inverted ? UART_S2_RXINV_MASK : 0U;
}

/* ------------------------------------------------------- reading and writing */

bool uart_port_write(uart_port_id_t id, const uint8_t *data, size_t length)
{
    buffers_t *buffer = &buffers[id];

    if (TX_CAPACITY - (buffer->tx_written - buffer->tx_read) < length)
    {
        return false;
    }
    for (size_t i = 0; i < length; i++)
    {
        buffer->tx[(buffer->tx_written + i) % TX_CAPACITY] = data[i];
    }

    const uint32_t interrupts = lock();
    buffer->tx_written += length;
    show_transmitting(id, true);
    uart_of(id)->C2 |= UART_C2_TIE_MASK;
    unlock(interrupts);
    return true;
}

bool uart_port_read(uart_port_id_t id, uint8_t *byte)
{
    buffers_t *buffer = &buffers[id];

    if (buffer->rx_read == buffer->rx_written)
    {
        return false;
    }
    *byte = buffer->rx[buffer->rx_read % RX_CAPACITY];
    buffer->rx_read++;
    return true;
}

/* -------------------------------------------------------------- interrupts */

static void receive(uart_port_id_t id, uint8_t status)
{
    buffers_t *buffer = &buffers[id];

    if ((status & RECEIVE_FLAGS) == 0U)
    {
        return;
    }

    const uint8_t byte = uart_of(id)->D; /* reading status and data clears the flags */
    if ((status & UART_S1_RDRF_MASK) != 0U && buffer->rx_written - buffer->rx_read < RX_CAPACITY)
    {
        buffer->rx[buffer->rx_written % RX_CAPACITY] = byte;
        buffer->rx_written++;
    }
}

static void transmit(uart_port_id_t id, uint8_t status)
{
    UART_Type *uart = uart_of(id);
    buffers_t *buffer = &buffers[id];
    const uint8_t control = uart->C2;

    if ((control & UART_C2_TIE_MASK) != 0U)
    {
        if ((status & UART_S1_TDRE_MASK) == 0U)
        {
            return;
        }
        if (buffer->tx_read != buffer->tx_written)
        {
            uart->D = buffer->tx[buffer->tx_read % TX_CAPACITY];
            buffer->tx_read++;
        }
        else /* the last byte is still on its way */
        {
            uart->C2 = (uint8_t)((control & ~UART_C2_TIE_MASK) | UART_C2_TCIE_MASK);
        }
    }
    else if ((control & UART_C2_TCIE_MASK) != 0U && (status & UART_S1_TC_MASK) != 0U)
    {
        uart->C2 = (uint8_t)(control & ~UART_C2_TCIE_MASK);
        show_transmitting(id, false);
    }
}

static void handle_interrupt(uart_port_id_t id)
{
    const uint8_t status = uart_of(id)->S1;

    receive(id, status);
    transmit(id, status);
}

void UART0_RX_TX_IRQHandler(void)
{
    handle_interrupt(UART_PORT_0);
}

void UART2_RX_TX_IRQHandler(void)
{
    handle_interrupt(UART_PORT_2);
}
