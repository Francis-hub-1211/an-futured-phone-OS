/* Minimal ARMv7-A payload entry.
 *
 * The phone's loaders place the image at 0x80100000 and branch to base + 0x200,
 * past the DHTB header that tools/mkdhtb.py prepends, which is why this code is
 * linked at 0x80100200. We arrive in ARM mode, so this
 * stub avoids any assumption about Thumb state and sets up a stack before
 * touching C. Interrupts stay masked: nothing has installed vectors yet.
 */
    .syntax unified
    .arm
    .section .text.start, "ax"
    .global _start

_start:
    cpsid   if
    ldr     sp, =_stack_top

    /* Zero .bss so the launcher/framebuffer start in a known state. */
    ldr     r0, =__bss_start
    ldr     r1, =__bss_end
    mov     r2, #0
1:
    cmp     r0, r1
    strlo   r2, [r0], #4
    blo     1b

    bl      kmain

    /* kmain never returns; if it does, park the core instead of running off. */
2:
    wfi
    b       2b

    .section .rodata
    .align 2
    .global mos_payload_signature
mos_payload_signature:
    .asciz "MASSTELOS-PAYLOAD-ARM"
