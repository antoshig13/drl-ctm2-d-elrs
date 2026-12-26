#include "elrs_upstream.h"

#include <cstring>

#include "FHSS.h"
#include "OTA.h"
#include "options.h"
#include "stubborn_receiver.h"
#include "stubborn_sender.h"

/* Things the ExpressLRS libraries expect from the rest of their firmware. */
firmware_options_t firmwareOptions;
const char version[] = "test";
class Stream;
Stream *BackpackOrLogStrm = nullptr;

struct upstream_sender
{
    StubbornSender implementation;
};

struct upstream_receiver
{
    StubbornReceiver implementation;
};

static OTA_Packet_s *as_packet(uint8_t *bytes)
{
    return reinterpret_cast<OTA_Packet_s *>(bytes);
}

static const OTA_Packet_s *as_packet(const uint8_t *bytes)
{
    return reinterpret_cast<const OTA_Packet_s *>(bytes);
}

/* ------------------------------------------------------ over-the-air packets */

void upstream_set_uid(const uint8_t uid[6])
{
    memcpy(UID, uid, UID_LEN);
    OtaUpdateCrcInitFromUid();
}

void upstream_set_crc_seed(uint16_t seed) { OtaCrcInitializer = seed; }
uint16_t upstream_crc_seed(void) { return OtaCrcInitializer; }
uint32_t upstream_uid_seed(void) { return OtaGetUidSeed(); }
void upstream_set_nonce(uint8_t nonce) { OtaNonce = nonce; }
void upstream_set_power(uint8_t power) { linkStats.uplink_TX_Power = power; }
void upstream_set_armed(bool is_armed) { isArmed = is_armed; }

void upstream_set_format(uint8_t switch_mode, uint8_t packet_size)
{
    OtaUpdateSerializers((OtaSwitchMode_e)switch_mode, packet_size);
    OtaResetChannelDataComplete();
}

void upstream_pack_channels(uint8_t *packet, const uint32_t channels[16], bool stubborn_ack)
{
    OtaPackChannelData(as_packet(packet), channels, stubborn_ack);
}

bool upstream_unpack_channels(const uint8_t *packet, uint32_t channels[16])
{
    return OtaUnpackChannelData(as_packet(packet), channels);
}

void upstream_pack_sync(uint8_t *bytes, const upstream_sync_t *sync)
{
    OTA_Packet_s *packet = as_packet(bytes);
    OTA_Sync_s *target = OtaIsFullRes ? &packet->full.sync.sync : &packet->std.sync;

    packet->std.type = PACKET_TYPE_SYNC;
    target->fhssIndex = sync->hop_index;
    target->nonce = sync->nonce;
    target->rfRateEnum = sync->rate_id;
    target->switchEncMode = sync->switch_mode & 1;
    target->switchEncMode12 = sync->switch_mode >> 1;
    target->newTlmRatio = sync->telemetry_ratio;
    target->geminiMode = 0;
    target->otaProtocol = 0;
    target->UID4 = sync->uid4;
    target->UID5 = sync->uid5;
}

void upstream_seal(uint8_t *packet) { OtaGeneratePacketCrc(as_packet(packet)); }
bool upstream_is_valid(uint8_t *packet) { return OtaValidatePacketCrc(as_packet(packet)); }

/* The same steps as ProcessDownlinkPacket() of the transmitter. */
upstream_downlink_t upstream_read_downlink(const uint8_t *bytes)
{
    const OTA_Packet_s *packet = as_packet(bytes);
    const OTA_LinkStats_s *stats;
    const uint8_t *payload;
    upstream_downlink_t result = {};

    result.is_link_stats = packet->std.type == PACKET_TYPE_LINKSTATS;
    if (OtaIsFullRes)
    {
        const auto &data = packet->full.data_dl;
        stats = &data.ul_link_stats.stats;
        result.package_index = data.packageIndex;
        result.stubborn_ack = data.stubbornAck;
        payload = result.is_link_stats ? data.ul_link_stats.payload : data.payload;
        result.payload_length = result.is_link_stats ? sizeof(data.ul_link_stats.payload) : sizeof(data.payload);
    }
    else
    {
        const auto &data = packet->std.data_dl;
        stats = &data.ul_link_stats.stats;
        result.package_index = data.packageIndex;
        result.stubborn_ack = data.stubbornAck;
        payload = result.is_link_stats ? data.ul_link_stats.payload : data.payload;
        result.payload_length = result.is_link_stats ? sizeof(data.ul_link_stats.payload) : sizeof(data.payload);
    }
    memcpy(result.payload, payload, result.payload_length);
    if (result.is_link_stats)
    {
        result.rssi = stats->uplink_RSSI_1;
        result.link_quality = stats->lq;
        result.snr = stats->SNR;
        result.model_match = stats->modelMatch;
    }
    return result;
}

