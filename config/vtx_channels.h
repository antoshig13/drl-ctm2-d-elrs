/*
 * The video channels that the receiver knows by name, in MHz. Edit, rebuild, flash,
 * and make the same change in tools/edgetx/racedeck.lua.
 *
 * All of them have to be between USER_VTX_MIN_MHZ and USER_VTX_MAX_MHZ, which are
 * in user_config.h. Check which ones you may use where you fly.
 */
#ifndef VTX_CHANNELS_H
#define VTX_CHANNELS_H

#include "vtx/vtx_channels.h"

static const vtx_band_t VTX_BANDS[] = {
    {'A', {5865, 5845, 5825, 5805, 5785, 5765, 5745, 5725}}, /* Boscam A */
    {'B', {5733, 5752, 5771, 5790, 5809, 5828, 5847, 5866}}, /* Boscam B */
    {'E', {5705, 5685, 5665, 5645, 5885, 5905, 5925, 5945}}, /* Boscam E */
    {'F', {5740, 5760, 5780, 5800, 5820, 5840, 5860, 5880}}, /* FatShark, IRC, ImmersionRC */
    {'R', {5658, 5695, 5732, 5769, 5806, 5843, 5880, 5917}}, /* Raceband */
};

#endif
