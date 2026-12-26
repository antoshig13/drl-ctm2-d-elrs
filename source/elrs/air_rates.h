/* The ELRS 900 MHz packet rates that an SX1262 can receive. */
#ifndef ELRS_AIR_RATES_H
#define ELRS_AIR_RATES_H

#include <stdint.h>

/*
 * Rate identifiers sent in sync packets. Every ELRS 900 MHz rate is listed, but
 * rates that use SF6 (100 Hz 8ch, 200 Hz, 50 Hz D50) are missing from the table
 * below: SF6 of the SX126x family is not compatible with SF6 of the SX127x and
 * LR11xx radios used in ELRS transmitters. FSK rates are not implemented.
 */
typedef enum
{
    RATE_ID_25HZ = 0,
    RATE_ID_50HZ = 1,
    RATE_ID_100HZ = 2,
    RATE_ID_100HZ_8CH = 3,
    RATE_ID_150HZ = 4,
    RATE_ID_200HZ = 5,
    RATE_ID_200HZ_8CH = 6,
    RATE_ID_250HZ = 7,
} elrs_rate_id_t;

typedef struct
{
    elrs_rate_id_t id;
    uint8_t spreading_factor;
    uint8_t coding_rate_denominator; /* 7 means 4/7 */
    uint8_t preamble_symbols;
    uint8_t packet_size;
    uint8_t packets_per_hop;
    uint32_t packet_interval_us;
    uint32_t time_on_air_us;
    uint16_t disconnect_timeout_ms;
    uint16_t sync_timeout_ms;
    int16_t sensitivity_dbm;
} air_rate_t;

#define AIR_RATE_COUNT 5U
#define AIR_RATE_INDEX_NONE 0xFFU

/* Ordered from fastest to slowest, which is also the search order. */
const air_rate_t *air_rate_at(uint8_t index);

/* AIR_RATE_INDEX_NONE when this receiver cannot use the rate. */
uint8_t air_rate_index_of(uint8_t rate_id);

/* Transmitters send bind packets at this rate. */
uint8_t air_rate_binding_index(void);

#endif
