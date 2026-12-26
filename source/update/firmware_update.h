/*
 * Receives a new firmware image over the ELRS radio link.
 *
 * The image arrives in CRSF frames of type CRSF_TYPE_FIRMWARE_UPDATE and is
 * collected in the staging area while the receiver keeps working. Once complete
 * and verified, the receiver restarts and the boot stage installs it.
 *
 * Requests (payload of the frame, numbers are little endian):
 *   BEGIN  0x01, image size u32, crc32 u32
 *   DATA   0x02, block index u16, up to 48 bytes; only the last block may be shorter
 *   END    0x03
 *   QUERY  0x04
 *   ABORT  0x05
 *
 * Every request is answered, except DATA blocks that are not the expected one,
 * which are only reported once per gap:
 *   STATUS 0x80, state, next expected block u16, error
 */
#ifndef UPDATE_FIRMWARE_UPDATE_H
#define UPDATE_FIRMWARE_UPDATE_H

#include <stdbool.h>
#include <stdint.h>

#define FIRMWARE_UPDATE_BLOCK_SIZE 48U

typedef enum
{
    UPDATE_STATE_IDLE = 0,
    UPDATE_STATE_RECEIVING = 1,
    UPDATE_STATE_READY_TO_INSTALL = 2,
} update_state_t;

typedef enum
{
    UPDATE_ERROR_NONE = 0,
    UPDATE_ERROR_ARMED = 1,         /* refused while the model is armed */
    UPDATE_ERROR_BAD_SIZE = 2,
    UPDATE_ERROR_FLASH = 3,
    UPDATE_ERROR_BAD_CHECKSUM = 4,
    UPDATE_ERROR_WRONG_PRODUCT = 5, /* the image is not for this receiver */
    UPDATE_ERROR_INCOMPLETE = 6,
} update_error_t;

void firmware_update_init(void);

/* Answers through reply(). Nothing is written while the model is armed. */
void firmware_update_handle(const uint8_t *frame, bool is_armed, void (*reply)(const uint8_t *frame));

update_state_t firmware_update_state(void);

#endif
