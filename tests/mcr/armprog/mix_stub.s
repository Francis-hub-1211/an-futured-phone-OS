@ ARM import trampoline, same shape as the loader's stubs:
@ svc #(0x800000 | index), and the SVC handler returns to LR.
    .syntax unified
    .arm
    .global vm_import
    .type vm_import, %function
vm_import:
    svc #0x800001
