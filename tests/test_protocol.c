/* Compares packets, hopping and the stubborn protocol with the original ExpressLRS code. */
#include <string.h>

#include "check.h"
#include "elrs/crc.h"
#include "elrs/hopping.h"
#include "elrs/ota_codec.h"
#include "elrs/stubborn_receiver.h"
#include "elrs/stubborn_sender.h"
#include "elrs/uid.h"
#include "upstream/elrs_upstream.h"

#define ITERATIONS 200000

static uint8_t random_byte(void)
{
    return (uint8_t)(rand() >> 7);
}

static elrs_uid_t random_uid(void)
{
    elrs_uid_t uid;

    for (unsigned i = 0; i < UID_LENGTH; i++)
    {
        uid.bytes[i] = random_byte();
    }
    return uid;
}

static void test_uid_from_phrase(void)
{
    /* md5('-DMY_BINDING_PHRASE="..."'), first six bytes, computed with Python. */
    static const struct
    {
        const char *phrase;
        elrs_uid_t uid;
    } EXAMPLES[] = {
#include "phrase_examples.inc"
    };

    for (unsigned i = 0; i < sizeof(EXAMPLES) / sizeof(EXAMPLES[0]); i++)
    {
        const elrs_uid_t uid = uid_from_binding_phrase(EXAMPLES[i].phrase, strlen(EXAMPLES[i].phrase));

        CHECK(uid_equals(&uid, &EXAMPLES[i].uid));
    }
}

static void test_uid_seeds(void)
{
    for (int i = 0; i < 1000; i++)
    {
        const elrs_uid_t uid = random_uid();

        upstream_set_uid(uid.bytes);
        CHECK_EQUAL(upstream_uid_seed(), uid_hopping_seed(&uid));
        CHECK_EQUAL(upstream_crc_seed(), uid_crc_seed(&uid));
    }
}

static void check_hopping(rf_domain_t domain, upstream_domain_t upstream_domain)
{
    static hopping_t hopping;

    for (int i = 0; i < 2000; i++)
    {
        const elrs_uid_t uid = random_uid();

        upstream_set_uid(uid.bytes);
        upstream_hopping_init(upstream_domain, upstream_uid_seed());
        hopping_init(&hopping, domain, uid_hopping_seed(&uid));
        CHECK_EQUAL(upstream_hopping_sequence_length(), hopping.sequence_length);
        CHECK_EQUAL(upstream_hopping_sync_frequency(), hopping_sync_frequency(&hopping));
        for (int hop = 0; hop < 600; hop++)
        {
            CHECK_EQUAL(upstream_hopping_next(), hopping_advance(&hopping));
            CHECK_EQUAL(upstream_hopping_index(), hopping.position);
        }
    }
}

static void test_hopping(void)
{
    check_hopping(RF_DOMAIN_FCC915, UPSTREAM_FCC915);
    check_hopping(RF_DOMAIN_AU915, UPSTREAM_AU915);
}

/* A random packet of every kind, sealed by the original code, has to be read the same way. */
static void check_channels(uint8_t packet_size, uint8_t switch_mode)
{
    static ota_codec_t codec;
    const elrs_uid_t uid = random_uid();
    uint32_t expected[16] = {0};
    rc_channels_t received = {{0}};

    ota_codec_init(&codec);
    ota_codec_set_crc_seed(&codec, uid_crc_seed(&uid));
    ota_codec_set_format(&codec, packet_size, (ota_switch_mode_t)switch_mode);
    upstream_set_uid(uid.bytes);
    upstream_set_format(switch_mode, packet_size);

    for (int i = 0; i < ITERATIONS; i++)
    {
        const uint8_t nonce = (uint8_t)i;
        const uint8_t power = (uint8_t)(1 + rand() % 8);
        const bool ack = rand() % 2;
        const bool armed = rand() % 2;
        uint32_t sent[16];
        ota_packet_t packet = {0};

        for (unsigned channel = 0; channel < 16; channel++)
        {
            sent[channel] = (uint32_t)(172 + rand() % (1811 - 172 + 1));
        }
        sent[4] = armed ? 1811 : 172;
        upstream_set_nonce(nonce);
        upstream_set_power(power);
        upstream_set_armed(armed);
        upstream_pack_channels(packet.bytes, sent, ack);
        upstream_seal(packet.bytes);

        CHECK(ota_codec_is_valid(&codec, &packet, nonce));
        CHECK_EQUAL(PACKET_TYPE_RC_CHANNELS, ota_codec_packet_type(&packet));
        const bool expected_ack = upstream_unpack_channels(packet.bytes, expected);
        const ota_rc_info_t info = ota_codec_read_channels(&codec, &packet, nonce, &received);

        CHECK_EQUAL(ack, expected_ack);
        CHECK_EQUAL(ack, info.stubborn_ack);
        CHECK_EQUAL(armed, info.is_armed);
        if (info.has_uplink_power)
        {
            CHECK_EQUAL(power, info.uplink_power);
        }
        for (unsigned channel = 0; channel < 16; channel++)
        {
            CHECK_EQUAL(expected[channel], received.values[channel]);
        }
    }
}

