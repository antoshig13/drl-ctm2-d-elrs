/*
 * The way of a message through an ELRS transmitter, between the radio's module port and the air,
 * with the original router. It hears nothing from the receiver until transmitter_set_connected().
 */
#include <cstring>
#include <deque>
#include <vector>

#include "CRSFRouter.h"
#include "TXOTAConnector.h"
#include "common.h"
#include "stubborn_sender.h"

StubbornSender DataUlSender;
CRSFRouter crsfRouter;
connectionState_e connectionState = disconnected;

namespace
{
/* Replaces CRSFHandset, whose serial port cannot run here. */
class ModulePort final : public CRSFConnector
{
public:
    ModulePort()
    {
        addDevice(CRSF_ADDRESS_ELRS_LUA);
        addDevice(CRSF_ADDRESS_RADIO_TRANSMITTER);
    }

    void forwardMessage(const crsf_header_t *message) override
    {
        const uint8_t *bytes = reinterpret_cast<const uint8_t *>(message);

        waiting.emplace_back(bytes, bytes + message->frame_size + CRSF_FRAME_NOT_COUNTED_BYTES);
        waiting.back()[0] = CRSF_SYNC_BYTE;
    }

    std::deque<std::vector<uint8_t>> waiting;
};

ModulePort modulePort;
TXOTAConnector otaConnector;
} // namespace

extern "C" {

void transmitter_init(void)
{
    crsfRouter.addConnector(&modulePort);
    crsfRouter.addConnector(&otaConnector);
}

void *transmitter_uplink_sender(void) { return &DataUlSender; }

void transmitter_set_connected(bool is_connected)
{
    connectionState = is_connected ? connected : disconnected;
}

void transmitter_from_radio(const uint8_t *frame)
{
    crsfRouter.processMessage(&modulePort, reinterpret_cast<const crsf_header_t *>(frame));
}

void transmitter_from_air(const uint8_t *frame)
{
    crsfRouter.processMessage(&otaConnector, reinterpret_cast<const crsf_header_t *>(frame));
}

void transmitter_poll(void)
{
    if (!DataUlSender.IsActive())
    {
        otaConnector.pumpSender();
    }
}

/* Returns the size of the frame, 0 when there is none. */
uint8_t transmitter_next_for_radio(uint8_t frame[64])
{
    if (modulePort.waiting.empty())
    {
        return 0;
    }
    const std::vector<uint8_t> next = modulePort.waiting.front();

    modulePort.waiting.pop_front();
    memcpy(frame, next.data(), next.size());
    return (uint8_t)next.size();
}

} // extern "C"
