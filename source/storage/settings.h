/*
 * Settings that survive a power cycle.
 *
 * Records are appended to one of two flash sectors, each with a sequence number
 * and a checksum. A power loss while saving therefore costs the newest change at
 * most, never the older settings.
 */
#ifndef STORAGE_SETTINGS_H
#define STORAGE_SETTINGS_H

#include <stdbool.h>
#include <stdint.h>

#include "elrs/uid.h"
#include "fc/fc_protocol.h"

typedef struct
{
    elrs_uid_t uid;
    uint8_t model_id;
    uint8_t rate_index;       /* the rate of the last connection */
    uint8_t power_on_count;   /* short power cycles in a row, three start binding */
    uint8_t fc_protocol;      /* fc_protocol_t */
    int8_t telemetry_power_dbm;
    elrs_uid_t phrase_uid; /* UID of the compiled-in binding phrase at the time of saving */
    uint8_t configured_fc_protocol; /* the compiled-in fc_protocol_t at the time of saving */
    uint16_t vtx_frequency_mhz; /* 0 when none was chosen */
    uint8_t vtx_power_level;    /* 0 when none was chosen */
    uint8_t is_vtx_off;
    uint8_t led_color;  /* 0 when none was chosen */
    uint8_t is_led_off; /* there must be no padding, which would make equal settings differ */
} settings_t;

/* Returns the given defaults when nothing valid is stored. */
settings_t settings_load(const settings_t *defaults);

/* Does nothing when the settings are already stored. False when flash writing failed. */
bool settings_save(const settings_t *settings);

#endif
