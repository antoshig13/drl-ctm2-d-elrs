/*
 * What an application image looks like in flash, and how the application asks
 * the boot stage to install one. Shared by both.
 */
#ifndef UPDATE_FIRMWARE_IMAGE_H
#define UPDATE_FIRMWARE_IMAGE_H

#include <stdint.h>

#define FIRMWARE_INFO_MAGIC 0x4D545243U

#define FIRMWARE_INFO_NO_PROTECTION 0xFFFFFFFFU
#define FIRMWARE_INFO_NOT_SECURED 0xFFFFFFFEU

/* Marks images for this board, so that no other firmware can be installed by accident. */
#define FIRMWARE_PRODUCT_ID 0x43544D31U /* the letters "CTM1" */

/*
 * Found FIRMWARE_INFO_OFFSET bytes into every application image. If somebody
 * flashes an update image to address 0 by mistake, the chip takes these bytes
 * for its flash configuration. The two constants then keep it unlocked.
 */
typedef struct
{
    uint32_t magic;
    uint32_t product_id;
    uint32_t flash_protection; /* FIRMWARE_INFO_NO_PROTECTION */
    uint32_t flash_security;   /* FIRMWARE_INFO_NOT_SECURED */
    uint32_t version;
    uint32_t image_size;
} firmware_info_t;

#define INSTALL_REQUEST_MAGIC 0x54534E49U

/* Written to FLASH_INSTALL_REQUEST_START once a complete image is staged. */
typedef struct
{
    uint32_t magic;
    uint32_t image_size;
    uint32_t image_crc32;
    uint32_t inverted_size; /* guards against a half-written request */
} install_request_t;

#endif
