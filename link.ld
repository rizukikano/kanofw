ENTRY(reset_handler)

MEMORY
{
    DATA_RAM (rw) : ORIGIN = 0x03004000, LENGTH = 0x48000
    CODE_RAM (rx) : ORIGIN = 0x03050000, LENGTH = 0x29C14
    HIGH_RAM (rw) : ORIGIN = 0x0307A000, LENGTH = 0x25000
}

SECTIONS
{
    .code :
    {
        KEEP(*(.vector_table))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } > CODE_RAM

    .data :
    {
        KEEP(*(.entry_vector))
        *(.data .data.*)
        . = ALIGN(4);
    } > DATA_RAM AT > CODE_RAM

    .bss (NOLOAD) :
    {
        bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
        bss_end = .;
    } > DATA_RAM

    .high_ram (NOLOAD) :
    {
        *(.high_ram .high_ram.*)
        . = ALIGN(4);
    } > HIGH_RAM

    /DISCARD/ :
    {
        *(.ARM.exidx*)
        *(.ARM.extab*)
        *(.comment)
    }
}

ASSERT(SIZEOF(.data) == 8, "only the entry vector may live in .data: make initialised globals const")
ASSERT(bss_end <= 0x03048240, ".bss must end at or below 0x03048240, the highest end that has booted")
