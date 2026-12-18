ENTRY(app_entry)
SECTIONS
{
    . = 0x00008000;
    .text : { *(.text*) }
    .rodata : { *(.rodata*) }
    .data.rel.ro : { *(.data.rel.ro*) }
    .data : { *(.data*) }
    .bss : { *(.bss*) *(COMMON) }
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.attributes) *(.comment) }
}
