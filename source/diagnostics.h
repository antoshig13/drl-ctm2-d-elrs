/*
 * What the receiver experiences, for tools/read_diagnostics.py. The script finds
 * the structure in RAM by its magic numbers and reads it while the firmware runs.
 */
#ifndef DIAGNOSTICS_H
#define DIAGNOSTICS_H

#include <stdbool.h>
#include <stdint.h>

/* Call once at the start. */
void diagnostics_init(bool has_crystal, bool has_radio);

/* Call about once per millisecond. */
void diagnostics_update(uint32_t now_ms);

#endif
