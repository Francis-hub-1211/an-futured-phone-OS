/* Francis's OS - MP3 (MPEG-1, 2 and 2.5 Layer III) decoder, integers only.
 *
 * After minimp3 by lieff (CC0 1.0, public domain,
 * https://github.com/lieff/minimp3): the same steps and tables, with the
 * floating point arithmetic replaced by 32-bit fixed point, because the phone
 * payload is built without an FPU. No allocation, no libc, bounded work per
 * call; a damaged stream gives noise or silence, never a wild access.
 */
#ifndef MOS_MP3_H
#define MOS_MP3_H

#include "mos_types.h"

#define MOS_MP3_FRAME_SAMPLES 1152  /* most per channel from one call */
/* A buffer of this size holds any frame plus the header after it. */
#define MOS_MP3_WINDOW 2400

typedef struct {
    int used;           /* bytes to move on by, also when nothing was decoded */
    int offset;         /* where in them the frame starts */
    int channels;
    int hz;
    int kbps;
} mos_mp3_frame;

/* MOS_MP3_FULL gives every sample of the file. MOS_MP3_SPEAKER is for the
 * phone's own speaker, played at 16 kHz: both channels in one, nothing above
 * 8 kHz (which could only come back as a false tone), and files of 32 kHz and
 * more at half their rate. It takes about a third of the work. */
enum { MOS_MP3_FULL = 0, MOS_MP3_SPEAKER = 1 };

typedef struct {
    int speaker;
    s32 overlap[2][9 * 32];
    s32 qmf[15 * 2 * 32];
    int reserv;                 /* bytes kept in reserv_buf */
    int free_bytes;             /* frame size of a "free format" stream */
    u8 header[4];
    u8 reserv_buf[511];
    /* working space of one call */
    u8 main_data[511 + 2304];
    u8 ist_pos[2][39];
    s32 gr[2][576];
    s32 syn[33][64];
} mos_mp3;

void mos_mp3_init(mos_mp3 *d, int speaker);
/* The rate MOS_MP3_SPEAKER gives for a file of this rate. */
int mos_mp3_speaker_hz(int hz);
/* Looks for the first frame without decoding it; needs no decoder. Returns
 * its samples per channel, 0 when there is none (f->used: bytes searched). */
int mos_mp3_find(const u8 *in, int len, mos_mp3_frame *f);
/* Finds the next frame in the `len` bytes at `in` and decodes it to interleaved
 * 16-bit samples (room for 2 * MOS_MP3_FRAME_SAMPLES); f->channels and f->hz
 * tell what they are, not what the file holds. Returns the samples per
 * channel; 0 when there was no whole frame (f->hz is 0) or it needs data from
 * before the start - then only move on by f->used. */
int mos_mp3_decode(mos_mp3 *d, const u8 *in, int len, s16 *pcm, mos_mp3_frame *f);

#endif /* MOS_MP3_H */
