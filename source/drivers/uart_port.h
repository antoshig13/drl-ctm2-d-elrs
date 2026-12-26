/*
 * Buffered serial ports on the UART peripherals, 8N1. Interrupts move the bytes,
 * so neither side ever waits. Only for the main loop.
 *
 * UART0 has two uses, one at a time: two wires to the EC, or listening to the
 * flight controller on its TX pin.
 */
#ifndef DRIVERS_UART_PORT_H
#define DRIVERS_UART_PORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum
{
    UART_PORT_0,
    UART_PORT_2,
    UART_PORT_COUNT,
} uart_port_id_t;

typedef enum
{
    UART_PORT_TWO_WIRES,
    UART_PORT_LISTEN_ON_TX_PIN,
} uart_port_wiring_t;

typedef struct
{
    uint32_t baud_rate;
    uart_port_wiring_t wiring;
    bool is_receive_inverted;
} uart_port_config_t;

/* Opening an open port discards what is in its buffers. */
void uart_port_open(uart_port_id_t id, const uart_port_config_t *config);

/* Queues all bytes or, when there is no room, none. */
bool uart_port_write(uart_port_id_t id, const uint8_t *data, size_t length);

/* False when nothing has been received. */
bool uart_port_read(uart_port_id_t id, uint8_t *byte);

void uart_port_set_receive_inversion(uart_port_id_t id, bool is_inverted);

#endif
