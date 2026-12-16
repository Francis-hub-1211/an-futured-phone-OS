/* Thumb half of the interworking test (built with -mthumb). */
#include "prog_types.h"
#include "prog.h"

u32 mix_thumb_len(const char *s)
{
    u32 n = 0;
    while (s[n] != 0) {
        n++;
    }
    return n;
}

u32 mix_thumb_import(u32 x)
{
    /* Thumb -> ARM trampoline (svc) -> back to Thumb through LR bit 0. */
    return vm_import(x) + vm_import(x ^ 0x5A5A5A5Au) * 2u;
}
