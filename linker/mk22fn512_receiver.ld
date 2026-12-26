/*
 * Memory layout of the receiver. The flash regions match config/flash_layout.h.
 *
 * One ELF file contains both the boot stage and the application, so a debugger
 * programs everything in one go. Updates over the air replace APPLICATION only.
 */
ENTRY(boot_reset_handler)
GROUP(libgcc.a libc_nano.a)

MEMORY
{
    BOOT        (rx)  : ORIGIN = 0x00000000, LENGTH = 16K
    APPLICATION (rx)  : ORIGIN = 0x00004000, LENGTH = 240K
    BOOT_RAM    (rwx) : ORIGIN = 0x1FFF0000, LENGTH = 1K
    RAM         (rwx) : ORIGIN = 0x1FFF0400, LENGTH = 127K
}

__stack_top = ORIGIN(RAM) + LENGTH(RAM);
__stack_size = 8K;

SECTIONS
{
    /* ------------------------------------------------------- boot stage */
    .boot :
    {
        KEEP(*(.boot_vectors))
        . = 0x400;
        KEEP(*(.flash_config))
        *(.boot_text .boot_text.*)
        *boot.o(.text .text.* .rodata .rodata.*)
        . = ALIGN(4);
    } > BOOT

    .boot_ram_code :
    {
        __boot_ram_code_start = .;
        *(.boot_ram_code .boot_ram_code.*)
        . = ALIGN(4);
        __boot_ram_code_end = .;
    } > BOOT_RAM AT > BOOT
    __boot_ram_code_load = LOADADDR(.boot_ram_code);

    /* ------------------------------------------------------ application */
    .application :
    {
        __application_start = .;
        KEEP(*(.application_vectors))
        . = __application_start + 0x400; /* FIRMWARE_INFO_OFFSET */
        KEEP(*(.firmware_info))
        *(.text .text.*)
        *(.rodata .rodata.*)
        *(.glue_7 .glue_7t .eh_frame)
        . = ALIGN(4);
    } > APPLICATION

    .ARM.exidx :
    {
        *(.ARM.exidx* .ARM.extab*)
        . = ALIGN(4);
    } > APPLICATION
    __data_load = ADDR(.ARM.exidx) + SIZEOF(.ARM.exidx);

    .data : AT(__data_load)
    {
        __data_start = .;
        *(.data .data.*)
        . = ALIGN(4);
        LONG(0) /* An empty section would lose its load address in flash. */
        __data_end = .;
    } > RAM

    __application_image_size = __data_load + SIZEOF(.data) - __application_start;

    .bss (NOLOAD) :
    {
        __bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > RAM

    ASSERT(__bss_end + __stack_size <= __stack_top, "RAM is full")
    ASSERT(__application_image_size % 4 == 0, "the image size must be a multiple of 4")

    /DISCARD/ :
    {
        *(.comment .note.* .ARM.attributes.unused)
    }
}
