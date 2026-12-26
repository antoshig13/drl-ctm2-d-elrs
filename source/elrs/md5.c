#include "elrs/md5.h"

#include <string.h>

#define BLOCK_SIZE 64U
#define LENGTH_FIELD_OFFSET 56U

static const uint32_t SINE_TABLE[64] = {
    0xD76AA478U, 0xE8C7B756U, 0x242070DBU, 0xC1BDCEEEU, 0xF57C0FAFU, 0x4787C62AU,
    0xA8304613U, 0xFD469501U, 0x698098D8U, 0x8B44F7AFU, 0xFFFF5BB1U, 0x895CD7BEU,
    0x6B901122U, 0xFD987193U, 0xA679438EU, 0x49B40821U, 0xF61E2562U, 0xC040B340U,
    0x265E5A51U, 0xE9B6C7AAU, 0xD62F105DU, 0x02441453U, 0xD8A1E681U, 0xE7D3FBC8U,
    0x21E1CDE6U, 0xC33707D6U, 0xF4D50D87U, 0x455A14EDU, 0xA9E3E905U, 0xFCEFA3F8U,
    0x676F02D9U, 0x8D2A4C8AU, 0xFFFA3942U, 0x8771F681U, 0x6D9D6122U, 0xFDE5380CU,
    0xA4BEEA44U, 0x4BDECFA9U, 0xF6BB4B60U, 0xBEBFBC70U, 0x289B7EC6U, 0xEAA127FAU,
    0xD4EF3085U, 0x04881D05U, 0xD9D4D039U, 0xE6DB99E5U, 0x1FA27CF8U, 0xC4AC5665U,
    0xF4292244U, 0x432AFF97U, 0xAB9423A7U, 0xFC93A039U, 0x655B59C3U, 0x8F0CCC92U,
    0xFFEFF47DU, 0x85845DD1U, 0x6FA87E4FU, 0xFE2CE6E0U, 0xA3014314U, 0x4E0811A1U,
    0xF7537E82U, 0xBD3AF235U, 0x2AD7D2BBU, 0xEB86D391U,
};

static const uint8_t ROTATIONS[4][4] = {
    {7, 12, 17, 22},
    {5, 9, 14, 20},
    {4, 11, 16, 23},
    {6, 10, 15, 21},
};

static uint32_t rotate_left(uint32_t value, unsigned bits)
{
    return (value << bits) | (value >> (32U - bits));
}

static uint32_t read_u32_le(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) | ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static void write_u32_le(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
    bytes[2] = (uint8_t)(value >> 16);
    bytes[3] = (uint8_t)(value >> 24);
}

static void process_block(uint32_t state[4], const uint8_t block[BLOCK_SIZE])
{
    uint32_t a = state[0];
    uint32_t b = state[1];
    uint32_t c = state[2];
    uint32_t d = state[3];

    for (unsigned step = 0; step < 64U; step++)
    {
        const unsigned round = step / 16U;
        uint32_t mix;
        unsigned word;

        switch (round)
        {
        case 0:
            mix = (b & c) | (~b & d);
            word = step;
            break;
        case 1:
            mix = (d & b) | (~d & c);
            word = (5U * step + 1U) % 16U;
            break;
        case 2:
            mix = b ^ c ^ d;
            word = (3U * step + 5U) % 16U;
            break;
        default:
            mix = c ^ (b | ~d);
            word = (7U * step) % 16U;
            break;
        }

        const uint32_t sum = a + mix + SINE_TABLE[step] + read_u32_le(&block[word * 4U]);
        a = d;
        d = c;
        c = b;
        b += rotate_left(sum, ROTATIONS[round][step % 4U]);
    }

    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

void md5_begin(md5_t *md5)
{
    md5->state[0] = 0x67452301U;
    md5->state[1] = 0xEFCDAB89U;
    md5->state[2] = 0x98BADCFEU;
    md5->state[3] = 0x10325476U;
    md5->total_length = 0;
}

void md5_append(md5_t *md5, const void *data, size_t length)
{
    const uint8_t *bytes = data;

    for (size_t i = 0; i < length; i++)
    {
        md5->block[md5->total_length % BLOCK_SIZE] = bytes[i];
        md5->total_length++;
        if (md5->total_length % BLOCK_SIZE == 0U)
        {
            process_block(md5->state, md5->block);
        }
    }
}

void md5_finish(md5_t *md5, uint8_t digest[MD5_DIGEST_SIZE])
{
    static const uint8_t PADDING_START = 0x80;
    static const uint8_t ZERO = 0x00;
    uint8_t length_field[8] = {0};

    write_u32_le(length_field, md5->total_length * 8U);
    md5_append(md5, &PADDING_START, 1);
    while (md5->total_length % BLOCK_SIZE != LENGTH_FIELD_OFFSET)
    {
        md5_append(md5, &ZERO, 1);
    }
    md5_append(md5, length_field, sizeof(length_field));

    for (unsigned i = 0; i < 4U; i++)
    {
        write_u32_le(&digest[i * 4U], md5->state[i]);
    }
}
