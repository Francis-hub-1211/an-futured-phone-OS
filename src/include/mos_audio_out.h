/* Francis's OS - from the mixer to a sound FIFO that wants 48 kHz.
 *
 * The mixer (mos_audio.h) makes 16 kHz mono and may only run in the main
 * loop. A phone's sound FIFO holds a few milliseconds and must be refilled
 * from an interrupt. Between them sits this ring: the main loop fills it
 * ahead (mos_audio_out_fill), the interrupt takes from it
 * (mos_audio_out_pull). One writer and one reader, so no locking.
 *
 * On the way: a gentle high-pass (about 250 Hz), because a phone's speaker
 * cannot play lower and only strains, and linear interpolation 1:3.
 */
#ifndef MOS_AUDIO_OUT_H
#define MOS_AUDIO_OUT_H

#include "mos_types.h"

#define MOS_AUDIO_OUT_RATE 48000
#define MOS_AUDIO_OUT_RING 4096u    /* samples at 16 kHz: 256 ms; a power of two */

typedef struct {
    s16 ring[MOS_AUDIO_OUT_RING];
    volatile u32 head;      /* samples written, only by fill */
    volatile u32 tail;      /* samples taken, only by pull */
    s32 low;                /* high-pass state, Q8 */
    s32 prev, cur;          /* the two samples interpolated between */
    int phase;              /* 0..2 */
    volatile u32 missed;    /* samples pull wanted and did not get */
} mos_audio_out;

void mos_audio_out_init(mos_audio_out *o);
u32 mos_audio_out_queued(const mos_audio_out *o);
/* Renders until `target` samples wait (at most the ring). Returns how many
 * were made. */
u32 mos_audio_out_fill(mos_audio_out *o, u32 target);
/* The next n samples at 48 kHz. When the ring runs dry the sound fades to
 * silence instead of stopping with a click. */
void mos_audio_out_pull(mos_audio_out *o, s16 *out, int n);

#endif /* MOS_AUDIO_OUT_H */
