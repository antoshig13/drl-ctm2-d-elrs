/* Both ends of the serial ports: tests read what was sent and put in what arrives. */
#ifndef TESTS_FAKE_UART_PORT_H
#define TESTS_FAKE_UART_PORT_H

#include "drivers/uart_port.h"

void fake_uart_reset(void);
bool fake_uart_is_open(uart_port_id_t id);
uint32_t fake_uart_baud_rate(uart_port_id_t id);

/* What the firmware sent. Returns the number of bytes, at most the capacity, and forgets them. */
size_t fake_uart_take_sent(uart_port_id_t id, uint8_t *data, size_t capacity);

void fake_uart_receive(uart_port_id_t id, const void *data, size_t length);

#endif
