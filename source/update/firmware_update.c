#include "update/firmware_update.h"

#include <string.h>

#include "config/flash_layout.h"
#include "crsf/crsf_frame.h"
#include "drivers/flash.h"
#include "elrs/crc.h"
#include "update/firmware_image.h"

typedef enum
{
    REQUEST_BEGIN = 0x01,
    REQUEST_DATA = 0x02,
    REQUEST_END = 0x03,
    REQUEST_QUERY = 0x04,
    REQUEST_ABORT = 0x05,
    RESPONSE_STATUS = 0x80,
} opcode_t;

#define BEGIN_LENGTH 9U
#define DATA_HEADER_LENGTH 3U
#define MIN_IMAGE_SIZE (FIRMWARE_INFO_OFFSET + sizeof(firmware_info_t))
#define ERASED_BYTE 0xFFU

typedef struct
{
    update_state_t state;
    update_error_t error;
    uint32_t image_size;
    uint32_t image_crc32;
    uint16_t next_block;
    uint16_t reported_gap; /* the expected block when a gap was last reported */
} firmware_update_t;

#define NO_REPORTED_GAP 0xFFFFU

static firmware_update_t update;

static uint16_t read_u16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | (bytes[1] << 8));
}

static uint32_t read_u32(const uint8_t *bytes)
{
    return (uint32_t)read_u16(bytes) | ((uint32_t)read_u16(&bytes[2]) << 16);
}

static uint32_t received_size(void)
{
    return (uint32_t)update.next_block * FIRMWARE_UPDATE_BLOCK_SIZE;
}

static bool has_all_blocks(void)
{
    return received_size() >= update.image_size;
}

static void fail(update_error_t error)
{
    update.state = UPDATE_STATE_IDLE;
    update.error = error;
}

/* ---------------------------------------------------------------- requests */

static bool is_size_acceptable(uint32_t size)
{
    return size >= MIN_IMAGE_SIZE && size <= FLASH_STAGING_SIZE && size % FLASH_PROGRAM_UNIT == 0U;
}

static void begin(const uint8_t *payload)
{
    const uint32_t image_size = read_u32(&payload[1]);
    const uint32_t image_crc32 = read_u32(&payload[5]);
    const bool is_repeated = update.state == UPDATE_STATE_RECEIVING && update.image_size == image_size &&
                             update.image_crc32 == image_crc32;

    if (is_repeated)
    {
        return; /* the answer got lost, or an interrupted upload continues */
    }
    if (!is_size_acceptable(image_size))
    {
        fail(UPDATE_ERROR_BAD_SIZE);
        return;
    }
    if (!flash_erase_sector(FLASH_INSTALL_REQUEST_START))
    {
        fail(UPDATE_ERROR_FLASH);
        return;
    }
    update = (firmware_update_t){
        .state = UPDATE_STATE_RECEIVING,
        .image_size = image_size,
        .image_crc32 = image_crc32,
        .reported_gap = NO_REPORTED_GAP,
    };
}

/* Sectors are erased when the first block that touches them arrives, to spread the waiting time. */
static bool erase_sectors_starting_in(uint32_t offset, uint32_t length)
{
    const uint32_t first_boundary = (offset + FLASH_SECTOR_SIZE - 1U) / FLASH_SECTOR_SIZE * FLASH_SECTOR_SIZE;

    return first_boundary >= offset + length || flash_erase_sector(FLASH_STAGING_START + first_boundary);
}

static bool store_block(const uint8_t *data, uint32_t offset, uint32_t length)
{
    uint8_t block[FIRMWARE_UPDATE_BLOCK_SIZE] __attribute__((aligned(4)));

    memset(block, ERASED_BYTE, sizeof(block));
    memcpy(block, data, length);
    return erase_sectors_starting_in(offset, length) &&
           flash_program(FLASH_STAGING_START + offset, block, sizeof(block));
}

static uint32_t expected_block_length(void)
{
    const uint32_t remaining = update.image_size - received_size();

    return remaining < FIRMWARE_UPDATE_BLOCK_SIZE ? remaining : FIRMWARE_UPDATE_BLOCK_SIZE;
}

/* Returns whether the sender should get an answer. */
static bool receive_block(const uint8_t *payload, uint8_t length)
{
    const uint16_t block = read_u16(&payload[1]);
    const uint8_t data_length = length - DATA_HEADER_LENGTH;

    if (update.state != UPDATE_STATE_RECEIVING)
    {
        return true;
    }
    if (block != update.next_block || has_all_blocks() || data_length != expected_block_length())
    {
        const bool is_new_gap = update.reported_gap != update.next_block;
        update.reported_gap = update.next_block;
        return is_new_gap;
    }
    if (!store_block(&payload[DATA_HEADER_LENGTH], received_size(), data_length))
    {
        fail(UPDATE_ERROR_FLASH);
        return true;
    }
    update.next_block++;
    update.error = UPDATE_ERROR_NONE;
    update.reported_gap = NO_REPORTED_GAP;
    return true;
}

