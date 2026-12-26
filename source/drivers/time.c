#include "drivers/time.h"

#include "board/interrupt_priorities.h"
#include "device/MK22F51212.h"
#include "drivers/clock.h"

/* PIT channel 0 divides the bus clock to 1 MHz, channel 1 counts its periods. */
#define PIT_PRESCALER 0U
#define PIT_MICROSECONDS 1U
#define BUS_CYCLES_PER_US ((CLOCK_BUS_HZ + 500000U) / 1000000U)

static volatile uint32_t milliseconds;

void time_init(void)
{
    SIM->SCGC6 |= SIM_SCGC6_PIT_MASK;
    PIT->MCR = PIT_MCR_FRZ_MASK; /* enabled, stopped while debugging */
    PIT->CHANNEL[PIT_MICROSECONDS].LDVAL = UINT32_MAX;
    PIT->CHANNEL[PIT_MICROSECONDS].TCTRL = PIT_TCTRL_CHN_MASK;
    PIT->CHANNEL[PIT_MICROSECONDS].TCTRL |= PIT_TCTRL_TEN_MASK;
    PIT->CHANNEL[PIT_PRESCALER].LDVAL = BUS_CYCLES_PER_US - 1U;
    PIT->CHANNEL[PIT_PRESCALER].TCTRL = PIT_TCTRL_TEN_MASK;

    (void)SysTick_Config(CLOCK_CORE_HZ / 1000U);
    NVIC_SetPriority(SysTick_IRQn, IRQ_PRIORITY_TIME);
}

uint32_t time_ms(void)
{
    return milliseconds;
}

uint32_t time_us(void)
{
    return UINT32_MAX - PIT->CHANNEL[PIT_MICROSECONDS].CVAL;
}

void time_delay_us(uint32_t duration_us)
{
    const uint32_t started_at = time_us();

    while (time_us() - started_at <= duration_us)
    {
    }
}

void SysTick_Handler(void)
{
    milliseconds++;
}
