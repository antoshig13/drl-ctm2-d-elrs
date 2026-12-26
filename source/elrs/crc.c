#include "elrs/crc.h"

#define CRC8_DVB_S2_POLYNOMIAL 0xD5U
#define CRC32_REFLECTED_POLYNOMIAL 0xEDB88320U

void crc_wide_init(crc_wide_t *crc, uint8_t width_bits, uint16_t polynomial)
{
    const uint32_t top_bit = 1UL << (width_bits - 1U);

    crc->width_bits = width_bits;
    crc->mask = (uint16_t)((1UL << width_bits) - 1U);
    for (uint32_t byte = 0; byte < 256U; byte++)
    {
        uint32_t remainder = byte << (width_bits - 8U);
        for (int bit = 0; bit < 8; bit++)
        {
            remainder = (remainder << 1) ^ ((remainder & top_bit) != 0U ? polynomial : 0U);
        }
        crc->table[byte] = (uint16_t)remainder;
    }
}

uint16_t crc_wide_compute(const crc_wide_t *crc, const uint8_t *data, size_t length, uint16_t seed)
{
    uint16_t remainder = seed;

    for (size_t i = 0; i < length; i++)
    {
        const uint8_t index = (uint8_t)((remainder >> (crc->width_bits - 8U)) ^ data[i]);
        remainder = (uint16_t)((remainder << 8) ^ crc->table[index]);
    }
    return remainder & crc->mask;
}

uint8_t crc8_dvb_s2(const uint8_t *data, size_t length)
{
    uint8_t crc = 0;

    for (size_t i = 0; i < length; i++)
    {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++)
        {
            crc = (uint8_t)((crc << 1) ^ ((crc & 0x80U) != 0U ? CRC8_DVB_S2_POLYNOMIAL : 0U));
        }
    }
    return crc;
}

uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t length)
{
    crc = ~crc;
    for (size_t i = 0; i < length; i++)
    {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++)
        {
            crc = (crc >> 1) ^ ((crc & 1U) != 0U ? CRC32_REFLECTED_POLYNOMIAL : 0U);
        }
    }
    return ~crc;
}
