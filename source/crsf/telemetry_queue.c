#include "crsf/telemetry_queue.h"

#include <string.h>

#define ARDUPILOT_STATUS_TEXT 0xF1U
#define NOT_FOUND TELEMETRY_QUEUE_CAPACITY

void telemetry_queue_init(telemetry_queue_t *queue)
{
    queue->count = 0;
}

/* Someone is looking at the radio's screen, waiting for these. */
static bool is_urgent(uint8_t type)
{
    return (type >= CRSF_TYPE_DEVICE_PING && type <= CRSF_TYPE_PARAMETER_WRITE) || type == CRSF_TYPE_FIRMWARE_UPDATE;
}

static bool is_same_byte(const uint8_t *a, const uint8_t *b, uint8_t offset)
{
    return a[offset] == b[offset];
}

/* Whether the newer frame makes the waiting one obsolete. */
static bool replaces(const uint8_t *newer, const uint8_t *waiting)
{
    if (!is_same_byte(newer, waiting, CRSF_OFFSET_TYPE))
    {
        return false;
    }

    switch (newer[CRSF_OFFSET_TYPE])
    {
    case CRSF_TYPE_RPM:
    case CRSF_TYPE_TEMPERATURE:
    case CRSF_TYPE_CELLS:
        return is_same_byte(newer, waiting, CRSF_OFFSET_PAYLOAD); /* the same sensor */
    case CRSF_TYPE_ARDUPILOT:
        return newer[CRSF_OFFSET_PAYLOAD] == ARDUPILOT_STATUS_TEXT &&
               waiting[CRSF_OFFSET_PAYLOAD] == ARDUPILOT_STATUS_TEXT;
    case CRSF_TYPE_DEVICE_INFO:
    case CRSF_TYPE_PARAMETER_ENTRY:
    case CRSF_TYPE_FIRMWARE_UPDATE:
        return is_same_byte(newer, waiting, CRSF_OFFSET_DESTINATION) &&
               is_same_byte(newer, waiting, CRSF_OFFSET_ORIGIN);
    default:
        return newer[CRSF_OFFSET_TYPE] < CRSF_TYPE_DEVICE_PING;
    }
}

static uint8_t find_obsolete(const telemetry_queue_t *queue, const uint8_t *newer)
{
    for (uint8_t i = 0; i < queue->count; i++)
    {
        if (replaces(newer, queue->frames[i]))
        {
            return i;
        }
    }
    return NOT_FOUND;
}

static uint8_t find_urgent(const telemetry_queue_t *queue)
{
    for (uint8_t i = 0; i < queue->count; i++)
    {
        if (is_urgent(queue->frames[i][CRSF_OFFSET_TYPE]))
        {
            return i;
        }
    }
    return NOT_FOUND;
}

static void remove_at(telemetry_queue_t *queue, uint8_t index)
{
    queue->count--;
    memmove(queue->frames[index], queue->frames[index + 1U],
            (size_t)(queue->count - index) * sizeof(queue->frames[0]));
}

void telemetry_queue_push(telemetry_queue_t *queue, const uint8_t *frame)
{
    uint8_t index = find_obsolete(queue, frame);

    if (index == NOT_FOUND)
    {
        if (queue->count == TELEMETRY_QUEUE_CAPACITY)
        {
            remove_at(queue, 0);
        }
        index = queue->count++;
    }
    memcpy(queue->frames[index], frame, crsf_frame_size(frame));
}

bool telemetry_queue_pop(telemetry_queue_t *queue, uint8_t frame[CRSF_MAX_FRAME_SIZE])
{
    if (queue->count == 0U)
    {
        return false;
    }

    uint8_t index = find_urgent(queue);
    if (index == NOT_FOUND)
    {
        index = 0;
    }
    memcpy(frame, queue->frames[index], CRSF_MAX_FRAME_SIZE);
    remove_at(queue, index);
    return true;
}
