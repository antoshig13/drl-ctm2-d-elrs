/*
 * Wiring of the DRL CTM2-D receiver. This is the only file with pin
 * numbers; adapt it to use the firmware on a different board.
 */
#ifndef BOARD_PINS_H
#define BOARD_PINS_H

#include "device/MK22F51212.h"

typedef struct
{
    PORT_Type *port;
    GPIO_Type *gpio;
    uint8_t number;
} board_pin_t;

/* Pin functions, selected with the MUX field of PORTx_PCRn. */
#define PIN_FUNCTION_GPIO 1U
#define PIN_FUNCTION_ALT2 2U
#define PIN_FUNCTION_ALT3 3U

/* SX1262 on SPI0 */
#define PIN_RADIO_CS ((board_pin_t){PORTA, GPIOA, 14})
#define PIN_RADIO_SCK ((board_pin_t){PORTA, GPIOA, 15})
#define PIN_RADIO_MOSI ((board_pin_t){PORTA, GPIOA, 16})
#define PIN_RADIO_MISO ((board_pin_t){PORTA, GPIOA, 17})
#define PIN_RADIO_RESET ((board_pin_t){PORTA, GPIOA, 13})
#define PIN_RADIO_BUSY ((board_pin_t){PORTB, GPIOB, 18})
#define PIN_RADIO_DIO1 ((board_pin_t){PORTD, GPIOD, 1})
#define RADIO_DIO1_IRQ PORTD_IRQn
#define RADIO_SPI_FUNCTION PIN_FUNCTION_ALT2

/*
 * Flight controller: LPUART0 transmits through an inverter. With CRSF, UART0 receives on its TX
 * pin. With SBUS, which has no way back, the same UART talks to the EC instead.
 */
#define PIN_FC_TX ((board_pin_t){PORTC, GPIOC, 17})
#define PIN_FC_RX ((board_pin_t){PORTD, GPIOD, 7})
#define FC_UART_FUNCTION PIN_FUNCTION_ALT3

/* The inverter between PTC17 and the flight controller. Set to 0 if you bypass it. */
#define FC_TX_HAS_INVERTER 1

/* Tells that chip to invert. The original firmware holds it high for SBUS. */
#define PIN_FC_TX_INVERT ((board_pin_t){PORTD, GPIOD, 5})

/*
 * EC on the flight controller board, UART0: PTD7 goes to PB13 of the EC and PTD6 to PB12.
 * The original firmware drives PTB19 high while it transmits. What it does is not known.
 */
#define PIN_EC_TX ((board_pin_t){PORTD, GPIOD, 7})
#define PIN_EC_RX ((board_pin_t){PORTD, GPIOD, 6})
#define PIN_EC_TX_ACTIVE ((board_pin_t){PORTB, GPIOB, 19})
#define EC_UART_FUNCTION PIN_FUNCTION_ALT3

/*
 * Video transmitter on UART2: PTD3 (ball C6) to RB10 of the dsPIC, PTD2 (ball A6) to RB11.
 * PTC2 (ball C2) high switches the VTX off. The original firmware holds it low from its start.
 */
#define PIN_VTX_OFF ((board_pin_t){PORTC, GPIOC, 2})
#define PIN_VTX_TX ((board_pin_t){PORTD, GPIOD, 3})
#define PIN_VTX_RX ((board_pin_t){PORTD, GPIOD, 2})
#define VTX_UART_FUNCTION PIN_FUNCTION_ALT3

/* Debug console on UART1 */
#define PIN_CONSOLE_RX ((board_pin_t){PORTC, GPIOC, 3})
#define PIN_CONSOLE_TX ((board_pin_t){PORTC, GPIOC, 4})
#define CONSOLE_UART_FUNCTION PIN_FUNCTION_ALT3

/* LEDs. Set to 1 if they are on when the pin is low. */
#define LEDS_ARE_ACTIVE_LOW 0
#define PIN_LED_GREEN ((board_pin_t){PORTA, GPIOA, 12})
#define PIN_LED_ORANGE ((board_pin_t){PORTB, GPIOB, 10})
#define PIN_LED_BLUE ((board_pin_t){PORTB, GPIOB, 11})
#define PIN_LED_RED ((board_pin_t){PORTB, GPIOB, 16})

#endif
