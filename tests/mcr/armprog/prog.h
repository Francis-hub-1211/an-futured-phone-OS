/* Shared by the guest test programs and mcrtest. See prog.c.
 * Plain C types only, so mcrtest can include this next to mos_types.h. */
#ifndef MCR_ARMPROG_H
#define MCR_ARMPROG_H

#define PROG_IN_WORDS  16
#define PROG_OUT_WORDS 64

unsigned int prog_run(unsigned int *out, const unsigned int *in);

/* Interworking test: mix_arm.c (ARM) calls mix_thumb.c (Thumb), which calls
 * the ARM SVC stub vm_import in mix_stub.s, the way a Thumb game function
 * reaches an MRE import trampoline. mcrtest supplies vm_import in C. */
unsigned int mix_main(unsigned int *out, const unsigned int *in);
unsigned int mix_thumb_len(const char *s);
unsigned int mix_thumb_import(unsigned int x);
unsigned int vm_import(unsigned int x);

#endif
