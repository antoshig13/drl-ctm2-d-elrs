/* Names of video channels, like "R1" for 5658 MHz. The table is in config/vtx_channels.h. */
#ifndef VTX_VTX_CHANNELS_H
#define VTX_VTX_CHANNELS_H

#include <stdbool.h>
#include <stdint.h>

#define VTX_CHANNELS_PER_BAND 8U

typedef struct
{
    char letter;
    uint16_t frequencies_mhz[VTX_CHANNELS_PER_BAND];
} vtx_band_t;

typedef struct
{
    char text[3]; /* empty when no channel has this frequency */
} vtx_channel_name_t;

uint8_t vtx_band_count(void);
const vtx_band_t *vtx_band_at(uint8_t index);

vtx_channel_name_t vtx_channel_name(uint16_t frequency_mhz);

/* Upper or lower case. False when there is no such channel. */
bool vtx_channel_frequency(const char *name, uint16_t *frequency_mhz);

#endif
