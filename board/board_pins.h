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

/* Flight controller: LPUART0 transmits through an inverter, UART0 receives on its TX pin. */
#define PIN_FC_TX ((board_pin_t){PORTC, GPIOC, 17})
#define PIN_FC_RX ((board_pin_t){PORTD, GPIOD, 7})
#define FC_UART_FUNCTION PIN_FUNCTION_ALT3

/* The inverter between PTC17 and the flight controller. Set to 0 if you bypass it. */
#define FC_TX_HAS_INVERTER 1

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
