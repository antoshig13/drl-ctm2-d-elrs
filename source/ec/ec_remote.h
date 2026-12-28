/*
 * The LEDs and the pilot mode from the script on the radio (tools/edgetx/racedeck.lua), in the
 * same private CRSF frames as vtx_remote.h:
 *
 *   SET     0x12, request number, setting (see ec_settings.h), value
 *           setting 0 changes nothing and only asks for the LEDs
 *   RESULT  0x91, request number, result, color of the LEDs (0 unknown), 1 when they are on
 *
 * The result follows as soon as the EC has answered or has not. A request may arrive twice
 * when the radio repeats it. It is carried out once.
 */
#ifndef EC_EC_REMOTE_H
#define EC_EC_REMOTE_H

#include <stdbool.h>
#include <stdint.h>

#include "crsf/crsf_frame.h"

void ec_remote_init(void);

/* Returns false when the frame is about something else. */
bool ec_remote_handle(const uint8_t *frame, bool is_armed, uint32_t now_ms, void (*reply)(const uint8_t *frame));

/* Reports the result once the EC has answered. */
void ec_remote_poll(void (*reply)(const uint8_t *frame));

#endif
