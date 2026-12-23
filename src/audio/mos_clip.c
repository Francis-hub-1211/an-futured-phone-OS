/* Francis's OS - recordings for the mixer (see mos_clip.h). */
#include "mos_clip.h"

#include "mos_audio.h"
#include "mos_mp3.h"
#include "mos_string.h"

/* A file may hold this much that is no MP3 frame, in a row, before it is given
 * up; and one refill looks at this many pieces at most, so that a bad file
 * cannot hold up the main loop. */
#define JUNK_MAX (128u * 1024u)
#define TRIES 8

/* Recordings are mastered to full scale: leave room for the notes on top. */
#define CLIP_GAIN 192

typedef struct {
    mos_clip_read read;
    void *ctx;
    u32 size;
    u32 at;             /* file offset of the next byte to read */
    int kind;
    int hz, channels;
    /* WAV */
    u32 data_end;
    int bytes;          /* per sample: 1 or 2 */
    /* MP3 */
    u32 junk;
} source;

static source g_src;
static mos_mp3 g_mp3;
static u8 g_win[MOS_MP3_WINDOW];
static s16 g_pcm[2 * MOS_MP3_FRAME_SAMPLES];
static int g_pcm_at, g_pcm_n;                   /* frames */

static int g_handle, g_last_handle;
static int g_paused, g_ended;
static u32 g_done;                              /* source samples taken */
static u32 g_start_ms;
static u32 g_step, g_frac;                      /* source samples per output, Q16 */
static s32 g_recip;                             /* 2^32 / step */
static s32 g_prev, g_cur, g_out, g_tail;

static u32 le16(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8; }
static u32 le32(const u8 *p) { return le16(p) | le16(p + 2) << 16; }

static int fetch(const source *s, u32 off, u8 *dst, u32 n)
{
    if (off >= s->size) {
        return 0;
    }
    if (n > s->size - off) {
        n = s->size - off;
    }
    const int got = s->read(s->ctx, off, dst, n);
    return got < 0 || (u32)got > n ? -1 : got;
}

/* ---------------------------------------------------------------- WAV -- */

/* 1 opened, 0 no WAV file, -1 one that cannot be played (compressed). */
static int open_wav(source *s)
{
    u8 b[24];
    u32 at = 12;
    int format = 0;
    if (fetch(s, 0, b, 12) != 12 || mos_memcmp(b, "RIFF", 4) != 0 ||
        mos_memcmp(b + 8, "WAVE", 4) != 0) {
        return 0;
    }
    for (int i = 0; i < 32; i++) {
        if (fetch(s, at, b, 8) != 8) {
            return -1;
        }
        const u32 len = le32(b + 4);
        if (mos_memcmp(b, "fmt ", 4) == 0) {
            if (len < 16 || fetch(s, at + 8, b, 16) != 16) {
                return -1;
            }
            const u32 hz = le32(b + 4), bits = le16(b + 14);
            s->channels = (int)le16(b + 2);
            s->hz = hz <= 48000u ? (int)hz : 0;
            s->bytes = bits == 8 ? 1 : 2;
            format = le16(b) == 1 && (bits == 8 || bits == 16) && s->hz >= 4000 &&
                     (s->channels == 1 || s->channels == 2);
        } else if (mos_memcmp(b, "data", 4) == 0) {
            if (!format) {
                return -1;              /* compressed, or data before its format */
            }
            s->at = at + 8;
            s->data_end = len > s->size - s->at ? s->size : s->at + len;
            s->kind = MOS_CLIP_WAV;
            return 1;
        }
        if (len > s->size - at - 8u) {
            return -1;
        }
        at += 8u + len + (len & 1u);
    }
    return -1;
}

static int fill_wav(source *s)
{
    const u32 frame = (u32)(s->bytes * s->channels);
    u32 want = s->data_end - s->at;
    if (want > sizeof(g_win) / frame * frame) {
        want = sizeof(g_win) / frame * frame;
    }
    const int got = fetch(s, s->at, g_win, want);
    const int n = got > 0 ? (int)((u32)got / frame) : 0;
    for (int i = 0; i < n * s->channels; i++) {
        g_pcm[i] = s->bytes == 1 ? (s16)((g_win[i] - 128) * 256)
                                 : (s16)le16(g_win + 2 * i);
    }
    s->at += (u32)n * frame;
    return n;
}

/* ---------------------------------------------------------------- MP3 -- */

/* A window on an MP3 file. */
typedef struct {
    u8 *buf;                    /* MOS_MP3_WINDOW bytes */
    int have;
} window;

static window g_play = {g_win, 0};

/* Tops the window up; -1 when nothing is left or reading failed. */
static int win_fill(window *w, source *s)
{
    if (w->have < MOS_MP3_WINDOW && s->at < s->size) {
        const int got = fetch(s, s->at, w->buf + w->have, (u32)(MOS_MP3_WINDOW - w->have));
        if (got <= 0) {
            return -1;
        }
        w->have += got;
        s->at += (u32)got;
    }
    return w->have > 4 ? 0 : -1;
}

