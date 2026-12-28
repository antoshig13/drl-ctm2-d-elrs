/*
 * The serial port to the flight controller. LPUART0 transmits, UART0 receives,
 * because the board connects the two directions to different UARTs.
 */
#ifndef DRIVERS_FC_UART_H
#define DRIVERS_FC_UART_H

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    FC_UART_8N1,
    FC_UART_8E2,
} fc_uart_format_t;

typedef struct
{
    uint32_t baud_rate;
    fc_uart_format_t format;
    bool is_inverted; /* signal polarity at the flight controller */
} fc_uart_config_t;

/* Opens the direction to the flight controller. */
void fc_uart_open(const fc_uart_config_t *config);

/* Opens the other direction as well. UART0 is free for the EC without it. */
void fc_uart_listen(const fc_uart_config_t *config);

/*
 * Queues all bytes or, when there is no room, none. May be called from the main
 * loop and from link interrupts.
 */
bool fc_uart_write(const uint8_t *data, uint8_t length);

/* False when nothing has been received. */
bool fc_uart_read(uint8_t *byte);

void fc_uart_set_receive_inversion(bool is_inverted);

#endif
