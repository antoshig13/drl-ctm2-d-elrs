#include "fakes/fake_uart_port.h"

#include <string.h>

#define CAPACITY 4096U

typedef struct
{
    bool is_open;
    uint32_t baud_rate;
    uint8_t sent[CAPACITY];
    size_t sent_length;
    uint8_t received[CAPACITY];
    size_t received_length;
} fake_port_t;

static fake_port_t ports[UART_PORT_COUNT];

void fake_uart_reset(void)
{
    memset(ports, 0, sizeof(ports));
}

bool fake_uart_is_open(uart_port_id_t id)
{
    return ports[id].is_open;
}

uint32_t fake_uart_baud_rate(uart_port_id_t id)
{
    return ports[id].baud_rate;
}

static size_t take(uint8_t *queue, size_t *queued, uint8_t *data, size_t capacity)
{
    const size_t length = *queued < capacity ? *queued : capacity;

    memcpy(data, queue, length);
    *queued -= length;
    memmove(queue, &queue[length], *queued);
    return length;
}

static void put(uint8_t *queue, size_t *queued, const void *data, size_t length)
{
    if (*queued + length <= CAPACITY)
    {
        memcpy(&queue[*queued], data, length);
        *queued += length;
    }
}

size_t fake_uart_take_sent(uart_port_id_t id, uint8_t *data, size_t capacity)
{
    return take(ports[id].sent, &ports[id].sent_length, data, capacity);
}

void fake_uart_receive(uart_port_id_t id, const void *data, size_t length)
{
    put(ports[id].received, &ports[id].received_length, data, length);
}

void uart_port_open(uart_port_id_t id, const uart_port_config_t *config)
{
    ports[id].is_open = true;
    ports[id].baud_rate = config->baud_rate;
}

bool uart_port_write(uart_port_id_t id, const uint8_t *data, size_t length)
{
    put(ports[id].sent, &ports[id].sent_length, data, length);
    return true;
}

bool uart_port_read(uart_port_id_t id, uint8_t *byte)
{
    return take(ports[id].received, &ports[id].received_length, byte, 1) == 1U;
}

void uart_port_set_receive_inversion(uart_port_id_t id, bool is_inverted)
{
    (void)id;
    (void)is_inverted;
}
