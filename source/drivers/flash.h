/*
 * Erasing and programming of flash. Only for addresses in the second 256 KB
 * block, because the code runs from the first one.
 */
#ifndef DRIVERS_FLASH_H
#define DRIVERS_FLASH_H

#include <stdbool.h>
#include <stdint.h>

#define FLASH_PROGRAM_UNIT 4U

bool flash_erase_sector(uint32_t address);

/* Address and length must be multiples of FLASH_PROGRAM_UNIT, the area must be erased. */
bool flash_program(uint32_t address, const void *data, uint32_t length);

void flash_read(uint32_t address, void *data, uint32_t length);

#endif
