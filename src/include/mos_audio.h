/* Francis's OS - audio service: a small integer mixer, tone generator and
 * Standard MIDI File player.
 *
 * Everything here is pure computation: it produces 16-bit mono PCM at
 * MOS_AUDIO_RATE when a platform calls mos_audio_render(). Nothing touches
 * hardware. A platform with a sound output (the web emulator today) pulls
 * samples, the phone feeds them to its speaker (mos_audio_out.h,
 * src/platform/arm/t117_audio.c); a platform without one never calls render
 * and leaves mos_audio_set_output(0), so callers can skip sound work.
 *
 * Integer only (the ARM target is soft-float). Not reentrant: render and the
 * play/stop calls must run on the same thread, or with render masked.
 */
#ifndef MOS_AUDIO_H
#define MOS_AUDIO_H

#include "mos_clip.h"
#include "mos_types.h"

#define MOS_AUDIO_RATE 16000
#define MOS_AUDIO_VOICES 8
/* Largest MIDI file the player keeps a copy of. */
#define MOS_AUDIO_MIDI_CAP (48 * 1024)

enum {
    MOS_WAVE_SQUARE = 0,
    MOS_WAVE_TRIANGLE,
    MOS_WAVE_NOISE,
};

void mos_audio_init(void);

/* 1 when the platform has a working sound output. Purely informational: the
 * shell uses it to skip key clicks nobody would hear. */
void mos_audio_set_output(int present);
int mos_audio_output(void);

/* Master volume 0..256 (256 = unity). */
void mos_audio_set_master(int vol);
int mos_audio_master(void);

/* The user's volume, 0 (silent) .. 9, kept across restarts by the shell. It
 * sets the master volume - except that a platform which turns the volume in
 * its sound hardware (hw 1) gets full-scale samples for every level but 0. */
#define MOS_AUDIO_LEVEL_MAX 9
#define MOS_AUDIO_LEVEL_DEFAULT 6
void mos_audio_set_level(int level);
int mos_audio_level(void);
void mos_audio_set_hw_volume(int hw);
/* A game's own volume, 0..256: MIDI and recordings, not the OS's notes (an
 * alarm must be heard in a game that is set to silent). */
void mos_audio_set_app_gain(int gain);

/* Mix the next `frames` samples into out (overwrites). */
void mos_audio_render(s16 *out, int frames);

/* A tone: freq_hz 20..8000, ms > 0, vol 0..255. Returns a voice id >= 0, or -1
 * when the arguments are out of range. Steals the oldest voice when all busy. */
int mos_audio_tone(int freq_hz, int ms, int vol, int wave);
void mos_audio_stop_all(void);
/* Voices currently producing sound (tones and MIDI notes). */
int mos_audio_active(void);
/* The loudest sample since the last call, before the volume; for a meter. */
int mos_audio_take_peak(void);
/* 1 while there is something to render: a voice, a recording (mos_clip.h), or
 * a MIDI file that plays (also in its rests) and is not paused. */
int mos_audio_busy(void);

/* MIDI (SMF format 0 or 1, ticks-per-quarter timing). The bytes are copied,
 * so the caller's buffer may go away. repeat = number of plays, values < 1
 * play once. Returns a handle >= 1, or 0 if the file is rejected (bad header,
 * SMPTE timing, too big). One file plays at a time; a new play replaces it. */
int mos_audio_midi_play(const u8 *smf, u32 len, int repeat);
/* The same from a file read through a function (mos_clip.h). */
int mos_audio_midi_play_file(mos_clip_read read, void *ctx, u32 size, int repeat);
void mos_audio_midi_stop(int handle);
void mos_audio_midi_pause(int handle, int paused);
int mos_audio_midi_playing(int handle);
/* Milliseconds played of the current pass. */
u32 mos_audio_midi_time_ms(int handle);

#endif
