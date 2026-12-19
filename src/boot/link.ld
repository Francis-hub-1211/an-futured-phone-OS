/* MasstelOS payload linker script.
 *
 * The image is loaded at 0x80100000 and the phone's loaders jump to
 * base + 0x200, past a 0x200-byte DHTB header (tools/mkdhtb.py), so the code
 * itself is linked at 0x80100200. The 32 MiB window is a safety bound, not a
 * measured amount of usable RAM - the phone has 64 MB of SIP LPDDR2 (measured
 * on the Nokia 235, same UMS9117 family), so staying under half of it leaves
 * room for whatever the bootloader keeps.
 */
ENTRY(_start)

MEMORY
{
    PAYLOAD (rwx) : ORIGIN = 0x80100200, LENGTH = 32M
}

/* One loadable segment, and the ELF headers outside it: otherwise the linker
 * maps the ELF header into a segment at 0x80100000, which both corrupts the
 * start of the image and fights the DHTB header that lives there. */
PHDRS
{
    payload PT_LOAD FLAGS(7);
}

SECTIONS
{
    .text : ALIGN(4)
    {
        KEEP(*(.text.start))
        *(.text*)
    } > PAYLOAD :payload

    .rodata : ALIGN(4)
    {
        *(.rodata*)
    } > PAYLOAD :payload

    .data : ALIGN(4)
    {
        *(.data*)
    } > PAYLOAD :payload

    .bss (NOLOAD) : ALIGN(8)
    {
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(8);
        __bss_end = .;
    } > PAYLOAD :payload

    .stack (NOLOAD) : ALIGN(8)
    {
        . += 64K;   /* MRE runtime + FAT nest a few KB deep; no guard page, so be generous */
        _stack_top = .;
    } > PAYLOAD :payload

    /DISCARD/ :
    {
        *(.ARM.exidx*)
        *(.ARM.extab*)
        *(.comment)
        *(.note*)
        *(.eh_frame*)
    }

    _payload_end = .;
}
