/* The pseudo-random frequency hopping sequence shared with the transmitter. */
#ifndef ELRS_HOPPING_H
#define ELRS_HOPPING_H

#include <stdint.h>

typedef enum
{
    RF_DOMAIN_FCC915,
    RF_DOMAIN_AU915,
} rf_domain_t;

#define HOPPING_SEQUENCE_CAPACITY 256U

typedef struct
{
    uint32_t first_frequency_hz;
    uint32_t last_frequency_hz;
    uint8_t channel_count;
    uint16_t sequence_length;
    uint8_t position;
    uint8_t sequence[HOPPING_SEQUENCE_CAPACITY];
} hopping_t;

/* Builds the sequence and returns to its first entry. */
void hopping_init(hopping_t *hopping, rf_domain_t domain, uint32_t seed);

/* Transmitters send sync and bind packets on this frequency. */
uint32_t hopping_sync_frequency(const hopping_t *hopping);

uint32_t hopping_advance(hopping_t *hopping);
void hopping_set_position(hopping_t *hopping, uint8_t position);

#endif
