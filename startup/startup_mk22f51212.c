/* Vector table and start-up code of the application. The boot stage jumps here. */
#include <stdint.h>

#include "device/MK22F51212.h"

typedef void (*handler_t)(void);

/* From the linker script. */
extern uint32_t __stack_top[];
extern uint32_t __data_load[];
extern uint32_t __data_start[];
extern uint32_t __data_end[];
extern uint32_t __bss_start[];
extern uint32_t __bss_end[];

int main(void);
void application_reset_handler(void);

/* Any interrupt or fault that has no handler of its own ends in a restart. */
void unexpected_interrupt_handler(void)
{
    if ((CoreDebug->DHCSR & CoreDebug_DHCSR_C_DEBUGEN_Msk) != 0U)
    {
        __BKPT(0);
    }
    NVIC_SystemReset();
}

#define DEFAULT_TO_RESTART __attribute__((weak, alias("unexpected_interrupt_handler")))

void HardFault_Handler(void) DEFAULT_TO_RESTART;
void SysTick_Handler(void) DEFAULT_TO_RESTART;
void LPUART0_IRQHandler(void) DEFAULT_TO_RESTART;
void UART0_RX_TX_IRQHandler(void) DEFAULT_TO_RESTART;
void UART2_RX_TX_IRQHandler(void) DEFAULT_TO_RESTART;
void PIT2_IRQHandler(void) DEFAULT_TO_RESTART;
void PORTD_IRQHandler(void) DEFAULT_TO_RESTART;

#define SYSTEM_VECTORS 16
#define INTERRUPT_VECTORS 86
#define VECTOR(irq) [SYSTEM_VECTORS + (irq)]

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Woverride-init" /* the first line fills the gaps */
__attribute__((section(".application_vectors"), used))
const handler_t APPLICATION_VECTORS[SYSTEM_VECTORS + INTERRUPT_VECTORS] = {
    [0 ... SYSTEM_VECTORS + INTERRUPT_VECTORS - 1] = unexpected_interrupt_handler,
    [0] = (handler_t)__stack_top,
    [1] = application_reset_handler,
    VECTOR(HardFault_IRQn) = HardFault_Handler,
    VECTOR(SysTick_IRQn) = SysTick_Handler,
    VECTOR(LPUART0_IRQn) = LPUART0_IRQHandler,
    VECTOR(UART0_RX_TX_IRQn) = UART0_RX_TX_IRQHandler,
    VECTOR(UART2_RX_TX_IRQn) = UART2_RX_TX_IRQHandler,
    VECTOR(PIT2_IRQn) = PIT2_IRQHandler,
    VECTOR(PORTD_IRQn) = PORTD_IRQHandler,
};
#pragma GCC diagnostic pop

static void copy_initialised_data(void)
{
    const uint32_t *source = __data_load;

    for (uint32_t *target = __data_start; target < __data_end; target++)
    {
        *target = *source++;
    }
}

static void clear_uninitialised_data(void)
{
    for (uint32_t *target = __bss_start; target < __bss_end; target++)
    {
        *target = 0;
    }
}

/* Code compiled for the hardware FPU needs it from the first function on. */
static void enable_fpu(void)
{
#if defined(__VFP_FP__) && !defined(__SOFTFP__)
    SCB->CPACR |= (3UL << 20) | (3UL << 22);
    __DSB();
    __ISB();
#endif
}

void application_reset_handler(void)
{
    enable_fpu();
    copy_initialised_data();
    clear_uninitialised_data();
    (void)main();
    unexpected_interrupt_handler();
}
