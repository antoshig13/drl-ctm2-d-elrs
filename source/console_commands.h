/* Commands typed on the debug console. "help" lists them. */
#ifndef CONSOLE_COMMANDS_H
#define CONSOLE_COMMANDS_H

#include <stdbool.h>
#include <stdint.h>

/* Reads what was typed and reports finished VTX changes. Call about once per millisecond. */
void console_commands_poll(bool is_armed, uint32_t now_ms);

#endif
