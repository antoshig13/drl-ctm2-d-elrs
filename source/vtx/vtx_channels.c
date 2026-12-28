#include "vtx/vtx_channels.h"

#include "config/vtx_channels.h"

#define BAND_COUNT (sizeof(VTX_BANDS) / sizeof(VTX_BANDS[0]))

uint8_t vtx_band_count(void)
{
    return BAND_COUNT;
}

const vtx_band_t *vtx_band_at(uint8_t index)
{
    return &VTX_BANDS[index];
}

/* Some frequencies belong to two bands. The later one in the table wins, which is Raceband. */
vtx_channel_name_t vtx_channel_name(uint16_t frequency_mhz)
{
    vtx_channel_name_t name = {""};

    for (unsigned band = 0; band < BAND_COUNT; band++)
    {
        for (unsigned channel = 0; channel < VTX_CHANNELS_PER_BAND; channel++)
        {
            if (VTX_BANDS[band].frequencies_mhz[channel] == frequency_mhz)
            {
                name.text[0] = VTX_BANDS[band].letter;
                name.text[1] = (char)('1' + channel);
            }
        }
    }
    return name;
}

static char to_upper(char letter)
{
    return letter >= 'a' && letter <= 'z' ? (char)(letter - 'a' + 'A') : letter;
}

bool vtx_channel_frequency(const char *name, uint16_t *frequency_mhz)
{
    if (name[0] == '\0' || name[1] < '1' || name[1] >= (char)('1' + VTX_CHANNELS_PER_BAND) || name[2] != '\0')
    {
        return false;
    }
    for (unsigned band = 0; band < BAND_COUNT; band++)
    {
        if (VTX_BANDS[band].letter == to_upper(name[0]))
        {
            *frequency_mhz = VTX_BANDS[band].frequencies_mhz[name[1] - '1'];
            return true;
        }
    }
    return false;
}
