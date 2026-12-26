/* Percentage of expected packets that arrived during the last 100 packet slots. */
#ifndef LINK_QUALITY_H
#define LINK_QUALITY_H

#include <stdbool.h>
#include <stdint.h>

#define LINK_QUALITY_WINDOW 100U

typedef struct
{
    bool was_received[LINK_QUALITY_WINDOW];
    uint8_t slot;
    uint8_t received_count;
    uint8_t recorded_count; /* survives a reset so that quality climbs from 0 after a link loss */
} link_quality_t;

/* Forgets everything; the first packet counts as 100 %. */
void link_quality_init(link_quality_t *quality);

/* Clears the history after a link loss; quality restarts at 0 %. */
void link_quality_reset(link_quality_t *quality);

void link_quality_start_slot(link_quality_t *quality);
void link_quality_mark_received(link_quality_t *quality);
bool link_quality_is_slot_received(const link_quality_t *quality);
uint8_t link_quality_percent(const link_quality_t *quality);

#endif
