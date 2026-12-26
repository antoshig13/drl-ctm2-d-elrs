/* First order fixed-point low-pass filter. The first sample sets the output. */
#ifndef LINK_LOW_PASS_FILTER_H
#define LINK_LOW_PASS_FILTER_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    int32_t scaled_value;
    int32_t value;
    uint8_t smoothing_shift; /* larger is slower */
    bool has_value;
} low_pass_filter_t;

void low_pass_filter_init(low_pass_filter_t *filter, uint8_t smoothing_shift);
void low_pass_filter_set(low_pass_filter_t *filter, int32_t value);
int32_t low_pass_filter_update(low_pass_filter_t *filter, int32_t sample);

#endif
