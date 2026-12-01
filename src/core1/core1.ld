ENTRY(core1_reset)

MEMORY
{
    CORE1_CODE (rx) : ORIGIN = 0x0105C000, LENGTH = 0x3000
    CORE1_DATA (rw) : ORIGIN = 0x01003100, LENGTH = 0x0700
}

SECTIONS
{
    .text :
    {
        KEEP(*(.core1_vectors))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } > CORE1_CODE

    .bss (NOLOAD) :
    {
        *(.bss .bss.*)
        *(COMMON)
    } > CORE1_DATA

    /DISCARD/ :
    {
        *(.data .data.*)
        *(.ARM.exidx*)
        *(.ARM.extab*)
        *(.comment)
    }
}

ASSERT(SIZEOF(.bss) == 0, "core 1 probe keeps no state outside the shared block")