/* Moves on after a look at the window; -1 to give the file up. */
static int win_advance(window *w, source *s, const mos_mp3_frame *f)
{
    int used = f->used;
    if (f->hz == 0) {
        /* no frame here; one may begin in the last bytes of the window */
        if (used > w->have - 4 && s->at < s->size) {
            used = w->have - 4;
        }
        s->junk += (u32)used;
        if (used <= 0 || s->junk > JUNK_MAX) {
            return -1;
        }
    } else {
        s->junk = 0;
    }
    w->have -= used;
    mos_memmove(w->buf, w->buf + used, (size_t)w->have);
    return 0;
}

/* Over the ID3v2 tag in front, if there is one. */
static u32 skip_tag(const source *s)
{
    u8 b[10];
    if (fetch(s, 0, b, 10) != 10 || b[0] != 'I' || b[1] != 'D' || b[2] != '3' ||
        ((b[6] | b[7] | b[8] | b[9]) & 0x80)) {
        return 0;
    }
    return 10u + ((u32)b[6] << 21 | (u32)b[7] << 14 | (u32)b[8] << 7 | b[9]) +
           (b[5] & 0x10 ? 10u : 0u);
}

/* An MP3 file: its rate, its length, and s->at on the frame that plays at
 * start_ms. The headers are walked in a window of its own, so a clip that is
 * playing meanwhile is not disturbed. */
static int open_mp3(source *s, u32 start_ms, u32 *length_ms)
{
    static u8 look[MOS_MP3_WINDOW];
    window w = {look, 0};
    mos_mp3_frame f;
    u32 frame_us, frames = 0, first;
    int n = 0;
    s->at = skip_tag(s);
    s->junk = 0;
    for (;;) {
        if (win_fill(&w, s) != 0) {
            return 0;
        }
        n = mos_mp3_find(w.buf, w.have, &f);
        if (n != 0) {
            break;
        }
        if (win_advance(&w, s, &f) != 0) {
            return 0;
        }
    }
    s->hz = f.hz;
    s->channels = f.channels;
    s->kind = MOS_CLIP_MP3;
    s->junk = 0;
    first = s->at - (u32)(w.have - f.offset);
    frame_us = (u32)n * 10000u / (u32)f.hz * 100u;

    /* A first frame marked Xing or Info tells the number of frames; else the
     * first bit rate is taken for all. */
    const u8 *h = w.buf + f.offset;
    const u8 *x = h + 4 + (h[1] & 8 ? (f.channels == 1 ? 17 : 32) : (f.channels == 1 ? 9 : 17));
    if (x + 12 <= w.buf + w.have &&
        (mos_memcmp(x, "Xing", 4) == 0 || mos_memcmp(x, "Info", 4) == 0) && (x[7] & 1)) {
        frames = (u32)x[8] << 24 | (u32)x[9] << 16 | (u32)x[10] << 8 | x[11];
        frames = frames > 1000000u ? 0 : frames;
    }
    if (frames != 0) {
        *length_ms = frames / 1000u * frame_us + frames % 1000u * frame_us / 1000u;
    } else {
        *length_ms = f.kbps != 0 ? (s->size - first) / (u32)f.kbps * 8u : 0;
    }

    /* A later start goes by the share of the file, in 1024 parts: right for a
     * constant bit rate, near enough for others, and quick from a card. */
    s->at = first;
    if (start_ms != 0 && *length_ms != 0) {
        const u32 all = s->size - first;
        const u32 part = start_ms >= *length_ms ? 1024u
                         : start_ms < (1u << 22) ? start_ms * 1024u / *length_ms
                                                 : start_ms / (*length_ms / 1024u + 1u);
        s->at = first + all / 1024u * part + all % 1024u * part / 1024u;
        w.have = 0;
        if (win_fill(&w, s) == 0 && mos_mp3_find(w.buf, w.have, &f) != 0) {
            s->at = s->at - (u32)w.have + (u32)f.offset;
        }
    }
    return 1;
}

static int fill_mp3(source *s)
{
    for (int i = 0; i < TRIES; i++) {
        mos_mp3_frame f;
        if (win_fill(&g_play, s) != 0) {
            return 0;
        }
        const int n = mos_mp3_decode(&g_mp3, g_play.buf, g_play.have, g_pcm, &f);
        if (win_advance(&g_play, s, &f) != 0) {
            return 0;
        }
        if (n > 0) {
            if (f.hz != s->hz) {
                return 0;               /* another file glued on */
            }
            s->channels = f.channels;   /* may change inside one file */
            return n;
        }
    }
    /* Nothing yet: a moment of silence instead of a longer search. */
    mos_memset(g_pcm, 0, 160 * sizeof(g_pcm[0]));
    return 80;
}

/* ------------------------------------------------------------- playing -- */

