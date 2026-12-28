/* Stored settings and firmware updates on a fake flash, including power failures. */
#include <stddef.h>
#include <string.h>

#include "check.h"
#include "config/flash_layout.h"
#include "crsf/crsf_frame.h"
#include "drivers/flash.h"
#include "elrs/crc.h"
#include "fakes/fake_flash.h"
#include "storage/settings.h"
#include "update/firmware_image.h"
#include "update/firmware_update.h"

/* ---------------------------------------------------------------- settings */

static const settings_t DEFAULTS = {.model_id = 0xFF, .telemetry_power_dbm = 14};

static settings_t settings_number(int number)
{
    settings_t settings = DEFAULTS;

    settings.uid.bytes[4] = (uint8_t)(number >> 8);
    settings.uid.bytes[5] = (uint8_t)number;
    return settings;
}

static bool are_equal(settings_t a, settings_t b)
{
    return memcmp(&a, &b, sizeof(a)) == 0;
}

static void test_settings_default_when_empty(void)
{
    fake_flash_reset();
    CHECK(are_equal(DEFAULTS, settings_load(&DEFAULTS)));
}

static void test_settings_survive_many_saves(void)
{
    fake_flash_reset();
    for (int i = 0; i < 1000; i++)
    {
        const settings_t settings = settings_number(i);

        CHECK(settings_save(&settings));
        CHECK(settings_save(&settings)); /* saving the same again writes nothing */
        CHECK(are_equal(settings, settings_load(&DEFAULTS)));
    }
    CHECK(fake_flash_erase_count() <= 1000 / 32 + 1);
}

static void test_settings_survive_power_failure(void)
{
    for (int count = 0; count < 70; count++)
    {
        for (int operations = 0; operations < 18; operations++)
        {
            fake_flash_reset();
            for (int i = 0; i <= count; i++)
            {
                const settings_t settings = settings_number(i);
                CHECK(settings_save(&settings));
            }
            const settings_t next = settings_number(count + 1);

            fake_flash_fail_after(operations);
            const bool is_saved = settings_save(&next);
            fake_flash_fail_after(FAKE_FLASH_NEVER_FAILS);

            const settings_t loaded = settings_load(&DEFAULTS);
            CHECK(are_equal(loaded, next) || (!is_saved && are_equal(loaded, settings_number(count))));
            CHECK(settings_save(&next));
            CHECK(are_equal(next, settings_load(&DEFAULTS)));
        }
    }
}

/* The binding must not get lost when a receiver with older firmware is updated. */
static void check_settings_of_old_firmware(uint32_t magic, uint32_t old_size)
{
    const settings_t old = settings_number(1234);
    const settings_t new = settings_number(1235);
    uint32_t record[16] = {magic, 7};

    memcpy(&record[3], &old, old_size);
    record[2] = crc32_update(crc32_update(0, (const uint8_t *)&record[1], 4), (const uint8_t *)&record[3], old_size);
    fake_flash_reset();
    CHECK(flash_erase_sector(FLASH_SETTINGS_START));
    CHECK(flash_program(FLASH_SETTINGS_START, record, sizeof(record)));

    CHECK(are_equal(old, settings_load(&DEFAULTS)));
    CHECK(settings_save(&new));
    CHECK(are_equal(new, settings_load(&DEFAULTS)));
}

static void test_settings_of_old_firmware(void)
{
    check_settings_of_old_firmware(0x31535243U, 17); /* up to 1.0.3 */
    check_settings_of_old_firmware(0x32535243U, 18); /* up to 1.0.6 */
    check_settings_of_old_firmware(0x33535243U, 22); /* up to 1.3.2 */
}

/* ---------------------------------------------------------------- updates */

#define IMAGE_SIZE 20004U

static uint8_t image[IMAGE_SIZE];
static struct
{
    int count;
    uint8_t state;
    uint16_t next_block;
    uint8_t error;
} answer;

