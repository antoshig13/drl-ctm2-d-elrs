/* The 6-byte identity shared by a bound transmitter and receiver. */
#ifndef ELRS_UID_H
#define ELRS_UID_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UID_LENGTH 6U

typedef struct
{
    uint8_t bytes[UID_LENGTH];
} elrs_uid_t;

/* Same derivation as the ELRS Configurator. */
elrs_uid_t uid_from_binding_phrase(const char *phrase, size_t length);

/* The bind packet carries only the last four bytes; the first two become zero. */
elrs_uid_t uid_from_bind_packet(const uint8_t last_four_bytes[4]);

bool uid_is_bound(const elrs_uid_t *uid);
bool uid_equals(const elrs_uid_t *a, const elrs_uid_t *b);

/* Seed of the frequency hopping sequence. */
uint32_t uid_hopping_seed(const elrs_uid_t *uid);

/* Starting value of the packet checksum, which rejects packets from other pairs. */
uint16_t uid_crc_seed(const elrs_uid_t *uid);

#endif
