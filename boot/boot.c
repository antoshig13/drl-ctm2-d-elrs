/*
 * The boot stage: installs a received update, then starts the application.
 *
 * It occupies its own flash region and is never overwritten by an update. All
 * code here must stay inside that region, so it uses no library functions, and
 * no static variables because nobody initialises them this early. The part that
 * changes the flash block we run from is copied to RAM first.
 */
#include <stdbool.h>

#include "config/flash_layout.h"
#include "device/MK22F51212.h"
#include "update/firmware_image.h"

/* Keeps the compiler from turning copy loops into calls of memcpy(). */
#pragma GCC optimize("no-tree-loop-distribute-patterns")

/* The FPU is still off. */
#pragma GCC target("general-regs-only")

#define BOOT_CODE __attribute__((section(".boot_text"), noinline))
#define BOOT_RAM_CODE __attribute__((section(".boot_ram_code"), noinline, long_call))

#define COMMAND_PROGRAM_LONGWORD 0x06U
#define COMMAND_ERASE_SECTOR 0x09U
#define FLASH_ERROR_FLAGS (FTFA_FSTAT_ACCERR_MASK | FTFA_FSTAT_FPVIOL_MASK | FTFA_FSTAT_RDCOLERR_MASK)
#define ERASED_WORD 0xFFFFFFFFU
#define CRC32_REFLECTED_POLYNOMIAL 0xEDB88320U
#define INSTALL_ATTEMPTS 3U

/* From the linker script. */
extern uint32_t __stack_top[];
extern uint32_t __boot_ram_code_load[];
extern uint32_t __boot_ram_code_start[];
extern uint32_t __boot_ram_code_end[];

void boot_reset_handler(void);
void boot_fault_handler(void);

/* ----------------------------------------------------------- vectors, config */

typedef void (*handler_t)(void);

__attribute__((section(".boot_vectors"), used)) static const handler_t BOOT_VECTORS[16] = {
    (handler_t)__stack_top, boot_reset_handler, boot_fault_handler, boot_fault_handler,
    boot_fault_handler,     boot_fault_handler, boot_fault_handler,
};

/* No backdoor key, no protected sectors, and FSEC = 0xFE: the chip stays open for SWD. */
__attribute__((section(".flash_config"), used)) static const uint32_t FLASH_CONFIGURATION[4] = {
    0xFFFFFFFFU,
    0xFFFFFFFFU,
    0xFFFFFFFFU,
    0xFFFFFFFEU,
};

/* -------------------------------------------------------- flash, run from RAM */

BOOT_RAM_CODE static bool execute_flash_command(uint32_t command, uint32_t address, uint32_t data)
{
    while ((FTFA->FSTAT & FTFA_FSTAT_CCIF_MASK) == 0U)
    {
    }
    FTFA->FSTAT = FLASH_ERROR_FLAGS;
    *(volatile uint32_t *)&FTFA->FCCOB3 = (command << 24) | address;
    *(volatile uint32_t *)&FTFA->FCCOB7 = data;
    FTFA->FSTAT = FTFA_FSTAT_CCIF_MASK;
    while ((FTFA->FSTAT & FTFA_FSTAT_CCIF_MASK) == 0U)
    {
    }
    return (FTFA->FSTAT & (FLASH_ERROR_FLAGS | FTFA_FSTAT_MGSTAT0_MASK)) == 0U;
}

/* Must not touch the application's flash block while a command runs, hence RAM. */
BOOT_CODE static void copy_flash_code_to_ram(void)
{
    const volatile uint32_t *source = __boot_ram_code_load;

    for (volatile uint32_t *target = __boot_ram_code_start; target < __boot_ram_code_end; target++)
    {
        *target = *source++;
    }
    __DSB();
    __ISB();
}

BOOT_CODE static void forget_cached_flash(void)
{
    FMC->PFB0CR |= FMC_PFB0CR_CINV_WAY_MASK | FMC_PFB0CR_S_B_INV_MASK;
    __DSB();
    __ISB();
}

/* ------------------------------------------------------------- installation */

