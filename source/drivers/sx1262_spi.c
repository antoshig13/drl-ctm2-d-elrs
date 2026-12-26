#include "drivers/sx1262_spi.h"

#include <stddef.h>

#include "drivers/pin.h"
#include "drivers/time.h"

#define OPCODE_WRITE_REGISTER 0x0DU
#define OPCODE_READ_REGISTER 0x1DU
#define OPCODE_WRITE_BUFFER 0x0EU
#define OPCODE_READ_BUFFER 0x1EU

#define RESET_PULSE_US 200U
#define RESET_RECOVERY_US 5000U

/* The longest operation is the calibration including the start of the TCXO, about 10 ms. */
#define BUSY_TIMEOUT_US 25000U

/* BUSY rises up to 600 ns after the end of a command. */
#define BUSY_SETUP_US 1U

void sx1262_spi_init(void)
{
    pin_make_output(PIN_RADIO_CS, true);
    pin_make_output(PIN_RADIO_RESET, true);
    pin_make_input(PIN_RADIO_BUSY);
    pin_make_input(PIN_RADIO_DIO1);
    pin_set_function(PIN_RADIO_SCK, RADIO_SPI_FUNCTION);
    pin_set_function(PIN_RADIO_MOSI, RADIO_SPI_FUNCTION);
    pin_set_function(PIN_RADIO_MISO, RADIO_SPI_FUNCTION);

    SIM->SCGC6 |= SIM_SCGC6_SPI0_MASK;
    SPI0->MCR = SPI_MCR_MSTR_MASK | SPI_MCR_HALT_MASK | SPI_MCR_CLR_RXF_MASK | SPI_MCR_CLR_TXF_MASK;
    /* 8 bits, mode 0, most significant bit first, 36 MHz / 2 / 2 = 9 MHz */
    SPI0->CTAR[0] = SPI_CTAR_FMSZ(7) | SPI_CTAR_PBR(0) | SPI_CTAR_BR(0);
    SPI0->MCR &= ~SPI_MCR_HALT_MASK;
}

void sx1262_reset(void)
{
    pin_write(PIN_RADIO_RESET, false);
    time_delay_us(RESET_PULSE_US);
    pin_write(PIN_RADIO_RESET, true);
    time_delay_us(RESET_RECOVERY_US);
}

static uint8_t exchange(uint8_t byte)
{
    SPI0->SR = SPI_SR_RFDF_MASK;
    SPI0->PUSHR = byte;
    while ((SPI0->SR & SPI_SR_RFDF_MASK) == 0U)
    {
    }
    return (uint8_t)SPI0->POPR;
}

/* Gives up after a while, so that a broken radio does not block the receiver. */
static void wait_until_ready(void)
{
    const uint32_t started_at = time_us();

    while (pin_read(PIN_RADIO_BUSY) && time_us() - started_at < BUSY_TIMEOUT_US)
    {
    }
}

static void begin_transfer(void)
{
    wait_until_ready();
    pin_write(PIN_RADIO_CS, false);
}

static void end_transfer(void)
{
    pin_write(PIN_RADIO_CS, true);
    time_delay_us(BUSY_SETUP_US);
}

static void send_bytes(const uint8_t *data, uint8_t length)
{
    for (uint8_t i = 0; i < length; i++)
    {
        (void)exchange(data[i]);
    }
}

static uint8_t last_status;

/* The radio sends a status byte before the data. */
static void receive_bytes(uint8_t *data, uint8_t length)
{
    last_status = exchange(0);
    for (uint8_t i = 0; i < length; i++)
    {
        data[i] = exchange(0);
    }
}

void sx1262_write_command(uint8_t opcode, const uint8_t *parameters, uint8_t length)
{
    begin_transfer();
    (void)exchange(opcode);
    send_bytes(parameters, length);
    end_transfer();
}

void sx1262_read_command(uint8_t opcode, uint8_t *response, uint8_t length)
{
    begin_transfer();
    (void)exchange(opcode);
    receive_bytes(response, length);
    end_transfer();
}

void sx1262_write_register(uint16_t address, uint8_t value)
{
    const uint8_t parameters[] = {(uint8_t)(address >> 8), (uint8_t)address, value};

    sx1262_write_command(OPCODE_WRITE_REGISTER, parameters, sizeof(parameters));
}

uint8_t sx1262_read_register(uint16_t address)
{
    const uint8_t header[] = {OPCODE_READ_REGISTER, (uint8_t)(address >> 8), (uint8_t)address};
    uint8_t value;

    begin_transfer();
    send_bytes(header, sizeof(header));
    receive_bytes(&value, sizeof(value));
    end_transfer();
    return value;
}

void sx1262_write_buffer(uint8_t offset, const uint8_t *data, uint8_t length)
{
    begin_transfer();
    (void)exchange(OPCODE_WRITE_BUFFER);
    (void)exchange(offset);
    send_bytes(data, length);
    end_transfer();
}

void sx1262_read_buffer(uint8_t offset, uint8_t *data, uint8_t length)
{
    begin_transfer();
    (void)exchange(OPCODE_READ_BUFFER);
    (void)exchange(offset);
    receive_bytes(data, length);
    end_transfer();
}

uint8_t sx1262_last_status(void)
{
    return last_status;
}
