/* Francis's OS - ring between the mixer and a 48 kHz FIFO (mos_audio_out.h). */
#include "mos_audio_out.h"

#include "mos_audio.h"
#include "mos_string.h"

_Static_assert(MOS_AUDIO_RATE * 3 == MOS_AUDIO_OUT_RATE, "interpolation is 1:3");
_Static_assert((MOS_AUDIO_OUT_RING & (MOS_AUDIO_OUT_RING - 1u)) == 0, "ring size");

/* The samples must be in the ring before the index that announces them. */
#define ORDERED() __asm__ volatile("" ::: "memory")

void mos_audio_out_init(mos_audio_out *o)
{
    mos_memset(o, 0, sizeof(*o));
}

u32 mos_audio_out_queued(const mos_audio_out *o)
{
    return o->head - o->tail;
}

u32 mos_audio_out_fill(mos_audio_out *o, u32 target)
{
    s16 block[64];
    u32 made = 0;
    if (target > MOS_AUDIO_OUT_RING) {
        target = MOS_AUDIO_OUT_RING;
    }
    for (;;) {
        const u32 have = mos_audio_out_queued(o);
        if (have >= target) {
            return made;
        }
        u32 n = target - have;
        if (n > sizeof(block) / sizeof(block[0])) {
            n = sizeof(block) / sizeof(block[0]);
        }
        mos_audio_render(block, (int)n);
        u32 head = o->head;
        for (u32 i = 0; i < n; i++) {
            /* y = x - lowpass(x), pole at 3/32 per sample: about 250 Hz */
            const s32 x = block[i];
            o->low += ((x * 256 - o->low) * 3) / 32;
            s32 y = x - o->low / 256;
            y = y > 32767 ? 32767 : (y < -32768 ? -32768 : y);
            o->ring[head++ & (MOS_AUDIO_OUT_RING - 1u)] = (s16)y;
        }
        ORDERED();
        o->head = head;
        made += n;
    }
}

void mos_audio_out_pull(mos_audio_out *o, s16 *out, int n)
{
    u32 tail = o->tail;
    const u32 head = o->head;
    for (int i = 0; i < n; i++) {
        if (o->phase == 0) {
            o->prev = o->cur;
            if (tail != head) {
                o->cur = o->ring[tail++ & (MOS_AUDIO_OUT_RING - 1u)];
            } else {
                o->cur -= o->cur / 8;           /* fade out */
                if (o->cur > -8 && o->cur < 8) {
                    o->cur = 0;
                }
                o->missed++;
            }
        }
        out[i] = (s16)((o->prev * (3 - o->phase) + o->cur * o->phase) / 3);
        o->phase = o->phase == 2 ? 0 : o->phase + 1;
    }
    ORDERED();
    o->tail = tail;
}
