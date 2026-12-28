#include "storage/settings.h"

#include <stddef.h>
#include <string.h>

#include "config/flash_layout.h"
#include "drivers/flash.h"
#include "elrs/crc.h"

#define RECORD_MAGIC 0x34535243U /* "CRS4"; change it when settings_t changes */

/*
 * Older firmware stored fewer fields. The missing ones are zero in the record, which is right
 * for all of them: up to 1.0.3 the protocol was always CRSF, up to 1.0.6 there was no VTX, and
 * up to 1.3.2 the VTX was on after every start and the LEDs were not stored.
 */
#define RECORD_MAGIC_1_0_3 0x31535243U /* "CRS1" */
#define SETTINGS_SIZE_1_0_3 offsetof(settings_t, configured_fc_protocol)
#define RECORD_MAGIC_1_0_6 0x32535243U /* "CRS2" */
#define SETTINGS_SIZE_1_0_6 offsetof(settings_t, vtx_frequency_mhz)
#define RECORD_MAGIC_1_3_2 0x33535243U /* "CRS3" */
#define SETTINGS_SIZE_1_3_2 offsetof(settings_t, led_color)

#define RECORD_SIZE 64U
#define RECORDS_PER_SECTOR (FLASH_SECTOR_SIZE / RECORD_SIZE)
#define RECORD_COUNT (RECORDS_PER_SECTOR * FLASH_SETTINGS_SECTOR_COUNT)
#define NO_RECORD RECORD_COUNT

typedef struct
{
    uint32_t magic;
    uint32_t sequence;
    uint32_t crc; /* over sequence and settings */
    settings_t settings;
} record_content_t;

typedef union
{
    record_content_t content;
    uint8_t bytes[RECORD_SIZE];
} record_t;

_Static_assert(sizeof(record_t) == RECORD_SIZE, "settings must fit into a record");
_Static_assert(sizeof(settings_t) == offsetof(settings_t, is_led_off) + 1U, "settings must not have padding");

static uint32_t record_address(uint32_t index)
{
    return FLASH_SETTINGS_START + index * RECORD_SIZE;
}

static record_t read_record(uint32_t index)
{
    record_t record;

    flash_read(record_address(index), &record, sizeof(record));
    return record;
}

static uint32_t record_crc(const record_t *record, uint32_t settings_size)
{
    const uint32_t crc =
        crc32_update(0, (const uint8_t *)&record->content.sequence, sizeof(record->content.sequence));

    return crc32_update(crc, (const uint8_t *)&record->content.settings, settings_size);
}

static bool is_valid(const record_t *record)
{
    switch (record->content.magic)
    {
    case RECORD_MAGIC:
        return record->content.crc == record_crc(record, sizeof(settings_t));
    case RECORD_MAGIC_1_3_2:
        return record->content.crc == record_crc(record, SETTINGS_SIZE_1_3_2);
    case RECORD_MAGIC_1_0_6:
        return record->content.crc == record_crc(record, SETTINGS_SIZE_1_0_6);
    case RECORD_MAGIC_1_0_3:
        return record->content.crc == record_crc(record, SETTINGS_SIZE_1_0_3);
    default:
        return false;
    }
}

static bool is_erased(const record_t *record)
{
    for (uint32_t i = 0; i < RECORD_SIZE; i++)
    {
        if (record->bytes[i] != 0xFFU)
        {
            return false;
        }
    }
    return true;
}

static uint32_t find_newest(record_t *newest)
{
    uint32_t newest_index = NO_RECORD;

    for (uint32_t index = 0; index < RECORD_COUNT; index++)
    {
        const record_t record = read_record(index);

        if (is_valid(&record) &&
            (newest_index == NO_RECORD || record.content.sequence > newest->content.sequence))
        {
            *newest = record;
            newest_index = index;
        }
    }
    return newest_index;
}

settings_t settings_load(const settings_t *defaults)
{
    record_t newest;

    return find_newest(&newest) == NO_RECORD ? *defaults : newest.content.settings;
}

static uint32_t first_index_of_next_sector(uint32_t index)
{
    return (index / RECORDS_PER_SECTOR + 1U) % FLASH_SETTINGS_SECTOR_COUNT * RECORDS_PER_SECTOR;
}

/* The next erased record of the current sector, or the start of the freshly erased other sector. */
static uint32_t prepare_free_record(uint32_t newest_index)
{
    if (newest_index != NO_RECORD)
    {
        for (uint32_t index = newest_index + 1U; index % RECORDS_PER_SECTOR != 0U; index++)
        {
            const record_t record = read_record(index);

            if (is_erased(&record))
            {
                return index;
            }
        }
    }

    const uint32_t index = newest_index == NO_RECORD ? 0U : first_index_of_next_sector(newest_index);
    return flash_erase_sector(record_address(index)) ? index : NO_RECORD;
}

/* Clears padding, so that records can be compared and checked byte by byte. */
static record_t make_record(const settings_t *settings, uint32_t sequence)
{
    record_t record;

    memset(&record, 0, sizeof(record));
    record.content.magic = RECORD_MAGIC;
    record.content.sequence = sequence;
    record.content.settings = *settings;
    record.content.crc = record_crc(&record, sizeof(settings_t));
    return record;
}

bool settings_save(const settings_t *settings)
{
    record_t newest;
    const uint32_t newest_index = find_newest(&newest);
    const bool has_record = newest_index != NO_RECORD;

    if (has_record && memcmp(&newest.content.settings, settings, sizeof(*settings)) == 0)
    {
        return true;
    }

    const uint32_t index = prepare_free_record(newest_index);
    if (index == NO_RECORD)
    {
        return false;
    }

    const record_t record = make_record(settings, has_record ? newest.content.sequence + 1U : 1U);
    return flash_program(record_address(index), &record, sizeof(record));
}
