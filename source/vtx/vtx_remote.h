/*
 * VTX control from the script on the radio (tools/edgetx/ctmvtx.lua).
 *
 * The frames have the private CRSF type, like firmware updates, because every ELRS
 * transmitter passes those on. Payload, numbers are little endian:
 *
 *   GET     0x10
 *   SET     0x11, request number, what to change, frequency u16, power level, on
 *           what to change: 1 frequency, 2 power, 4 on or off, added up
 *           on: 0 off, 1 on, 2 cut the VTX's power
 *   STATUS  0x90, number of the last request, its result, flags, frequency u16, power
 *           power: the level, plus 16 times the highest level that is allowed
 *           flags: 1 busy, 2 VTX answers, 4 VTX has confirmed all of this, 8 on,
 *                  16 its transmit switches are on, 32 armed, 64 its power is cut
 *
 * GET and SET are always answered, and the end of a change is reported without being
 * asked. A request may arrive twice when the radio repeats it. It is carried out once.
 */
#ifndef VTX_VTX_REMOTE_H
#define VTX_VTX_REMOTE_H

#include <stdbool.h>
#include <stdint.h>

#include "crsf/crsf_frame.h"

void vtx_remote_init(void);

/* Returns false when the frame is about something else. */
bool vtx_remote_handle(const uint8_t *frame, bool is_armed, void (*reply)(const uint8_t *frame));

/* Reports the end of a change. */
void vtx_remote_poll(bool is_armed, void (*reply)(const uint8_t *frame));

#endif
