#include "elrs/hopping.h"

typedef struct
{
    uint32_t first_frequency_hz;
    uint32_t last_frequency_hz;
    uint8_t channel_count;
} domain_plan_t;

static const domain_plan_t DOMAIN_PLANS[] = {
    [RF_DOMAIN_FCC915] = {903500000, 926900000, 40},
    [RF_DOMAIN_AU915] = {915500000, 926900000, 20},
};

/* The linear congruential generator that ELRS uses, so the sequences match. */
static uint32_t next_random(uint32_t *state)
{
    *state = (214013U * *state + 2531011U) % 2147483648U;
    return *state >> 16;
}

static uint8_t sync_channel(const hopping_t *hopping)
{
    return hopping->channel_count / 2U;
}

static uint32_t channel_frequency(const hopping_t *hopping, uint8_t channel)
{
    const uint32_t span = hopping->last_frequency_hz - hopping->first_frequency_hz;

    return hopping->first_frequency_hz + channel * (span / (hopping->channel_count - 1U));
}

/* Every block visits each channel once and starts with the sync channel. */
static void fill_ordered_blocks(hopping_t *hopping)
{
    for (uint16_t i = 0; i < hopping->sequence_length; i++)
    {
        const uint8_t channel = (uint8_t)(i % hopping->channel_count);

        if (channel == 0U)
        {
            hopping->sequence[i] = sync_channel(hopping);
        }
        else
        {
            hopping->sequence[i] = channel == sync_channel(hopping) ? 0U : channel;
        }
    }
}

static void shuffle_blocks(hopping_t *hopping, uint32_t seed)
{
    uint32_t random_state = seed;

    for (uint16_t i = 0; i < hopping->sequence_length; i++)
    {
        const uint8_t position_in_block = (uint8_t)(i % hopping->channel_count);

        if (position_in_block == 0U)
        {
            continue; /* the sync channel stays in place */
        }

        const uint32_t random_offset = next_random(&random_state) % (hopping->channel_count - 1U) + 1U;
        const uint32_t other = i - position_in_block + random_offset;
        const uint8_t channel = hopping->sequence[i];
        hopping->sequence[i] = hopping->sequence[other];
        hopping->sequence[other] = channel;
    }
}

void hopping_init(hopping_t *hopping, rf_domain_t domain, uint32_t seed)
{
    const domain_plan_t *plan = &DOMAIN_PLANS[domain];

    hopping->first_frequency_hz = plan->first_frequency_hz;
    hopping->last_frequency_hz = plan->last_frequency_hz;
    hopping->channel_count = plan->channel_count;
    hopping->sequence_length = (uint16_t)(HOPPING_SEQUENCE_CAPACITY / plan->channel_count * plan->channel_count);
    hopping->position = 0;
    fill_ordered_blocks(hopping);
    shuffle_blocks(hopping, seed);
}

uint32_t hopping_sync_frequency(const hopping_t *hopping)
{
    return channel_frequency(hopping, sync_channel(hopping));
}

uint32_t hopping_advance(hopping_t *hopping)
{
    hopping->position = (uint8_t)((hopping->position + 1U) % hopping->sequence_length);
    return channel_frequency(hopping, hopping->sequence[hopping->position]);
}

void hopping_set_position(hopping_t *hopping, uint8_t position)
{
    hopping->position = (uint8_t)(position % hopping->sequence_length);
}
