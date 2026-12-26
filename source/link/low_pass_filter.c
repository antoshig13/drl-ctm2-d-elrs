#include "link/low_pass_filter.h"

#define FRACTION_SCALE 32

void low_pass_filter_init(low_pass_filter_t *filter, uint8_t smoothing_shift)
{
    filter->smoothing_shift = smoothing_shift;
    filter->scaled_value = 0;
    filter->value = 0;
    filter->has_value = false;
}

void low_pass_filter_set(low_pass_filter_t *filter, int32_t value)
{
    filter->scaled_value = value * FRACTION_SCALE;
    filter->value = value;
    filter->has_value = true;
}

int32_t low_pass_filter_update(low_pass_filter_t *filter, int32_t sample)
{
    if (!filter->has_value)
    {
        low_pass_filter_set(filter, sample);
        return filter->value;
    }

    const int32_t weight = 1 << filter->smoothing_shift;
    /* Arithmetic right shifts round towards minus infinity, exactly as ELRS does. */
    filter->scaled_value =
        (filter->scaled_value * (weight - 1) + sample * FRACTION_SCALE) >> filter->smoothing_shift;
    filter->value = filter->scaled_value >> 5;
    return filter->value;
}
