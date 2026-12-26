#include "elrs/uid.h"

#include <string.h>

#include "elrs/md5.h"
#include "elrs/ota_packet.h"

elrs_uid_t uid_from_binding_phrase(const char *phrase, size_t length)
{
    static const char PREFIX[] = "-DMY_BINDING_PHRASE=\"";
    static const char SUFFIX[] = "\"";
    uint8_t digest[MD5_DIGEST_SIZE];
    elrs_uid_t uid;
    md5_t md5;

    md5_begin(&md5);
    md5_append(&md5, PREFIX, sizeof(PREFIX) - 1U);
    md5_append(&md5, phrase, length);
    md5_append(&md5, SUFFIX, sizeof(SUFFIX) - 1U);
    md5_finish(&md5, digest);

    memcpy(uid.bytes, digest, UID_LENGTH);
    return uid;
}

elrs_uid_t uid_from_bind_packet(const uint8_t last_four_bytes[4])
{
    elrs_uid_t uid = {{0}};

    memcpy(&uid.bytes[2], last_four_bytes, 4);
    return uid;
}

bool uid_is_bound(const elrs_uid_t *uid)
{
    return (uid->bytes[2] | uid->bytes[3] | uid->bytes[4] | uid->bytes[5]) != 0;
}

bool uid_equals(const elrs_uid_t *a, const elrs_uid_t *b)
{
    return memcmp(a->bytes, b->bytes, UID_LENGTH) == 0;
}

uint32_t uid_hopping_seed(const elrs_uid_t *uid)
{
    return ((uint32_t)uid->bytes[2] << 24) | ((uint32_t)uid->bytes[3] << 16) | ((uint32_t)uid->bytes[4] << 8) |
           (uint32_t)(uid->bytes[5] ^ OTA_VERSION_ID);
}

uint16_t uid_crc_seed(const elrs_uid_t *uid)
{
    const uint16_t last_two_bytes = (uint16_t)((uid->bytes[4] << 8) | uid->bytes[5]);

    return last_two_bytes ^ (uint16_t)(OTA_VERSION_ID << 8);
}