static void test_standard_channels(void)
{
    check_channels(OTA_STANDARD_PACKET_SIZE, SWITCH_MODE_WIDE_OR_8CH);
    check_channels(OTA_STANDARD_PACKET_SIZE, SWITCH_MODE_HYBRID_OR_16CH);
}

static void test_full_channels(void)
{
    check_channels(OTA_FULL_PACKET_SIZE, SWITCH_MODE_WIDE_OR_8CH);
    check_channels(OTA_FULL_PACKET_SIZE, SWITCH_MODE_HYBRID_OR_16CH);
    check_channels(OTA_FULL_PACKET_SIZE, SWITCH_MODE_12CH);
}

/* Random and damaged packets: both sides agree on what is valid. */
static void check_checksums(uint8_t packet_size)
{
    static ota_codec_t codec;
    int valid_count = 0;

    ota_codec_init(&codec);
    ota_codec_set_format(&codec, packet_size, SWITCH_MODE_WIDE_OR_8CH);
    upstream_set_format(0, packet_size);
    for (int i = 0; i < ITERATIONS; i++)
    {
        const elrs_uid_t uid = random_uid();
        const uint8_t nonce = random_byte();
        ota_packet_t packet;

        upstream_set_uid(uid.bytes);
        upstream_set_nonce(nonce);
        ota_codec_set_crc_seed(&codec, uid_crc_seed(&uid));
        for (unsigned byte = 0; byte < packet_size; byte++)
        {
            packet.bytes[byte] = random_byte();
        }
        if (i % 2 == 0)
        {
            ota_codec_seal(&codec, &packet, nonce);
        }
        else
        {
            upstream_seal(packet.bytes);
            packet.bytes[rand() % packet_size] ^= (uint8_t)(rand() % 4 == 0);
        }
        ota_packet_t copy = packet; /* the original code leaves the checksum bits changed */
        const bool is_valid = upstream_is_valid(copy.bytes);
        CHECK_EQUAL(is_valid, ota_codec_is_valid(&codec, &packet, nonce));
        CHECK(is_valid || i % 2 != 0); /* what we seal is accepted */
        valid_count += is_valid;
    }
    CHECK(valid_count > ITERATIONS / 2 && valid_count < ITERATIONS);
}

static void test_checksums(void)
{
    check_checksums(OTA_STANDARD_PACKET_SIZE);
    check_checksums(OTA_FULL_PACKET_SIZE);
}

static void check_sync(uint8_t packet_size)
{
    static ota_codec_t codec;

    ota_codec_init(&codec);
    ota_codec_set_format(&codec, packet_size, SWITCH_MODE_WIDE_OR_8CH);
    upstream_set_format(0, packet_size);
    for (int i = 0; i < 10000; i++)
    {
        const upstream_sync_t sent = {random_byte(), random_byte(), random_byte(), (uint8_t)(rand() % 3),
                                      (uint8_t)(rand() % 8), random_byte(), random_byte()};
        ota_packet_t packet = {0};

        upstream_pack_sync(packet.bytes, &sent);
        CHECK_EQUAL(PACKET_TYPE_SYNC, ota_codec_packet_type(&packet));
        const ota_sync_t *sync = ota_codec_read_sync(&codec, &packet);
        CHECK_EQUAL(sent.hop_index, sync->hop_index);
        CHECK_EQUAL(sent.nonce, sync->nonce);
        CHECK_EQUAL(sent.rate_id, sync->rate_id);
        CHECK_EQUAL(sent.switch_mode, sync->switch_mode_low | (sync->switch_mode_high << 1));
        CHECK_EQUAL(sent.telemetry_ratio, sync->telemetry_ratio);
        CHECK_EQUAL(sent.uid4, sync->uid4);
        CHECK_EQUAL(sent.uid5, sync->uid5);
    }
}

static void test_sync(void)
{
    check_sync(OTA_STANDARD_PACKET_SIZE);
    check_sync(OTA_FULL_PACKET_SIZE);
}

