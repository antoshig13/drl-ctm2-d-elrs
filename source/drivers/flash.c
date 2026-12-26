#include "drivers/flash.h"

#include <string.h>

#include "device/MK22F51212.h"

#define COMMAND_PROGRAM_LONGWORD 0x06U
#define COMMAND_ERASE_SECTOR 0x09U
#define ERROR_FLAGS (FTFA_FSTAT_ACCERR_MASK | FTFA_FSTAT_FPVIOL_MASK | FTFA_FSTAT_RDCOLERR_MASK)

/* The command registers, seen as 32-bit words: command and address, then the data. */
#define COMMAND_WORD (*(volatile uint32_t *)&FTFA->FCCOB3)
#define DATA_WORD (*(volatile uint32_t *)&FTFA->FCCOB7)

static void wait_until_idle(void)
{
    while ((FTFA->FSTAT & FTFA_FSTAT_CCIF_MASK) == 0U)
    {
    }
}

static void prepare(uint32_t command, uint32_t address)
{
    wait_until_idle();
    FTFA->FSTAT = ERROR_FLAGS; /* a set error flag would block the command */
    COMMAND_WORD = (command << 24) | address;
}

static bool execute(void)
{
    FTFA->FSTAT = FTFA_FSTAT_CCIF_MASK; /* writing one starts the command */
    wait_until_idle();
    return (FTFA->FSTAT & (ERROR_FLAGS | FTFA_FSTAT_MGSTAT0_MASK)) == 0U;
}

/* Otherwise reads could still return the old contents. */
static void invalidate_cache(void)
{
    FMC->PFB0CR |= FMC_PFB0CR_CINV_WAY_MASK | FMC_PFB0CR_S_B_INV_MASK;
    __DSB();
    __ISB();
}

bool flash_erase_sector(uint32_t address)
{
    prepare(COMMAND_ERASE_SECTOR, address);
    const bool is_erased = execute();
    invalidate_cache();
    return is_erased;
}

bool flash_program(uint32_t address, const void *data, uint32_t length)
{
    const uint8_t *bytes = data;
    bool is_programmed = true;

    for (uint32_t offset = 0; offset < length && is_programmed; offset += FLASH_PROGRAM_UNIT)
    {
        uint32_t word;

        memcpy(&word, &bytes[offset], sizeof(word));
        prepare(COMMAND_PROGRAM_LONGWORD, address + offset);
        DATA_WORD = word;
        is_programmed = execute();
    }
    invalidate_cache();
    return is_programmed && memcmp((const void *)address, data, length) == 0;
}

void flash_read(uint32_t address, void *data, uint32_t length)
{
    memcpy(data, (const void *)address, length);
}
