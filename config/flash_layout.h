/*
 * How the 512 KB of flash are divided. The linker script uses the same numbers.
 *
 * The flash consists of two 256 KB blocks. The boot stage and the application
 * live in the first one, everything that is written at run time in the second,
 * so the receiver keeps running while flash is erased or programmed.
 */
#ifndef FLASH_LAYOUT_H
#define FLASH_LAYOUT_H

#define FLASH_SECTOR_SIZE 0x800U

#define FLASH_BOOT_START 0x00000U
#define FLASH_BOOT_SIZE 0x04000U

#define FLASH_APPLICATION_START 0x04000U
#define FLASH_APPLICATION_SIZE 0x3C000U /* up to the end of the first block */

#define FLASH_STAGING_START 0x40000U /* a received update waits here */
#define FLASH_STAGING_SIZE FLASH_APPLICATION_SIZE

#define FLASH_INSTALL_REQUEST_START 0x7C000U /* tells the boot stage to install it */

#define FLASH_SETTINGS_START 0x7E000U
#define FLASH_SETTINGS_SECTOR_COUNT 2U

/* Position of firmware_info_t inside an application image. */
#define FIRMWARE_INFO_OFFSET 0x400U

#endif
