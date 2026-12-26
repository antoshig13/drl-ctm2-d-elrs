/* MD5 of short messages. ELRS uses it only to turn a binding phrase into a UID. */
#ifndef ELRS_MD5_H
#define ELRS_MD5_H

#include <stddef.h>
#include <stdint.h>

#define MD5_DIGEST_SIZE 16U

typedef struct
{
    uint32_t state[4];
    uint8_t block[64];
    uint32_t total_length;
} md5_t;

void md5_begin(md5_t *md5);
void md5_append(md5_t *md5, const void *data, size_t length);
void md5_finish(md5_t *md5, uint8_t digest[MD5_DIGEST_SIZE]);

#endif
