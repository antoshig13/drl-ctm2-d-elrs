/* Text for debugging and commands on UART1, 115200 baud 8N1. Only for the main loop. */
#ifndef DRIVERS_CONSOLE_H
#define DRIVERS_CONSOLE_H

#include <stdbool.h>
#include <stdint.h>

void console_init(void);

/* Never waits: text that does not fit into the buffer is dropped. */
void console_print(const char *text);
void console_print_number(int32_t number);

/* False when nothing has been typed. */
bool console_read(char *character);

/* Sends buffered text. Call often. */
void console_poll(void);

#endif
