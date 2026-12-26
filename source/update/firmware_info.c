/* Placed by the linker script at FIRMWARE_INFO_OFFSET of the application. */
#include "config/firmware_version.h"
#include "update/firmware_image.h"

extern const uint8_t __application_image_size[]; /* the linker sets the address to the size */

__attribute__((section(".firmware_info"), used)) const firmware_info_t firmware_info = {
    .magic = FIRMWARE_INFO_MAGIC,
    .product_id = FIRMWARE_PRODUCT_ID,
    .flash_protection = FIRMWARE_INFO_NO_PROTECTION,
    .flash_security = FIRMWARE_INFO_NOT_SECURED,
    .version = FIRMWARE_VERSION_NUMBER,
    .image_size = (uint32_t)__application_image_size,
};