static int open_any(source *s, mos_clip_read read, void *ctx, u32 size, u32 start_ms,
                    u32 *length_ms)
{
    mos_memset(s, 0, sizeof(*s));
    s->read = read;
    s->ctx = ctx;
    s->size = size;
    *length_ms = 0;
    if (read == MOS_NULL) {
        return 0;
    }
    const int wav = open_wav(s);
    if (wav > 0) {
        const u32 frame = (u32)(s->bytes * s->channels), hz = (u32)s->hz;
        const u32 n = (s->data_end - s->at) / frame;
        *length_ms = n / hz * 1000u + n % hz * 1000u / hz;
        const u32 ms = start_ms > *length_ms ? *length_ms : start_ms;
        s->at += (ms / 1000u * hz + ms % 1000u * hz / 1000u) * frame;
        return 1;
    }
    return wav < 0 ? 0 : open_mp3(s, start_ms, length_ms);
}

int mos_clip_probe(mos_clip_read read, void *ctx, u32 size, u32 *length_ms)
{
    source s;
    u32 ms;
    const int ok = open_any(&s, read, ctx, size, 0, &ms);
    if (length_ms != MOS_NULL) {
        *length_ms = ms;
    }
    return ok ? s.kind : MOS_CLIP_NONE;
}

/* The next source sample, both channels in one; 0 after the end. */
static s32 next_sample(void)
{
    if (g_pcm_at >= g_pcm_n) {
        g_pcm_at = 0;
        g_pcm_n = g_handle == 0 ? 0
                  : g_src.kind == MOS_CLIP_WAV ? fill_wav(&g_src) : fill_mp3(&g_src);
        if (g_pcm_n == 0) {
            if (g_handle != 0) {
                g_ended = g_handle;
                g_handle = 0;
                g_tail = g_out;
            }
            return 0;
        }
    }
    const int i = g_pcm_at++;
    g_done++;
    return g_src.channels == 1 ? g_pcm[i] : (g_pcm[2 * i] + g_pcm[2 * i + 1]) / 2;
}

int mos_clip_play(mos_clip_read read, void *ctx, u32 size, u32 start_ms)
{
    source s;
    u32 ms;
    mos_clip_stop();
    if (!open_any(&s, read, ctx, size, start_ms, &ms)) {
        return 0;
    }
    g_src = s;
    mos_mp3_init(&g_mp3);
    g_play.have = 0;
    g_pcm_at = g_pcm_n = 0;
    g_done = 0;
    g_start_ms = start_ms > ms ? ms : start_ms;
    g_step = ((u32)s.hz << 16) / MOS_AUDIO_RATE;
    g_recip = (s32)((1u << 31) / (g_step >> 1));        /* 2^32 / step */
    g_frac = 0;
    g_prev = g_cur = 0;
    g_paused = 0;
    g_ended = 0;
    g_last_handle = g_last_handle >= 0x7fff ? 1 : g_last_handle + 1;
    g_handle = g_last_handle;
    return g_handle;
}

void mos_clip_stop(void)
{
    if (g_handle != 0 && !g_paused) {
        g_tail = g_out;                 /* fades from here, without the file */
    }
    g_handle = 0;
    g_paused = 0;
    g_ended = 0;
}

void mos_clip_pause(int paused)
{
    if (g_handle != 0 && (paused != 0) != g_paused) {
        g_tail = paused ? g_out : 0;
        g_paused = paused != 0;
    }
}

int mos_clip_current(void) { return g_handle; }
int mos_clip_paused(void) { return g_handle != 0 && g_paused; }

u32 mos_clip_time_ms(void)
{
    const u32 hz = (u32)g_src.hz;
    return g_handle == 0 ? 0 : g_start_ms + g_done / hz * 1000u + g_done % hz * 1000u / hz;
}

int mos_clip_take_ended(void)
{
    const int h = g_ended;
    g_ended = 0;
    return h;
}

int mos_clip_busy(void) { return (g_handle != 0 && !g_paused) || g_tail != 0; }

void mos_clip_mix(s32 *mix, int n)
{
    for (int i = 0; i < n; i++) {
        s32 v = 0;
        if (g_handle != 0 && !g_paused) {
            if (g_step <= 65536u) {
                /* slower than the mixer: a straight line between two samples */
                g_frac += g_step;
                while (g_frac >= 65536u) {
                    g_frac -= 65536u;
                    g_prev = g_cur;
                    g_cur = next_sample();
                }
                v = g_prev + (((g_cur - g_prev) * (s32)(g_frac >> 2)) >> 14);
            } else {
                /* faster: the mean of all samples this output covers. g_frac is
                 * what is left of the current one. */
                u32 need = g_step;
                s32 sum = 0;                    /* Q8: at most 3 * 2^23 */
                while (need > 0) {
                    if (g_frac == 0) {
                        g_cur = next_sample();
                        g_frac = 65536u;
                    }
                    const u32 take = need < g_frac ? need : g_frac;
                    sum += (g_cur * (s32)(take >> 2)) >> 6;
                    need -= take;
                    g_frac -= take;
                }
                v = (s32)(((s64)sum * g_recip) >> 24);
            }
            v = v * CLIP_GAIN / 256;
            g_out = v;
        }
        if (g_tail != 0) {
            v += g_tail;
            g_tail -= g_tail / 32 + (g_tail > 0 ? 1 : -1);      /* about 10 ms */
        }
        mix[i] += v;
    }
}
