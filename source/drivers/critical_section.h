/*
 * Keeps the radio and hop timer interrupts out while shared link state is used.
 * Serial port and time interrupts keep running. Sections may be nested.
 */
#ifndef DRIVERS_CRITICAL_SECTION_H
#define DRIVERS_CRITICAL_SECTION_H

#include <stdint.h>

typedef uint32_t critical_section_t;

critical_section_t critical_section_enter(void);
void critical_section_leave(critical_section_t previous);

#endif
