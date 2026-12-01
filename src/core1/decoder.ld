ENTRY(core1_reset)

MEMORY
{
    DECODER (rwx) : ORIGIN = 0x01059400, LENGTH = 0x6B00
}

SECTIONS
{
    .text :
    {
        KEEP(*(.core1_vectors))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } > DECODER

    .bss (NOLOAD) :
    {
        core1_bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
        core1_bss_end = .;
    } > DECODER

    /DISCARD/ :
    {
        *(.data .data.*)
        *(.ARM.exidx*)
        *(.ARM.extab*)
        *(.comment)
    }
}

ASSERT(core1_bss_end + 0x800 <= 0x0105FF00, "core 1 decoder needs 2 KB of stack below the control block")