static void on_reply(const uint8_t *frame)
{
    CHECK(crsf_frame_is_valid(frame, CRSF_MAX_FRAME_SIZE));
    CHECK_EQUAL(CRSF_TYPE_PRIVATE, frame[CRSF_OFFSET_TYPE]);
    CHECK_EQUAL(CRSF_ADDRESS_LUA_SCRIPT, frame[CRSF_OFFSET_DESTINATION]);
    const uint8_t *payload = &frame[CRSF_OFFSET_EXTENDED_PAYLOAD];
    CHECK_EQUAL(0x80, payload[0]);
    answer.count++;
    answer.state = payload[1];
    answer.next_block = (uint16_t)(payload[2] | payload[3] << 8);
    answer.error = payload[4];
}

static void request(const uint8_t *payload, uint8_t length, bool is_armed)
{
    uint8_t frame[CRSF_MAX_FRAME_SIZE];

    crsf_frame_build_extended(frame, CRSF_TYPE_PRIVATE, CRSF_ADDRESS_RECEIVER, CRSF_ADDRESS_LUA_SCRIPT,
                              payload, length);
    firmware_update_handle(frame, is_armed, on_reply);
}

static void put_u32(uint8_t *bytes, uint32_t value)
{
    for (int i = 0; i < 4; i++)
    {
        bytes[i] = (uint8_t)(value >> (8 * i));
    }
}

static void request_begin(uint32_t size, uint32_t crc)
{
    uint8_t payload[9] = {0x01};

    put_u32(&payload[1], size);
    put_u32(&payload[5], crc);
    request(payload, sizeof(payload), false);
}

static void request_block(unsigned block)
{
    const uint32_t offset = block * FIRMWARE_UPDATE_BLOCK_SIZE;
    const uint32_t remaining = IMAGE_SIZE - offset;
    const uint8_t length = remaining < FIRMWARE_UPDATE_BLOCK_SIZE ? (uint8_t)remaining : FIRMWARE_UPDATE_BLOCK_SIZE;
    uint8_t payload[51] = {0x02, (uint8_t)block, (uint8_t)(block >> 8)};

    memcpy(&payload[3], &image[offset], length);
    request(payload, length + 3, false);
}

static void request_opcode(uint8_t opcode)
{
    request(&opcode, 1, false);
}

static void prepare_image(uint32_t product_id)
{
    const firmware_info_t info = {FIRMWARE_INFO_MAGIC, product_id, FIRMWARE_INFO_NO_PROTECTION,
                                  FIRMWARE_INFO_NOT_SECURED, 1, IMAGE_SIZE};

    for (unsigned i = 0; i < IMAGE_SIZE; i++)
    {
        image[i] = (uint8_t)(rand() >> 5);
    }
    memcpy(&image[FIRMWARE_INFO_OFFSET], &info, sizeof(info));
    fake_flash_reset();
    memset(fake_flash_at(FLASH_STAGING_START), 0x5A, FLASH_STAGING_SIZE); /* an older update */
    firmware_update_init();
    memset(&answer, 0, sizeof(answer));
}

/* Sends every block, some twice, in order, with gaps, like a sender that loses packets. */
static void send_all_blocks(void)
{
    int limit = 100000;

    while (answer.next_block * FIRMWARE_UPDATE_BLOCK_SIZE < IMAGE_SIZE && limit-- > 0)
    {
        const unsigned skip = rand() % 10 == 0;
        const unsigned block = answer.next_block + skip;

        if (block * FIRMWARE_UPDATE_BLOCK_SIZE < IMAGE_SIZE)
        {
            request_block(block);
        }
        if (rand() % 10 == 0 && answer.next_block > 0)
        {
            request_block(answer.next_block - 1U);
        }
    }
    CHECK(limit > 0);
}

