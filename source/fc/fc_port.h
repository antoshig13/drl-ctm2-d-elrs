/*
 * The flight controller port: channels and link statistics go out, telemetry
 * comes in. Speaks CRSF or SBUS.
 */
#ifndef FC_PORT_H
#define FC_PORT_H

#include <stdbool.h>
#include <stdint.h>

#include "elrs/rc_channels.h"
#include "fc/fc_protocol.h"
#include "link/receiver_link.h"

void fc_port_open(fc_protocol_t protocol);

/* May be called from interrupts. */
void fc_port_send_channels(const rc_channels_t *channels, const link_status_t *status);

/* Both do nothing with SBUS, which only carries channels. */
void fc_port_send_link_statistics(const link_status_t *status);
void fc_port_send_frame(const uint8_t *frame);

/* Reads what has arrived and hands every valid CRSF frame to the callback. */
void fc_port_poll(uint32_t now_ms, void (*on_frame)(const uint8_t *frame));

#endif
