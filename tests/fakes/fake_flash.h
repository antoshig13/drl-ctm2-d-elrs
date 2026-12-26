/* The second flash block in memory, with the rules of the real one and power failures. */
#ifndef TESTS_FAKE_FLASH_H
#define TESTS_FAKE_FLASH_H

#include <stdint.h>

#define FAKE_FLASH_NEVER_FAILS (-1)

void fake_flash_reset(void);
uint8_t *fake_flash_at(uint32_t address);

/* The power fails after this many erased sectors and programmed words. */
void fake_flash_fail_after(int operations);
int fake_flash_erase_count(void);

#endif
