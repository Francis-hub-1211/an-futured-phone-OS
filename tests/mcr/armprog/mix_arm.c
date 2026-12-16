/* ARM half of the interworking test (built with -marm). Calls into Thumb
 * code with BLX, as Avengers does at 0x113c78. */
#include "prog_types.h"
#include "prog.h"

u32 mix_main(u32 *out, const u32 *in)
{
    static const char msg[] = "thumb helper called from ARM";
    u32 k = 0;
    out[k++] = mix_thumb_len(msg);
    out[k++] = mix_thumb_len(msg + (in[0] & 7));
    out[k++] = mix_thumb_import(in[1]);
    out[k++] = mix_thumb_import(in[2]) + vm_import(in[3]);
    return k;
}
