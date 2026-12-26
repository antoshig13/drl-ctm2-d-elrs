#include "drivers/clock.h"

#include "device/MK22F51212.h"

/* The core clock after reset, which is used to time the crystal start-up. */
#define RESET_CORE_HZ 20971520U
#define CRYSTAL_HZ 32768U
#define CRYSTAL_TIMEOUT_MS 100U
#define CRYSTAL_SETTLE_TICKS (CRYSTAL_HZ / 50U) /* 20 ms of steady ticking */
#define FLL_SETTLE_US 1000U

#define MCG_OSCSEL_RTC_CRYSTAL 1U
#define MCG_DCO_RANGE_HIGH_72MHZ 2U
#define MCG_CLKST_FLL 0U

static void start_cycle_counter(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

/* The RTC keeps its registers while VBAT is powered, so it may already be running. */
static void start_rtc(void)
{
    SIM->SCGC6 |= SIM_SCGC6_RTC_MASK;
    RTC->CR |= RTC_CR_OSCE_MASK;
    if ((RTC->SR & RTC_SR_TCE_MASK) == 0U || (RTC->SR & RTC_SR_TIF_MASK) != 0U)
    {
        RTC->SR &= ~RTC_SR_TCE_MASK;
        RTC->TSR = 1; /* clears the invalid time flag that stops the counter */
        RTC->SR |= RTC_SR_TCE_MASK;
    }
}

/* The RTC prescaler counts crystal periods. A crystal that still has to start would take a second or more. */
static bool wait_for_crystal(void)
{
    const uint32_t started_at = DWT->CYCCNT;
    uint32_t previous = RTC->TPR;
    uint32_t ticks = 0;

    while (DWT->CYCCNT - started_at < CRYSTAL_TIMEOUT_MS * (RESET_CORE_HZ / 1000U))
    {
        const uint32_t now = RTC->TPR;

        ticks += (now - previous) % CRYSTAL_HZ;
        previous = now;
        if (ticks >= CRYSTAL_SETTLE_TICKS)
        {
            return true;
        }
    }
    return false;
}

/* Bus and flash may run at 60 and 26.67 MHz at most: core 72, bus 36, FlexBus and flash 24 MHz. */
static void set_dividers(void)
{
    SIM->CLKDIV1 = SIM_CLKDIV1_OUTDIV1(0) | SIM_CLKDIV1_OUTDIV2(1) | SIM_CLKDIV1_OUTDIV3(2) | SIM_CLKDIV1_OUTDIV4(2);
}

/* Erratum e7993: the DCO range has to change around a switch of the FLL reference. */
static void select_crystal_as_fll_reference(void)
{
    const uint8_t range = MCG->C4;

    MCG->C7 = (uint8_t)((MCG->C7 & ~MCG_C7_OSCSEL_MASK) | MCG_C7_OSCSEL(MCG_OSCSEL_RTC_CRYSTAL));
    MCG->C4 = range ^ (1U << MCG_C4_DRST_DRS_SHIFT);
    MCG->C1 &= (uint8_t)~(MCG_C1_CLKS_MASK | MCG_C1_FRDIV_MASK | MCG_C1_IREFS_MASK);
    while ((MCG->S & MCG_S_IREFST_MASK) != 0U)
    {
    }
    MCG->C4 = range;
}

static void set_fll_to_72mhz(void)
{
    const uint8_t control = (uint8_t)((MCG->C4 & ~(MCG_C4_DMX32_MASK | MCG_C4_DRST_DRS_MASK)) | MCG_C4_DMX32(1) |
                                      MCG_C4_DRST_DRS(MCG_DCO_RANGE_HIGH_72MHZ));

    MCG->C4 = control;
    while (MCG->C4 != control)
    {
    }
    while ((MCG->S & MCG_S_CLKST_MASK) != MCG_S_CLKST(MCG_CLKST_FLL))
    {
    }

    const uint32_t started_at = DWT->CYCCNT;
    while (DWT->CYCCNT - started_at < FLL_SETTLE_US * (CLOCK_CORE_HZ / 1000000U))
    {
    }
}

bool clock_is_crystal_ticking(void)
{
    static uint32_t previous;
    const uint32_t now = RTC->TPR;
    const bool is_ticking = now != previous;

    previous = now;
    return is_ticking;
}

bool clock_init(void)
{
    start_cycle_counter();
    start_rtc();
    const bool has_crystal = wait_for_crystal();

    set_dividers();
    if (has_crystal)
    {
        select_crystal_as_fll_reference();
    }
    set_fll_to_72mhz();
    return has_crystal;
}
