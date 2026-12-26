#include "drivers/critical_section.h"

#include "board/interrupt_priorities.h"
#include "device/MK22F51212.h"

critical_section_t critical_section_enter(void)
{
    const critical_section_t previous = __get_BASEPRI();

    __set_BASEPRI_MAX(IRQ_PRIORITY_LINK << (8U - __NVIC_PRIO_BITS));
    __DSB();
    __ISB();
    return previous;
}

void critical_section_leave(critical_section_t previous)
{
    __set_BASEPRI(previous);
}
