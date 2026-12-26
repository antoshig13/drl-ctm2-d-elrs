/*
 * Layout of ELRS 4.x over-the-air packets.
 *
 * "Standard" packets are 8 bytes with a 14-bit checksum, "full resolution"
 * packets are 13 bytes with a 16-bit checksum. Both keep the packet type in the
 * two lowest bits of the first byte.
 */
#ifndef ELRS_OTA_PACKET_H
#define ELRS_OTA_PACKET_H

#include <stdint.h>

#define OTA_VERSION_ID 4U

#define PACKED __attribute__((packed))

#define OTA_STANDARD_PACKET_SIZE 8U
#define OTA_FULL_PACKET_SIZE 13U
#define OTA_MAX_PACKET_SIZE OTA_FULL_PACKET_SIZE

#define OTA_STANDARD_DATA_SIZE 5U
#define OTA_FULL_DATA_SIZE 10U
#define OTA_LINK_STATS_SIZE 4U

/* The value that tells the stubborn protocol to resynchronise. */
#define OTA_UPLINK_RESYNC_INDEX 14U
#define OTA_STANDARD_DOWNLINK_RESYNC_INDEX 127U
#define OTA_FULL_DOWNLINK_RESYNC_INDEX 31U

/* The low six bits of the last UID byte carry the model id when model match is on. */
#define OTA_MODEL_MATCH_MASK 0x3FU

typedef enum
{
    PACKET_TYPE_RC_CHANNELS = 0, /* uplink */
    PACKET_TYPE_LINK_STATS = 0,  /* downlink */
    PACKET_TYPE_DATA = 1,
    PACKET_TYPE_SYNC = 2,
} ota_packet_type_t;

/* How the switches are encoded; the meaning depends on the packet size. */
typedef enum
{
    SWITCH_MODE_WIDE_OR_8CH = 0,
    SWITCH_MODE_HYBRID_OR_16CH = 1,
    SWITCH_MODE_12CH = 2,
} ota_switch_mode_t;

typedef struct
{
    uint8_t hop_index;
    uint8_t nonce;
    uint8_t rate_id;
    uint8_t switch_mode_low : 1;
    uint8_t telemetry_ratio : 3;
    uint8_t gemini_mode : 1;
    uint8_t link_protocol : 2;
    uint8_t switch_mode_high : 1;
    uint8_t uid4;
    uint8_t uid5;
} PACKED ota_sync_t;

typedef struct
{
    uint8_t rssi_1 : 7;
    uint8_t antenna : 1;
    uint8_t rssi_2 : 7;
    uint8_t model_match : 1;
    uint8_t link_quality : 7;
    uint8_t true_diversity : 1;
    int8_t snr;
} PACKED ota_link_stats_t;

/* Four 10-bit channels, least significant bit first. */
typedef struct
{
    uint8_t raw[5];
} PACKED ota_four_channels_t;

typedef struct
{
    uint8_t type : 2;
    uint8_t crc_high : 6;
    union
    {
        struct
        {
            ota_four_channels_t channels;
            uint8_t switches : 7;
            uint8_t is_armed : 1;
        } PACKED rc;
        ota_sync_t sync;
        struct
        {
            uint8_t package_index : 7;
            uint8_t stubborn_ack : 1;
            uint8_t payload[OTA_STANDARD_DATA_SIZE];
        } PACKED data;
        struct
        {
            uint8_t package_index : 7;
            uint8_t stubborn_ack : 1;
            ota_link_stats_t stats;
            uint8_t payload[OTA_STANDARD_DATA_SIZE - OTA_LINK_STATS_SIZE];
        } PACKED link_stats;
    };
    uint8_t crc_low;
} PACKED ota_standard_packet_t;

typedef struct
{
    union
    {
        struct
        {
            uint8_t type : 2;
            uint8_t stubborn_ack : 1;
            uint8_t uplink_power : 3;
            uint8_t is_high_aux : 1;
            uint8_t is_armed : 1;
            ota_four_channels_t channels_low;
            ota_four_channels_t channels_high;
        } PACKED rc;
        struct
        {
            uint8_t type;
            ota_sync_t sync;
        } PACKED sync;
        struct
        {
            uint8_t type : 2;
            uint8_t stubborn_ack : 1;
            uint8_t package_index : 5;
            uint8_t payload[OTA_FULL_DATA_SIZE];
        } PACKED data;
        struct
        {
            uint8_t type : 2;
            uint8_t stubborn_ack : 1;
            uint8_t package_index : 5;
            ota_link_stats_t stats;
            uint8_t payload[OTA_FULL_DATA_SIZE - OTA_LINK_STATS_SIZE];
        } PACKED link_stats;
    };
    uint16_t crc;
} PACKED ota_full_packet_t;

typedef union
{
    ota_standard_packet_t standard;
    ota_full_packet_t full;
    uint8_t bytes[OTA_MAX_PACKET_SIZE];
} ota_packet_t;

_Static_assert(sizeof(ota_standard_packet_t) == OTA_STANDARD_PACKET_SIZE, "standard packet layout");
_Static_assert(sizeof(ota_full_packet_t) == OTA_FULL_PACKET_SIZE, "full packet layout");

#endif