static void test_update_is_staged(void)
{
    const install_request_t *install = (const install_request_t *)fake_flash_at(FLASH_INSTALL_REQUEST_START);

    prepare_image(FIRMWARE_PRODUCT_ID);
    const uint32_t crc = crc32_update(0, image, IMAGE_SIZE);
    request_begin(IMAGE_SIZE, crc);
    CHECK_EQUAL(UPDATE_STATE_RECEIVING, answer.state);
    request_opcode(0x03);
    CHECK_EQUAL(UPDATE_ERROR_INCOMPLETE, answer.error);
    send_all_blocks();
    request_opcode(0x03);
    CHECK_EQUAL(UPDATE_STATE_READY_TO_INSTALL, answer.state);
    CHECK_EQUAL(UPDATE_ERROR_NONE, answer.error);
    CHECK_EQUAL(UPDATE_STATE_READY_TO_INSTALL, firmware_update_state());
    CHECK(memcmp(fake_flash_at(FLASH_STAGING_START), image, IMAGE_SIZE) == 0);
    CHECK_EQUAL(INSTALL_REQUEST_MAGIC, install->magic);
    CHECK_EQUAL(IMAGE_SIZE, install->image_size);
    CHECK_EQUAL(~IMAGE_SIZE, install->inverted_size);
    CHECK_EQUAL(crc, install->image_crc32);
}

static void test_update_refuses_bad_images(void)
{
    prepare_image(FIRMWARE_PRODUCT_ID);
    request_begin(IMAGE_SIZE, 12345);
    send_all_blocks();
    request_opcode(0x03);
    CHECK_EQUAL(UPDATE_ERROR_BAD_CHECKSUM, answer.error);
    CHECK_EQUAL(UPDATE_STATE_IDLE, answer.state);
    CHECK_EQUAL(0xFF, *fake_flash_at(FLASH_INSTALL_REQUEST_START));

    prepare_image(FIRMWARE_PRODUCT_ID + 1);
    request_begin(IMAGE_SIZE, crc32_update(0, image, IMAGE_SIZE));
    send_all_blocks();
    request_opcode(0x03);
    CHECK_EQUAL(UPDATE_ERROR_WRONG_PRODUCT, answer.error);

    request_begin(FLASH_STAGING_SIZE + 4U, 0);
    CHECK_EQUAL(UPDATE_ERROR_BAD_SIZE, answer.error);
    request_begin(IMAGE_SIZE + 1U, 0);
    CHECK_EQUAL(UPDATE_ERROR_BAD_SIZE, answer.error);
}

static void test_update_refused_while_armed(void)
{
    uint8_t payload[9] = {0x01, 0x00, 0x40};

    prepare_image(FIRMWARE_PRODUCT_ID);
    request(payload, sizeof(payload), true);
    CHECK_EQUAL(UPDATE_ERROR_ARMED, answer.error);
    CHECK_EQUAL(UPDATE_STATE_IDLE, firmware_update_state());
    CHECK_EQUAL(0, fake_flash_erase_count());
}

static void test_update_reports_flash_errors(void)
{
    prepare_image(FIRMWARE_PRODUCT_ID);
    request_begin(IMAGE_SIZE, 1);
    fake_flash_fail_after(3);
    request_block(0);
    CHECK_EQUAL(UPDATE_ERROR_FLASH, answer.error);
    CHECK_EQUAL(UPDATE_STATE_IDLE, answer.state);
}

/* Random requests must neither crash nor start an installation. */
static void test_update_survives_garbage(void)
{
    prepare_image(FIRMWARE_PRODUCT_ID);
    for (int i = 0; i < 200000; i++)
    {
        uint8_t payload[58];
        const uint8_t length = (uint8_t)(rand() % 59);

        for (unsigned byte = 0; byte < sizeof(payload); byte++)
        {
            payload[byte] = (uint8_t)(rand() >> 6);
        }
        payload[0] = (uint8_t)(rand() % 7);
        payload[2] = payload[4] = 0;
        request(payload, length, false);
    }
    CHECK(firmware_update_state() != UPDATE_STATE_READY_TO_INSTALL);
}

int main(void)
{
    srand(1);
    RUN(test_settings_default_when_empty);
    RUN(test_settings_survive_many_saves);
    RUN(test_settings_survive_power_failure);
    RUN(test_settings_of_old_firmware);
    RUN(test_update_is_staged);
    RUN(test_update_refuses_bad_images);
    RUN(test_update_refused_while_armed);
    RUN(test_update_reports_flash_errors);
    RUN(test_update_survives_garbage);
    return 0;
}