/* --------------------------------------------------------- frequency hopping */

void upstream_hopping_init(upstream_domain_t domain, uint32_t seed)
{
    firmwareOptions.domain = domain;
    FHSSrandomiseFHSSsequence(seed);
    FHSSsetCurrIndex(0);
}

uint32_t upstream_hopping_sync_frequency(void) { return FHSSgetInitialFreq(); }
uint32_t upstream_hopping_next(void) { return FHSSgetNextFreq(); }
uint8_t upstream_hopping_index(void) { return FHSSgetCurrIndex(); }
void upstream_hopping_set_index(uint8_t index) { FHSSsetCurrIndex(index); }
bool upstream_hopping_is_on_sync_channel(void) { return FHSSonSyncChannel(); }
uint16_t upstream_hopping_sequence_length(void) { return FHSSgetSequenceCount(); }

/* --------------------------------------------------------- stubborn protocol */

upstream_sender_t *upstream_sender_create(uint8_t max_package_index)
{
    upstream_sender_t *sender = new upstream_sender_t;
    sender->implementation.setMaxPackageIndex(max_package_index);
    return sender;
}

void upstream_sender_reset(upstream_sender_t *sender, uint8_t max_package_index)
{
    sender->implementation.setMaxPackageIndex(max_package_index);
    sender->implementation.ResetState();
}

void upstream_sender_set_rate(upstream_sender_t *sender, uint16_t rate_hz, uint8_t ratio, uint8_t burst)
{
    sender->implementation.UpdateTelemetryRate(rate_hz, ratio, burst);
}

void upstream_sender_start(upstream_sender_t *sender, uint8_t *data, uint8_t length)
{
    sender->implementation.SetDataToTransmit(data, length);
}

bool upstream_sender_is_active(const upstream_sender_t *sender) { return sender->implementation.IsActive(); }

uint8_t upstream_sender_next(upstream_sender_t *sender, uint8_t *payload, uint8_t max_length)
{
    return sender->implementation.GetCurrentPayload(payload, max_length);
}

void upstream_sender_confirm(upstream_sender_t *sender, bool confirm)
{
    sender->implementation.ConfirmCurrentPayload(confirm);
}

void upstream_pack_data(uint8_t *bytes, upstream_sender_t *sender, bool stubborn_ack)
{
    OTA_Packet_s *packet = as_packet(bytes);

    packet->std.type = PACKET_TYPE_DATA;
    if (OtaIsFullRes)
    {
        packet->full.data_ul.packageIndex =
            upstream_sender_next(sender, packet->full.data_ul.payload, sizeof(packet->full.data_ul.payload));
        packet->full.data_ul.stubbornAck = stubborn_ack;
    }
    else
    {
        packet->std.data_ul.packageIndex =
            upstream_sender_next(sender, packet->std.data_ul.payload, sizeof(packet->std.data_ul.payload));
        packet->std.data_ul.stubbornAck = stubborn_ack;
    }
}

upstream_receiver_t *upstream_receiver_create(uint8_t max_package_index, uint8_t *buffer, uint8_t capacity)
{
    upstream_receiver_t *receiver = new upstream_receiver_t;
    receiver->implementation.setMaxPackageIndex(max_package_index);
    receiver->implementation.SetDataToReceive(buffer, capacity);
    return receiver;
}

void upstream_receiver_set_max_index(upstream_receiver_t *receiver, uint8_t max_package_index)
{
    receiver->implementation.setMaxPackageIndex(max_package_index);
}

void upstream_receiver_accept(upstream_receiver_t *receiver, uint8_t index, const uint8_t *data, uint8_t length)
{
    receiver->implementation.ReceiveData(index, data, length);
}

bool upstream_receiver_has_message(upstream_receiver_t *receiver)
{
    return receiver->implementation.HasFinishedData();
}

void upstream_receiver_unlock(upstream_receiver_t *receiver) { receiver->implementation.Unlock(); }
bool upstream_receiver_confirm(upstream_receiver_t *receiver) { return receiver->implementation.GetCurrentConfirm(); }
