#include "link/link_quality.h"

#include <string.h>

void link_quality_init(link_quality_t *quality)
{
    link_quality_reset(quality);
    quality->recorded_count = 1;
}

void link_quality_reset(link_quality_t *quality)
{
    memset(quality->was_received, 0, sizeof(quality->was_received));
    quality->slot = 0;
    quality->received_count = 0;
}

void link_quality_start_slot(link_quality_t *quality)
{
    quality->slot = (uint8_t)((quality->slot + 1U) % LINK_QUALITY_WINDOW);
    if (quality->was_received[quality->slot])
    {
        quality->was_received[quality->slot] = false;
        quality->received_count--;
    }
    if (quality->recorded_count < LINK_QUALITY_WINDOW)
    {
        quality->recorded_count++;
    }
}

void link_quality_mark_received(link_quality_t *quality)
{
    if (!quality->was_received[quality->slot])
    {
        quality->was_received[quality->slot] = true;
        quality->received_count++;
    }
}

bool link_quality_is_slot_received(const link_quality_t *quality)
{
    return quality->was_received[quality->slot];
}

uint8_t link_quality_percent(const link_quality_t *quality)
{
    return (uint8_t)(quality->received_count * 100U / quality->recorded_count);
}
