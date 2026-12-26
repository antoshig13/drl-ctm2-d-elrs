#include "fakes/fake_flash.h"

#include <string.h>

#include "check.h"
#include "config/flash_layout.h"
#include "drivers/flash.h"

#define BLOCK_START 0x40000U
#define BLOCK_SIZE 0x40000U

static uint8_t memory[BLOCK_SIZE];
static int operations_left = FAKE_FLASH_NEVER_FAILS;
static int erase_count;

void fake_flash_reset(void)
{
    memset(memory, 0xFF, sizeof(memory));
    operations_left = FAKE_FLASH_NEVER_FAILS;
    erase_count = 0;
}

uint8_t *fake_flash_at(uint32_t address)
{
    CHECK(address >= BLOCK_START && address < BLOCK_START + BLOCK_SIZE);
    return &memory[address - BLOCK_START];
}

void fake_flash_fail_after(int operations)
{
    operations_left = operations;
}

int fake_flash_erase_count(void)
{
    return erase_count;
}

static bool has_power(void)
{
    if (operations_left == 0)
    {
        return false;
    }
    operations_left -= operations_left > 0;
    return true;
}

bool flash_erase_sector(uint32_t address)
{
    CHECK_EQUAL(0, address % FLASH_SECTOR_SIZE);
    if (!has_power())
    {
        return false;
    }
    memset(fake_flash_at(address), 0xFF, FLASH_SECTOR_SIZE);
    erase_count++;
    return true;
}

bool flash_program(uint32_t address, const void *data, uint32_t length)
{
    const uint8_t *bytes = data;

    CHECK_EQUAL(0, address % FLASH_PROGRAM_UNIT);
    CHECK_EQUAL(0, length % FLASH_PROGRAM_UNIT);
    for (uint32_t i = 0; i < length; i += FLASH_PROGRAM_UNIT)
    {
        uint8_t *word = fake_flash_at(address + i);

        if (!has_power())
        {
            return false;
        }
        for (uint32_t byte = 0; byte < FLASH_PROGRAM_UNIT; byte++)
        {
            CHECK_EQUAL(0xFF, word[byte]); /* each word may be programmed only once */
            word[byte] = bytes[i + byte];
        }
    }
    return true;
}

void flash_read(uint32_t address, void *data, uint32_t length)
{
    memcpy(data, fake_flash_at(address), length);
}
