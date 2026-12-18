/* Francis's OS - audio feed: the hardware-independent half of an audio output
 * driver.
 *
 * A real DAC path (VBC + DMA on the TA-1272, a sound card elsewhere) plays a
 * ring of PCM buffers cyclically and raises an interrupt when each buffer has
 * finished. The only per-platform work is: program and start that cyclic DMA,
 * and stop it. Everything else - keeping the buffers full of fresh audio from
 * mos_audio_render(), and noticing when the output has gone quiet so the
 * amplifier can be powered down - is the same on every target and lives here.
 *
 * This is deliberately split out from any register access. The TA-1272 audio
 * registers are not verified (see docs/hardware/TA1272_AUDIO_RESEARCH.md), so
 * src/drivers/audio_vbc.c, which would call into real hardware, is still a
 * stub; this feed is finished and tested, so when the registers are known the
 * remaining device work is only the start/stop pokes.
 *
 * Integer only, not reentrant: prime and on_complete must not run at the same
 * time (on a device, mask the DMA interrupt around prime()).
 */
#ifndef MOS_AUDIO_FEED_H
#define MOS_AUDIO_FEED_H

#include "mos_types.h"

typedef struct {
    s16 *storage;      /* nbuf * frames samples, caller-owned, DMA-visible */
    int nbuf;          /* number of buffers in the ring (>= 2) */
    int frames;        /* samples per buffer */
    int fill;          /* buffer refilled on the next completion */
    u32 silent_runs;   /* consecutive fully-silent buffers refilled */
    u32 completions;   /* buffers refilled since init (diagnostic) */
} mos_audio_feed;

/* storage must hold nbuf * frames s16 samples and outlive the feed. nbuf >= 2,
 * frames >= 1. Returns 1 on success, 0 if the arguments are out of range. */
int mos_audio_feed_init(mos_audio_feed *f, s16 *storage, int nbuf, int frames);

/* Render fresh audio into every buffer. Call once just before starting the
 * cyclic DMA, so it begins with valid samples instead of whatever was in the
 * DMA region. Resets the silence counter. */
void mos_audio_feed_prime(mos_audio_feed *f);

/* Call from the buffer-complete interrupt. Refills the buffer that just
 * finished playing (now safe to overwrite) with the next mos_audio_render()
 * chunk and advances to the next buffer. Returns the number of consecutive
 * fully-silent buffers refilled so far: a backend can stop the DMA and power
 * down the speaker amplifier once that times out, and prime()+restart on the
 * next sound. A non-silent buffer resets the count to 0 and returns 0. */
u32 mos_audio_feed_on_complete(mos_audio_feed *f);

/* Pointer to the buffer that on_complete will refill next (its oldest, i.e.
 * currently-playing-or-just-queued buffer). Diagnostic/for tests. */
const s16 *mos_audio_feed_next_buffer(const mos_audio_feed *f);

#endif