/* Long random conversation over a lossy link, original sender to our receiver. */
static void test_stubborn_uplink(void)
{
    uint8_t received[65];
    uint8_t message[65];
    stubborn_receiver_t receiver;
    upstream_sender_t *sender = upstream_sender_create(OTA_UPLINK_RESYNC_INDEX);
    int delivered = 0;

    stubborn_receiver_init(&receiver, received, sizeof(received), OTA_UPLINK_RESYNC_INDEX);
    upstream_sender_set_rate(sender, 100, 2, 1);
    for (int slot = 0; slot < ITERATIONS; slot++)
    {
        uint8_t payload[10] = {0};

        if (!upstream_sender_is_active(sender))
        {
            memset(message, 0, sizeof(message));
            const uint8_t length = (uint8_t)(1 + rand() % 64);
            for (unsigned i = 0; i < length; i++)
            {
                message[i] = random_byte();
            }
            upstream_sender_start(sender, message, length);
        }
        const uint8_t index = upstream_sender_next(sender, payload, 5);
        if (rand() % 100 >= 30)
        {
            stubborn_receiver_accept(&receiver, index, payload, 5);
        }
        if (rand() % 100 >= 30)
        {
            upstream_sender_confirm(sender, receiver.confirm);
        }
        if (stubborn_receiver_has_message(&receiver))
        {
            CHECK(memcmp(message, received, sizeof(message) - 5) == 0);
            stubborn_receiver_release(&receiver);
            memset(received, 0, sizeof(received));
            delivered++;
        }
    }
    CHECK(delivered > ITERATIONS / 60);
}

static void test_stubborn_downlink(void)
{
    uint8_t received[70] = {0};
    uint8_t message[64];
    stubborn_sender_t sender;
    upstream_receiver_t *receiver =
        upstream_receiver_create(OTA_STANDARD_DOWNLINK_RESYNC_INDEX, received, sizeof(received));
    int delivered = 0;

    stubborn_sender_init(&sender, OTA_STANDARD_DOWNLINK_RESYNC_INDEX);
    stubborn_sender_set_telemetry_rate(&sender, 16, 2);
    for (int slot = 0; slot < ITERATIONS; slot++)
    {
        uint8_t payload[10] = {0};
        const uint8_t payload_length = 5;

        if (stubborn_sender_is_idle(&sender))
        {
            const uint8_t length = (uint8_t)(1 + rand() % 64);

            memset(message, 0, sizeof(message));
            for (unsigned i = 0; i < length; i++)
            {
                message[i] = random_byte();
            }
            stubborn_sender_start(&sender, message, length);
        }
        const uint8_t index = stubborn_sender_next_payload(&sender, payload, payload_length);
        if (rand() % 100 >= 30)
        {
            upstream_receiver_accept(receiver, index, payload, payload_length);
        }
        if (rand() % 100 >= 30)
        {
            stubborn_sender_on_confirm(&sender, upstream_receiver_confirm(receiver));
        }
        if (upstream_receiver_has_message(receiver))
        {
            CHECK(memcmp(message, received, sizeof(message)) == 0);
            memset(received, 0, sizeof(received));
            upstream_receiver_unlock(receiver);
            delivered++;
        }
    }
    CHECK(delivered > ITERATIONS / 100);
}

/* Our sender makes the same decisions as the original, whatever is confirmed or not. */
static void test_stubborn_sender_equivalence(void)
{
    uint8_t message[64];
    stubborn_sender_t ours;
    upstream_sender_t *original = upstream_sender_create(OTA_STANDARD_DOWNLINK_RESYNC_INDEX);

    for (unsigned i = 0; i < sizeof(message); i++)
    {
        message[i] = random_byte();
    }
    stubborn_sender_init(&ours, OTA_STANDARD_DOWNLINK_RESYNC_INDEX);
    stubborn_sender_set_telemetry_rate(&ours, 2, 24);
    upstream_sender_set_rate(original, 100, 2, 24);
    for (int slot = 0; slot < ITERATIONS; slot++)
    {
        uint8_t our_payload[10] = {0};
        uint8_t original_payload[10] = {0};
        const uint8_t payload_length = rand() % 4 == 0 ? 1 : 5; /* link statistics leave one byte */

        CHECK_EQUAL(!upstream_sender_is_active(original), stubborn_sender_is_idle(&ours));
        if (stubborn_sender_is_idle(&ours))
        {
            const uint8_t length = (uint8_t)(1 + rand() % 64);

            stubborn_sender_start(&ours, message, length);
            upstream_sender_start(original, message, length);
        }
        CHECK_EQUAL(upstream_sender_next(original, original_payload, payload_length),
                    stubborn_sender_next_payload(&ours, our_payload, payload_length));
        CHECK(memcmp(our_payload, original_payload, sizeof(our_payload)) == 0);

        /* Long runs of the same value make both give up and synchronise again. */
        const bool confirm = (slot / 200) % 2 == 0 ? rand() % 2 : (slot / 1000) % 2;
        stubborn_sender_on_confirm(&ours, confirm);
        upstream_sender_confirm(original, confirm);
    }
}

int main(void)
{
    srand(1);
    RUN(test_uid_from_phrase);
    RUN(test_uid_seeds);
    RUN(test_hopping);
    RUN(test_checksums);
    RUN(test_standard_channels);
    RUN(test_full_channels);
    RUN(test_sync);
    RUN(test_stubborn_uplink);
    RUN(test_stubborn_downlink);
    RUN(test_stubborn_sender_equivalence);
    return 0;
}