BOOT_CODE static uint32_t crc32_of_flash(uint32_t address, uint32_t size)
{
    const volatile uint8_t *bytes = (const volatile uint8_t *)address;
    uint32_t crc = 0xFFFFFFFFU;

    for (uint32_t i = 0; i < size; i++)
    {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; bit++)
        {
            crc = (crc >> 1) ^ ((crc & 1U) != 0U ? CRC32_REFLECTED_POLYNOMIAL : 0U);
        }
    }
    return ~crc;
}

BOOT_CODE static bool is_request_valid(const install_request_t *request)
{
    return request->magic == INSTALL_REQUEST_MAGIC && request->inverted_size == ~request->image_size &&
           request->image_size <= FLASH_STAGING_SIZE &&
           crc32_of_flash(FLASH_STAGING_START, request->image_size) == request->image_crc32;
}

BOOT_CODE static bool copy_sector(uint32_t offset, uint32_t image_size)
{
    const volatile uint32_t *source = (const volatile uint32_t *)(FLASH_STAGING_START + offset);
    const uint32_t target = FLASH_APPLICATION_START + offset;
    bool is_ok = execute_flash_command(COMMAND_ERASE_SECTOR, target, 0);

    for (uint32_t i = 0; is_ok && i < FLASH_SECTOR_SIZE && offset + i < image_size; i += sizeof(uint32_t))
    {
        const uint32_t word = source[i / sizeof(uint32_t)];

        if (word != ERASED_WORD)
        {
            is_ok = execute_flash_command(COMMAND_PROGRAM_LONGWORD, target + i, word);
        }
    }
    return is_ok;
}

BOOT_CODE static bool install(const install_request_t *request)
{
    bool is_ok = true;

    for (uint32_t offset = 0; is_ok && offset < request->image_size; offset += FLASH_SECTOR_SIZE)
    {
        is_ok = copy_sector(offset, request->image_size);
    }
    forget_cached_flash();
    return is_ok && crc32_of_flash(FLASH_APPLICATION_START, request->image_size) == request->image_crc32;
}

/*
 * The request is erased only after success. If the power fails half-way, the
 * next start finds the request again and repeats the installation.
 */
BOOT_CODE static void install_pending_update(void)
{
    const install_request_t *request = (const install_request_t *)FLASH_INSTALL_REQUEST_START;

    if (!is_request_valid(request))
    {
        return;
    }
    copy_flash_code_to_ram();
    for (uint32_t attempt = 0; attempt < INSTALL_ATTEMPTS; attempt++)
    {
        if (install(request))
        {
            (void)execute_flash_command(COMMAND_ERASE_SECTOR, FLASH_INSTALL_REQUEST_START, 0);
            forget_cached_flash();
            return;
        }
    }
}

/* -------------------------------------------------------------------- start */

/* The watchdog runs after reset. It stays configurable, the application starts it again. */
BOOT_CODE static void stop_watchdog(void)
{
    WDOG->UNLOCK = 0xC520;
    WDOG->UNLOCK = 0xD928;
    __NOP();
    __NOP();
    WDOG->STCTRLH = WDOG_STCTRLH_ALLOWUPDATE_MASK | WDOG_STCTRLH_WAITEN_MASK | WDOG_STCTRLH_STOPEN_MASK;
}

BOOT_CODE __attribute__((noreturn)) static void start_application(void)
{
    const uint32_t *vectors = (const uint32_t *)FLASH_APPLICATION_START;
    const uint32_t stack_top = vectors[0];
    const uint32_t entry = vectors[1];

    SCB->VTOR = FLASH_APPLICATION_START;
    __DSB();
    __ISB();
    __ASM volatile("msr msp, %0\n bx %1\n" : : "r"(stack_top), "r"(entry));
    __builtin_unreachable();
}

BOOT_CODE static bool has_application(void)
{
    const uint32_t entry = ((const uint32_t *)FLASH_APPLICATION_START)[1];

    return entry >= FLASH_APPLICATION_START && entry < FLASH_APPLICATION_START + FLASH_APPLICATION_SIZE;
}

BOOT_CODE void boot_reset_handler(void)
{
    __disable_irq();
    stop_watchdog();
    __enable_irq();
    install_pending_update();
    if (has_application())
    {
        start_application();
    }
    for (;;)
    {
        /* Nothing to run. Flash the firmware through SWD. */
    }
}

BOOT_CODE void boot_fault_handler(void)
{
    for (;;)
    {
    }
}
