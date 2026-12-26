#include "drivers/reference_clock.h"

#include <stdlib.h>

#include "device/MK22F51212.h"
#include "drivers/critical_section.h"
#include "drivers/time.h"

#define MILLION 1000000

#define PIN_EXTAL0 18U
#define PIN_XTAL0 19U
#define FUNCTION_OSCILLATOR 0U
#define FUNCTION_GPIO 1U

#define OSC_RANGE_8_TO_32_MHZ 2U
#define OSC_DIVIDE_BY_2 1U /* the timer takes 25 MHz at most */
#define TIMER_CLOCK_OSCERCLK 3U
#define TIMER_DIVIDE_BY_64 5U

/* 32 MHz / 2 / 64, or twice that if the timer gets the oscillator undivided. */
#define US_PER_TICK 4U
#define US_PER_TICK_UNDIVIDED 2U

/* The 16 bit timer wraps around after 131 ms at the higher speed. */
#define MEASUREMENT_US 100000U
#define LONGEST_MEASUREMENT_US 125000U

/* The internal oscillator is better than this. */
#define MAX_ERROR_PPM 30000
#define MAX_CHANGE_PPM 300

#define MISSES_PER_INPUT_MODE 5U
#define MISSES_TO_GIVE_UP 20U

typedef struct
{
    reference_clock_state_t state;
    uint32_t started_at_us;
    uint16_t first_tick;
    bool has_previous_error;
    int32_t error_ppm;
    uint8_t misses;
} reference_clock_t;

static reference_clock_t reference;

static void set_pin_function(uint32_t function)
{
    PORTA->PCR[PIN_EXTAL0] = PORT_PCR_MUX(function);
    PORTA->PCR[PIN_XTAL0] = PORT_PCR_MUX(function);
}

/* The input either takes logic levels, or amplifies a small sine wave as it does for a crystal. */
static void set_input_mode(bool is_amplifying)
{
    const uint8_t others = MCG->C2 & (uint8_t)~(MCG_C2_RANGE_MASK | MCG_C2_HGO_MASK | MCG_C2_EREFS_MASK);

    OSC->CR = 0;
    MCG->C2 = (uint8_t)(others | MCG_C2_RANGE(OSC_RANGE_8_TO_32_MHZ) | MCG_C2_EREFS(is_amplifying));
    OSC->CR = OSC_CR_ERCLKEN_MASK;
}

static void start_timer(void)
{
    LPTMR0->CSR = 0;
    LPTMR0->PSR = LPTMR_PSR_PCS(TIMER_CLOCK_OSCERCLK) | LPTMR_PSR_PRESCALE(TIMER_DIVIDE_BY_64);
    LPTMR0->CSR = LPTMR_CSR_TFC_MASK | LPTMR_CSR_TEN_MASK;
}

static uint16_t read_timer(void)
{
    LPTMR0->CNR = 0; /* a write latches the count for reading */
    return (uint16_t)LPTMR0->CNR;
}

static void start_measurement(uint32_t now_us, uint16_t tick)
{
    reference.started_at_us = now_us;
    reference.first_tick = tick;
}

void reference_clock_start(void)
{
    SIM->SCGC5 |= SIM_SCGC5_LPTMR_MASK | SIM_SCGC5_PORTA_MASK;
    set_pin_function(FUNCTION_OSCILLATOR);
    OSC->DIV = OSC_DIV_ERPS(OSC_DIVIDE_BY_2);
    set_input_mode(false);
    start_timer();
    reference = (reference_clock_t){.state = REFERENCE_CLOCK_SEARCHING};
    start_measurement(time_us(), read_timer());
}

static void give_up(void)
{
    LPTMR0->CSR = 0;
    OSC->CR = 0;
    set_pin_function(FUNCTION_GPIO);
    reference.state = REFERENCE_CLOCK_OFF;
}

static bool calculate_error(uint32_t elapsed_us, uint32_t reference_us, int32_t *error_ppm)
{
    if (reference_us == 0U)
    {
        return false;
    }
    *error_ppm = (int32_t)(((int64_t)elapsed_us - reference_us) * MILLION / reference_us);
    return abs(*error_ppm) <= MAX_ERROR_PPM;
}

static void add_miss(void)
{
    reference.state = REFERENCE_CLOCK_SEARCHING;
    reference.misses++;
    if (reference.misses >= MISSES_TO_GIVE_UP)
    {
        give_up();
    }
    else if (reference.misses % MISSES_PER_INPUT_MODE == 0U)
    {
        set_input_mode((reference.misses / MISSES_PER_INPUT_MODE) % 2U == 1U);
        reference.has_previous_error = false;
    }
}

/* One plausible measurement may be chance, two that agree are not. */
static void evaluate(uint32_t elapsed_us, uint16_t ticks)
{
    int32_t error_ppm = 0;
    const bool is_plausible = calculate_error(elapsed_us, ticks * US_PER_TICK, &error_ppm) ||
                              calculate_error(elapsed_us, ticks * US_PER_TICK_UNDIVIDED, &error_ppm);
    const bool is_confirmed =
        is_plausible && reference.has_previous_error && abs(error_ppm - reference.error_ppm) <= MAX_CHANGE_PPM;

    reference.has_previous_error = is_plausible;
    reference.error_ppm = error_ppm;
    if (is_confirmed)
    {
        reference.state = REFERENCE_CLOCK_FOUND;
        reference.misses = 0;
    }
    else
    {
        add_miss();
    }
}

bool reference_clock_poll(void)
{
    if (reference.state == REFERENCE_CLOCK_OFF || time_us() - reference.started_at_us < MEASUREMENT_US)
    {
        return false;
    }

    const critical_section_t lock = critical_section_enter(); /* both clocks at the same moment */
    const uint32_t now_us = time_us();
    const uint16_t tick = read_timer();
    critical_section_leave(lock);

    const uint32_t elapsed_us = now_us - reference.started_at_us;
    const uint16_t ticks = (uint16_t)(tick - reference.first_tick);

    start_measurement(now_us, tick);
    if (elapsed_us > LONGEST_MEASUREMENT_US)
    {
        return false; /* the timer may have wrapped around */
    }
    evaluate(elapsed_us, ticks);
    return true;
}

reference_clock_state_t reference_clock_state(void)
{
    return reference.state;
}

int32_t reference_clock_error_ppm(void)
{
    return reference.error_ppm;
}
