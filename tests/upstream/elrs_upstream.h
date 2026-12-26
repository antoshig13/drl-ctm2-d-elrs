/*
 * A plain C door to the original ExpressLRS code, so that tests can compare this
 * firmware with the real implementation.
 */
#ifndef TESTS_ELRS_UPSTREAM_H
#define TESTS_ELRS_UPSTREAM_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
    UPSTREAM_AU915 = 0,
    UPSTREAM_FCC915 = 1,
} upstream_domain_t;

typedef struct
{
    uint8_t hop_index;
    uint8_t nonce;
    uint8_t rate_id;
    uint8_t switch_mode;
    uint8_t telemetry_ratio;
    uint8_t uid4;
    uint8_t uid5;
} upstream_sync_t;

typedef struct
{
    bool is_link_stats;
    uint8_t package_index;
    bool stubborn_ack;
    uint8_t payload[10];
    uint8_t payload_length;
    uint8_t rssi;
    uint8_t link_quality;
    int8_t snr;
    bool model_match;
} upstream_downlink_t;

/* over-the-air packets */
void upstream_set_uid(const uint8_t uid[6]);
void upstream_set_crc_seed(uint16_t seed);
uint16_t upstream_crc_seed(void);
uint32_t upstream_uid_seed(void);
void upstream_set_format(uint8_t switch_mode, uint8_t packet_size);
void upstream_set_nonce(uint8_t nonce);
void upstream_set_power(uint8_t power);
void upstream_set_armed(bool is_armed);
void upstream_pack_channels(uint8_t *packet, const uint32_t channels[16], bool stubborn_ack);
bool upstream_unpack_channels(const uint8_t *packet, uint32_t channels[16]);
void upstream_pack_sync(uint8_t *packet, const upstream_sync_t *sync);
void upstream_seal(uint8_t *packet);
bool upstream_is_valid(uint8_t *packet);
upstream_downlink_t upstream_read_downlink(const uint8_t *packet);

/* frequency hopping */
void upstream_hopping_init(upstream_domain_t domain, uint32_t seed);
uint32_t upstream_hopping_sync_frequency(void);
uint32_t upstream_hopping_next(void);
uint8_t upstream_hopping_index(void);
void upstream_hopping_set_index(uint8_t index);
bool upstream_hopping_is_on_sync_channel(void);
uint16_t upstream_hopping_sequence_length(void);

/* stubborn protocol */
typedef struct upstream_sender upstream_sender_t;
typedef struct upstream_receiver upstream_receiver_t;

upstream_sender_t *upstream_sender_create(uint8_t max_package_index);
void upstream_sender_reset(upstream_sender_t *sender, uint8_t max_package_index);
void upstream_sender_set_rate(upstream_sender_t *sender, uint16_t rate_hz, uint8_t ratio, uint8_t burst);
void upstream_sender_start(upstream_sender_t *sender, uint8_t *data, uint8_t length);
bool upstream_sender_is_active(const upstream_sender_t *sender);
uint8_t upstream_sender_next(upstream_sender_t *sender, uint8_t *payload, uint8_t max_length);
void upstream_sender_confirm(upstream_sender_t *sender, bool confirm);
void upstream_pack_data(uint8_t *packet, upstream_sender_t *sender, bool stubborn_ack);

upstream_receiver_t *upstream_receiver_create(uint8_t max_package_index, uint8_t *buffer, uint8_t capacity);
void upstream_receiver_set_max_index(upstream_receiver_t *receiver, uint8_t max_package_index);
void upstream_receiver_accept(upstream_receiver_t *receiver, uint8_t index, const uint8_t *data, uint8_t length);
bool upstream_receiver_has_message(upstream_receiver_t *receiver);
void upstream_receiver_unlock(upstream_receiver_t *receiver);
bool upstream_receiver_confirm(upstream_receiver_t *receiver);

#ifdef __cplusplus
}
#endif

#endif
