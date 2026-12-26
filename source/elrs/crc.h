/* Table-driven checksums used by ELRS over-the-air packets and CRSF frames. */
#ifndef ELRS_CRC_H
#define ELRS_CRC_H

#include <stddef.h>
#include <stdint.h>

/* CRC over up to 16 bits, one lookup per byte. */
typedef struct
{
    uint8_t width_bits;
    uint16_t mask;
    uint16_t table[256];
} crc_wide_t;

void crc_wide_init(crc_wide_t *crc, uint8_t width_bits, uint16_t polynomial);
uint16_t crc_wide_compute(const crc_wide_t *crc, const uint8_t *data, size_t length, uint16_t seed);

/* CRC-8 with polynomial 0xD5 (DVB-S2), the checksum of CRSF frames. */
uint8_t crc8_dvb_s2(const uint8_t *data, size_t length);

/* The common reflected CRC-32 (zlib). Pass 0 to start, or a previous result to continue. */
uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t length);

#endif
