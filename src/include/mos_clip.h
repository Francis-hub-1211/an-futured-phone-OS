/* Francis's OS - plays a recording: MP3 (mos_mp3.h) or WAV with plain PCM.
 *
 * The file is read piece by piece through a function, so it can stay where it
 * is: in a game's memory or on the memory card. One recording plays at a
 * time; mos_audio_render mixes it with the tones and MIDI notes. Runs in the
 * main loop, like all of the mixer.
 */
#ifndef MOS_CLIP_H
#define MOS_CLIP_H

#include "mos_types.h"

/* Copies up to n bytes from offset off to dst; returns how many (less only at
 * the end), or a negative value when reading failed. Called from the mixer
 * until the clip ends or mos_clip_stop, so what ctx points to must live that
 * long. */
typedef int (*mos_clip_read)(void *ctx, u32 off, u8 *dst, u32 n);

enum { MOS_CLIP_NONE = 0, MOS_CLIP_MP3, MOS_CLIP_WAV };

/* What the bytes are, by their content, and how long they play (ms, 0 when
 * not known; an estimate for an MP3 of changing bit rate without a header). */
int mos_clip_probe(mos_clip_read read, void *ctx, u32 size, u32 *length_ms);

/* Starts at start_ms, in place of the clip that was playing. Returns a handle
 * >= 1, or 0 for a file it cannot play. */
int mos_clip_play(mos_clip_read read, void *ctx, u32 size, u32 start_ms);
void mos_clip_stop(void);
void mos_clip_pause(int paused);
/* The handle of the clip playing or paused, or 0. */
int mos_clip_current(void);
int mos_clip_paused(void);
u32 mos_clip_time_ms(void);
/* The handle of a clip that reached its end by itself since the last call
 * (not one that was stopped or replaced), else 0. */
int mos_clip_take_ended(void);
/* 1 while mos_clip_mix has something to add. */
int mos_clip_busy(void);
/* Adds the next n samples at MOS_AUDIO_RATE to mix. For the mixer. */
void mos_clip_mix(s32 *mix, int n);

#endif /* MOS_CLIP_H */