static uint32_t staged_image_crc32(void)
{
    uint8_t chunk[64];
    uint32_t crc = 0;

    for (uint32_t offset = 0; offset < update.image_size; offset += sizeof(chunk))
    {
        const uint32_t remaining = update.image_size - offset;
        const uint32_t length = remaining < sizeof(chunk) ? remaining : sizeof(chunk);

        flash_read(FLASH_STAGING_START + offset, chunk, length);
        crc = crc32_update(crc, chunk, length);
    }
    return crc;
}

static bool is_staged_image_for_this_receiver(void)
{
    firmware_info_t info;

    flash_read(FLASH_STAGING_START + FIRMWARE_INFO_OFFSET, &info, sizeof(info));
    return info.magic == FIRMWARE_INFO_MAGIC && info.product_id == FIRMWARE_PRODUCT_ID &&
           info.image_size == update.image_size;
}

static bool request_install(void)
{
    const install_request_t request = {
        .magic = INSTALL_REQUEST_MAGIC,
        .image_size = update.image_size,
        .image_crc32 = update.image_crc32,
        .inverted_size = ~update.image_size,
    };

    return flash_program(FLASH_INSTALL_REQUEST_START, &request, sizeof(request));
}

static void finish(void)
{
    if (update.state != UPDATE_STATE_RECEIVING)
    {
        return; /* repeated request, the answer tells the outcome again */
    }
    if (!has_all_blocks())
    {
        update.error = UPDATE_ERROR_INCOMPLETE; /* keep receiving, the sender can continue */
    }
    else if (staged_image_crc32() != update.image_crc32)
    {
        fail(UPDATE_ERROR_BAD_CHECKSUM);
    }
    else if (!is_staged_image_for_this_receiver())
    {
        fail(UPDATE_ERROR_WRONG_PRODUCT);
    }
    else if (!request_install())
    {
        fail(UPDATE_ERROR_FLASH);
    }
    else
    {
        update.state = UPDATE_STATE_READY_TO_INSTALL;
        update.error = UPDATE_ERROR_NONE;
    }
}

/* --------------------------------------------------------------- responses */

static void send_status(uint8_t destination, update_error_t error, void (*reply)(const uint8_t *frame))
{
    const uint8_t payload[] = {
        RESPONSE_STATUS, (uint8_t)update.state, (uint8_t)update.next_block, (uint8_t)(update.next_block >> 8),
        (uint8_t)error,
    };
    uint8_t frame[CRSF_MAX_FRAME_SIZE];

    crsf_frame_build_extended(frame, CRSF_TYPE_FIRMWARE_UPDATE, destination, CRSF_ADDRESS_RECEIVER, payload,
                              sizeof(payload));
    reply(frame);
}

/* Returns whether the request deserves an answer. */
static bool execute(const uint8_t *payload, uint8_t length)
{
    switch (payload[0])
    {
    case REQUEST_BEGIN:
        if (length < BEGIN_LENGTH)
        {
            return false;
        }
        begin(payload);
        return true;
    case REQUEST_DATA:
        return length > DATA_HEADER_LENGTH && receive_block(payload, length);
    case REQUEST_END:
        finish();
        return true;
    case REQUEST_QUERY:
        return true;
    case REQUEST_ABORT:
        fail(UPDATE_ERROR_NONE);
        return true;
    default:
        return false;
    }
}

void firmware_update_init(void)
{
    update = (firmware_update_t){.state = UPDATE_STATE_IDLE, .reported_gap = NO_REPORTED_GAP};
}

void firmware_update_handle(const uint8_t *frame, bool is_armed, void (*reply)(const uint8_t *frame))
{
    const uint8_t origin = frame[CRSF_OFFSET_ORIGIN];
    const uint8_t *payload = &frame[CRSF_OFFSET_EXTENDED_PAYLOAD];
    const uint8_t length = crsf_frame_extended_payload_length(frame);

    if (length == 0U)
    {
        return;
    }
    if (is_armed && payload[0] != REQUEST_QUERY)
    {
        send_status(origin, UPDATE_ERROR_ARMED, reply);
    }
    else if (execute(payload, length))
    {
        send_status(origin, update.error, reply);
    }
}

update_state_t firmware_update_state(void)
{
    return update.state;
}
