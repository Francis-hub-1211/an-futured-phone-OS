/* Francis's OS - ARMv7-A exception vectors for the phone (t117_irq.c).
 *
 * IRQ: the interrupted state goes on the SYS stack (srs), the handler runs in
 * SYS mode with interrupts still masked, and rfe returns. Every other
 * exception is a bug or a dead register block: the registers are kept in
 * g_t117_fault and t117_fault() reports it - unless t117_probe_read is
 * running, which only wants to know that the read failed.
 */
    .syntax unified
    .arm
    .section .text.vectors, "ax"
    .align  5
    .global t117_vectors
t117_vectors:
    b       vec_svc                 /* reset: never comes through here */
    b       vec_undef
    b       vec_svc
    b       vec_pabt
    b       vec_dabt
    b       vec_svc                 /* reserved */
    b       vec_irq
    b       vec_fiq

vec_irq:
    sub     lr, lr, #4
    srsdb   sp!, #0x1f              /* return address and CPSR, on the SYS stack */
    cps     #0x1f
    push    {r0-r3, r12, lr}
    and     r1, sp, #4              /* the C code needs 8-byte alignment */
    sub     sp, sp, r1
    push    {r1, lr}
    bl      t117_irq_dispatch
    pop     {r1, lr}
    add     sp, sp, r1
    pop     {r0-r3, r12, lr}
    rfeia   sp!

vec_dabt:
    ldr     sp, =g_t117_fault_stack_top
    push    {r0, r1}
    ldr     r0, =g_t117_probe
    ldr     r1, [r0]
    cmp     r1, #1
    bne     1f
    mov     r1, #2                  /* probing: note it, skip the load */
    str     r1, [r0]
    pop     {r0, r1}
    subs    pc, lr, #4
1:  pop     {r0, r1}
    sub     lr, lr, #8
    ldr     sp, =g_t117_fault
    stmia   sp, {r0-r12}
    mov     r0, #4
    b       fault_common
vec_undef:
    sub     lr, lr, #4
    ldr     sp, =g_t117_fault
    stmia   sp, {r0-r12}
    mov     r0, #1
    b       fault_common
vec_svc:
    ldr     sp, =g_t117_fault
    stmia   sp, {r0-r12}
    mov     r0, #2
    b       fault_common
vec_pabt:
    sub     lr, lr, #4
    ldr     sp, =g_t117_fault
    stmia   sp, {r0-r12}
    mov     r0, #3
    b       fault_common
vec_fiq:
    sub     lr, lr, #4
    ldr     sp, =g_t117_fault
    stmia   sp, {r0-r7}
    mov     r0, #7
fault_common:                       /* r0 kind, lr the instruction */
    mov     r1, lr
    mrs     r2, spsr
    ldr     r3, =g_t117_fault
    add     r3, r3, #52
    stmia   r3, {sp, lr}^           /* SYS sp and lr of the code that failed */
    nop
    ldr     sp, =g_t117_fault_stack_top
    b       t117_fault              /* does not return */
