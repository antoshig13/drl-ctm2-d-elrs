#include "drivers/watchdog.h"

#include "device/MK22F51212.h"

void watchdog_start(uint32_t timeout_ms)
{
    __disable_irq(); /* the registers stay unlocked for a short time only */
    WDOG->UNLOCK = 0xC520;
    WDOG->UNLOCK = 0xD928;
    __NOP();
    __NOP();
    WDOG->TOVALH = (uint16_t)(timeout_ms >> 16); /* counts the 1 kHz low power oscillator */
    WDOG->TOVALL = (uint16_t)timeout_ms;
    WDOG->PRESC = 0;
    WDOG->STCTRLH = WDOG_STCTRLH_WDOGEN_MASK | WDOG_STCTRLH_ALLOWUPDATE_MASK | WDOG_STCTRLH_WAITEN_MASK |
                    WDOG_STCTRLH_STOPEN_MASK;
    __enable_irq();
}

void watchdog_feed(void)
{
    const uint32_t interrupts = __get_PRIMASK();

    __disable_irq(); /* both writes have to follow each other closely */
    WDOG->REFRESH = 0xA602;
    WDOG->REFRESH = 0xB480;
    __set_PRIMASK(interrupts);
}
