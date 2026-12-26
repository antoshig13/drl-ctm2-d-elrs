/* Command level access to the SX1262. Every function waits until the radio is ready. */
#ifndef DRIVERS_SX1262_SPI_H
#define DRIVERS_SX1262_SPI_H

#include <stdint.h>

void sx1262_spi_init(void);
void sx1262_reset(void);

void sx1262_write_command(uint8_t opcode, const uint8_t *parameters, uint8_t length);
void sx1262_read_command(uint8_t opcode, uint8_t *response, uint8_t length);
void sx1262_write_register(uint16_t address, uint8_t value);
uint8_t sx1262_read_register(uint16_t address);
void sx1262_write_buffer(uint8_t offset, const uint8_t *data, uint8_t length);
void sx1262_read_buffer(uint8_t offset, uint8_t *data, uint8_t length);

/* The mode and command result that came with the last read. */
uint8_t sx1262_last_status(void);

#endif
