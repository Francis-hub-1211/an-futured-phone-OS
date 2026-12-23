/* Francis's OS - audio service (see mos_audio.h). */
#include "mos_audio.h"

#include "mos_clip.h"
#include "mos_string.h"

/* Phase step per sample for MIDI notes 0..127 at MOS_AUDIO_RATE:
 * round(440 * 2^((n - 69) / 12) * 2^32 / 16000). Generated, not hand-tuned. */
static const u32 k_note_step[128] = {
    0x00217cf2u, 0x00237ab8u, 0x002596cfu, 0x0027d302u, 0x002a313cu, 0x002cb383u,
    0x002f5bfau, 0x00322ce8u, 0x003528b4u, 0x003851ecu, 0x003bab41u, 0x003f3791u,
    0x0042f9e5u, 0x0046f571u, 0x004b2d9du, 0x004fa605u, 0x00546279u, 0x00596705u,
    0x005eb7f4u, 0x006459d0u, 0x006a5169u, 0x0070a3d7u, 0x00775682u, 0x007e6f23u,
    0x0085f3c9u, 0x008deae2u, 0x00965b3au, 0x009f4c09u, 0x00a8c4f1u, 0x00b2ce0bu,
    0x00bd6fe9u, 0x00c8b3a0u, 0x00d4a2d1u, 0x00e147aeu, 0x00eead04u, 0x00fcde46u,
    0x010be792u, 0x011bd5c3u, 0x012cb675u, 0x013e9812u, 0x015189e3u, 0x01659c16u,
    0x017adfd1u, 0x01916740u, 0x01a945a2u, 0x01c28f5cu, 0x01dd5a08u, 0x01f9bc8bu,
    0x0217cf25u, 0x0237ab87u, 0x02596ceau, 0x027d3025u, 0x02a313c6u, 0x02cb382cu,
    0x02f5bfa3u, 0x0322ce81u, 0x03528b45u, 0x03851eb8u, 0x03bab411u, 0x03f37917u,
    0x042f9e4au, 0x046f570eu, 0x04b2d9d4u, 0x04fa604au, 0x0546278cu, 0x05967058u,
    0x05eb7f46u, 0x06459d02u, 0x06a5168au, 0x070a3d71u, 0x07756822u, 0x07e6f22du,
    0x085f3c94u, 0x08deae1cu, 0x0965b3a8u, 0x09f4c093u, 0x0a8c4f17u, 0x0b2ce0afu,
    0x0bd6fe8bu, 0x0c8b3a03u, 0x0d4a2d14u, 0x0e147ae1u, 0x0eead044u, 0x0fcde45au,
    0x10be7928u, 0x11bd5c38u, 0x12cb6750u, 0x13e98127u, 0x15189e2eu, 0x1659c15eu,
    0x17adfd16u, 0x19167406u, 0x1a945a27u, 0x1c28f5c3u, 0x1dd5a088u, 0x1f9bc8b5u,
    0x217cf24fu, 0x237ab870u, 0x2596ce9fu, 0x27d3024eu, 0x2a313c5cu, 0x2cb382bcu,
    0x2f5bfa2du, 0x322ce80du, 0x3528b44fu, 0x3851eb85u, 0x3bab410fu, 0x3f379169u,
    0x42f9e49fu, 0x46f570dfu, 0x4b2d9d3eu, 0x4fa6049cu, 0x546278b9u, 0x59670579u,
    0x5eb7f459u, 0x6459d01au, 0x6a51689eu, 0x70a3d70au, 0x7756821eu, 0x7e6f22d3u,
    0x85f3c93eu, 0x8deae1beu, 0x965b3a7cu, 0x9f4c0938u, 0xa8c4f172u, 0xb2ce0af2u,
    0xbd6fe8b2u, 0xc8b3a033u,
};

#define ENV_MAX 4096
#define ENV_ATTACK 128   /* 32 samples = 2 ms to full */
#define ENV_RELEASE 26   /* ~160 samples = 10 ms to silence: no clicks */

typedef struct {
    u32 phase;
    u32 step;
    u32 left;    /* samples before release, for timed tones */
    u32 age;     /* allocation order, oldest is stolen first */
    u32 lfsr;
    u16 env;
    u8 vol;
    u8 wave;
    u8 active;
    u8 releasing;
    u8 held;     /* MIDI note: sounds until note-off */
    u8 midi;     /* owned by the MIDI player */
    u8 ch;
    u8 note;
} voice;

static voice g_v[MOS_AUDIO_VOICES];
static u32 g_age;
static int g_master = 256;
static int g_output;
static int g_level = MOS_AUDIO_LEVEL_DEFAULT;
static int g_hw_volume;
static int g_app_gain = 256;     /* the volume a game asked for */
static s32 g_peak;

/* ------------------------------------------------------------ voices -- */

static voice *alloc_voice(void)
{
    voice *best = &g_v[0];
    for (int i = 0; i < MOS_AUDIO_VOICES; i++) {
        if (!g_v[i].active) {
            best = &g_v[i];
            break;
        }
        if (g_v[i].age < best->age) {
            best = &g_v[i];
        }
    }
    mos_memset(best, 0, sizeof(*best));
    best->age = ++g_age;
    best->active = 1;
    best->lfsr = 0xACE1u;
    return best;
}

static s32 voice_sample(voice *v)
{
    s32 base;
    if (v->wave == MOS_WAVE_TRIANGLE) {
        const s32 t = (s32)(v->phase >> 16);           /* 0..65535 */
        base = (t < 32768 ? t : 65535 - t) * 2 - 32767; /* -32767..32767 */
        base >>= 1;                                    /* Q14 */
        v->phase += v->step;
    } else if (v->wave == MOS_WAVE_NOISE) {
        const u32 before = v->phase;
        v->phase += v->step;
        if (v->phase < before) { /* one LFSR step per wrap: pitch-ish noise */
            const u32 bit = (v->lfsr ^ (v->lfsr >> 2) ^ (v->lfsr >> 3) ^ (v->lfsr >> 5)) & 1u;
            v->lfsr = (v->lfsr >> 1) | (bit << 15);
        }
        base = (v->lfsr & 1u) ? 16384 : -16384;
    } else {
        base = (v->phase & 0x80000000u) ? 16384 : -16384;
        v->phase += v->step;
    }

    if (v->releasing) {
        v->env = v->env > ENV_RELEASE ? (u16)(v->env - ENV_RELEASE) : 0;
        if (v->env == 0) {
            v->active = 0;
        }
    } else {
        if (v->env < ENV_MAX) {
            v->env = v->env + ENV_ATTACK < ENV_MAX ? (u16)(v->env + ENV_ATTACK) : ENV_MAX;
        }
        if (!v->held) {
            if (v->left == 0) {
                v->releasing = 1;
            } else {
                v->left--;
            }
        }
    }
    /* Q14 * vol/256 * env/4096 / 2: one full voice peaks near -12 dBFS, four
     * reach full scale, more are clipped by the mixer. */
    return ((base * v->vol) >> 8) * v->env >> 13;
}

void mos_audio_set_output(int present) { g_output = present ? 1 : 0; }
int mos_audio_output(void) { return g_output; }

void mos_audio_set_master(int vol)
{
    g_master = vol < 0 ? 0 : (vol > 256 ? 256 : vol);
}

int mos_audio_master(void) { return g_master; }

static void apply_level(void)
{
    /* about 4 dB a step, 0 dB at the top */
    static const u16 k_curve[MOS_AUDIO_LEVEL_MAX + 1] = {0, 6, 10, 16, 25, 40, 64, 102, 161, 256};
    g_master = g_hw_volume && g_level > 0 ? 256 : k_curve[g_level];
}

void mos_audio_set_level(int level)
{
    g_level = level < 0 ? 0 : (level > MOS_AUDIO_LEVEL_MAX ? MOS_AUDIO_LEVEL_MAX : level);
    apply_level();
}

int mos_audio_level(void) { return g_level; }

void mos_audio_set_hw_volume(int hw)
{
    g_hw_volume = hw != 0;
    apply_level();
}

int mos_audio_tone(int freq_hz, int ms, int vol, int wave)
{
    if (freq_hz < 20 || freq_hz > 8000 || ms <= 0 || ms > 60000 || vol < 0 || vol > 255 ||
        wave < MOS_WAVE_SQUARE || wave > MOS_WAVE_NOISE) {
        return -1;
    }
    voice *v = alloc_voice();
    /* step = f * 2^32 / 16000 = f * 268435.456; f <= 8000 keeps this in u32. */
    v->step = (u32)freq_hz * 268435u + ((u32)freq_hz * 456u) / 1000u;
    v->left = (u32)ms * (MOS_AUDIO_RATE / 1000);
    v->vol = (u8)vol;
    v->wave = (u8)wave;
    return (int)(v - g_v);
}

int mos_audio_active(void)
{
    int n = 0;
    for (int i = 0; i < MOS_AUDIO_VOICES; i++) {
        n += g_v[i].active;
    }
    return n;
}

/* -------------------------------------------------------------- MIDI -- */

#define MIDI_TRACKS 16
#define MIDI_MAX_DT 0x00FFFFFFu

typedef struct {
    u32 pos;
    u32 end;
    u32 next_tick;
    u8 status;
    u8 done;
} mtrack;

static u8 g_midi[MOS_AUDIO_MIDI_CAP];
static u32 g_midi_len;
static mtrack g_tr[MIDI_TRACKS];
static int g_tracks;
static u16 g_division;
static u32 g_spt_q16;      /* samples per tick, Q16 */
static u64 g_wait_q16;     /* samples (Q16) until the next event tick */
static u32 g_cur_tick;
static u32 g_played;       /* samples in this pass */
static int g_handle;
static int g_playing;
static int g_paused;
static int g_repeat;
static int g_pass;
static u8 g_chvol[16];

static void set_tempo(u32 us_per_quarter)
{
    if (us_per_quarter == 0) {
        us_per_quarter = 500000;
    }
    /* samples/tick = us * 16000 / (div * 1e6) = (us * 2) / (div * 125).
     * Integer part and 16 fraction bits by 32-bit long division (the ARM
     * build has no 64-bit divide helper). */
    const u32 num = us_per_quarter * 2u; /* us <= 2^24, fits */
    const u32 den = (u32)g_division * 125u;
    u32 ip = num / den;
    u32 r = num % den;
    const u32 f1 = (r << 8) / den; /* den < 2^23, r << 8 < 2^31 */
    r = (r << 8) % den;
    const u32 f2 = (r << 8) / den;
    if (ip > 0x7FFFu) {
        ip = 0x7FFFu;
    }
    g_spt_q16 = (ip << 16) | (f1 << 8) | f2;
}

static int read_u8(mtrack *t, u8 *out)
{
    if (t->pos >= t->end) {
        t->done = 1;
        return 0;
    }
    *out = g_midi[t->pos++];
    return 1;
}

static int read_var(mtrack *t, u32 *out)
{
    u32 v = 0;
    for (int i = 0; i < 4; i++) {
        u8 b;
        if (!read_u8(t, &b)) {
            return 0;
        }
        v = (v << 7) | (b & 0x7Fu);
        if (!(b & 0x80u)) {
            *out = v;
            return 1;
        }
    }
    t->done = 1; /* longer than 4 bytes: corrupt */
    return 0;
}

static void read_delta(mtrack *t)
{
    u32 dt;
    if (!read_var(t, &dt)) {
        return;
    }
    if (dt > MIDI_MAX_DT) {
        dt = MIDI_MAX_DT;
    }
    t->next_tick += dt;
}

static void midi_release(int ch, int note)
{
    for (int i = 0; i < MOS_AUDIO_VOICES; i++) {
        voice *v = &g_v[i];
        if (v->active && v->midi && !v->releasing && v->held && (ch < 0 || v->ch == ch) &&
            (note < 0 || v->note == note)) {
            v->releasing = 1;
        }
    }
}

static void midi_note_on(int ch, int note, int vel)
{
    voice *v = alloc_voice();
    v->midi = 1;
    v->ch = (u8)ch;
    v->note = (u8)note;
    int vol = vel * g_chvol[ch] / 64; /* 0..252 */
    if (ch == 9) {
        /* General MIDI drums: a short noise burst, pitch from the note. */
        v->wave = MOS_WAVE_NOISE;
        v->step = k_note_step[note] << 2;
        v->left = 60u * (MOS_AUDIO_RATE / 1000);
        vol = vol * 3 / 4;
    } else {
        v->wave = (ch & 1) ? MOS_WAVE_TRIANGLE : MOS_WAVE_SQUARE;
        v->step = k_note_step[note];
        v->held = 1;
    }
    v->vol = (u8)(vol > 255 ? 255 : vol);
}

static void midi_event(mtrack *t)
{
    u8 b;
    if (!read_u8(t, &b)) {
        return;
    }
    u8 status;
    u8 d1;
    if (b < 0x80u) {
        if (t->status == 0) {
            t->done = 1; /* running status with nothing to run */
            return;
        }
        status = t->status;
        d1 = b;
    } else if (b < 0xF0u) {
        status = b;
        t->status = b;
        if (!read_u8(t, &d1)) {
            return;
        }
    } else if (b == 0xFFu) {
        u8 type;
        u32 len;
        if (!read_u8(t, &type) || !read_var(t, &len)) {
            return;
        }
        if (len > t->end - t->pos) {
            t->done = 1;
            return;
        }
        if (type == 0x51u && len == 3) {
            const u8 *p = &g_midi[t->pos];
            set_tempo(((u32)p[0] << 16) | ((u32)p[1] << 8) | p[2]);
        } else if (type == 0x2Fu) {
            t->done = 1;
        }
        t->pos += len;
        return;
    } else if (b == 0xF0u || b == 0xF7u) {
        u32 len;
        if (!read_var(t, &len)) {
            return;
        }
        if (len > t->end - t->pos) {
            t->done = 1;
            return;
        }
        t->pos += len;
        return;
    } else {
        t->done = 1; /* system real-time/common bytes do not belong in a file */
        return;
    }

    const int ch = status & 0x0F;
    const int kind = status & 0xF0;
    if (kind == 0xC0 || kind == 0xD0) {
        return; /* program change, channel pressure: one data byte, ignored */
    }
    u8 d2;
    if (!read_u8(t, &d2)) {
        return;
    }
    d1 &= 0x7F;
    d2 &= 0x7F;
    if (kind == 0x90 && d2 > 0) {
        midi_note_on(ch, d1, d2);
    } else if (kind == 0x80 || kind == 0x90) {
        midi_release(ch, d1);
    } else if (kind == 0xB0) {
        if (d1 == 7) {
            g_chvol[ch] = d2;
        } else if (d1 == 120 || d1 == 123) {
            midi_release(ch, -1);
        }
    }
    /* 0xA0 aftertouch, 0xE0 pitch bend: ignored. */
}

static u32 be32(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }

/* Locate the tracks and reset timing. Returns 0 if the header is unusable. */
static int midi_rewind(void)
{
    if (g_midi_len < 14 || mos_memcmp(g_midi, "MThd", 4) != 0) {
        return 0;
    }
    const u32 hlen = be32(g_midi + 4);
    if (hlen < 6 || hlen > g_midi_len - 8) {
        return 0;
    }
    const u32 format = ((u32)g_midi[8] << 8) | g_midi[9];
    const u32 ntrk = ((u32)g_midi[10] << 8) | g_midi[11];
    const u32 div = ((u32)g_midi[12] << 8) | g_midi[13];
    if (format > 1 || ntrk == 0 || div == 0 || (div & 0x8000u)) {
        return 0; /* format 2 and SMPTE timing are not supported */
    }
    g_division = (u16)div;
    u32 pos = 8 + hlen;
    g_tracks = 0;
    for (u32 i = 0; i < ntrk && g_tracks < MIDI_TRACKS; i++) {
        if (g_midi_len - pos < 8) {
            break;
        }
        const u32 len = be32(g_midi + pos + 4);
        const u32 body = pos + 8;
        const u32 avail = g_midi_len - body;
        if (mos_memcmp(g_midi + pos, "MTrk", 4) == 0) {
            mtrack *t = &g_tr[g_tracks++];
            t->pos = body;
            t->end = body + (len < avail ? len : avail);
            t->next_tick = 0;
            t->status = 0;
            t->done = 0;
            read_delta(t);
        }
        if (len >= avail) {
            break;
        }
        pos = body + len;
    }
    if (g_tracks == 0) {
        return 0;
    }
    for (int c = 0; c < 16; c++) {
        g_chvol[c] = 100;
    }
    set_tempo(500000);
    g_cur_tick = 0;
    g_wait_q16 = 0;
    g_played = 0;
    return 1;
}

static int read_mem(void *ctx, u32 off, u8 *dst, u32 n)
{
    mos_memcpy(dst, (const u8 *)ctx + off, n);
    return (int)n;
}

int mos_audio_midi_play(const u8 *smf, u32 len, int repeat)
{
    return mos_audio_midi_play_file(smf == MOS_NULL ? MOS_NULL : read_mem, (void *)(uintptr_t)smf,
                                    len, repeat);
}

int mos_audio_midi_play_file(mos_clip_read read, void *ctx, u32 len, int repeat)
{
    if (g_playing) {
        midi_release(-1, -1);
        g_playing = 0;
    }
    g_midi_len = 0;
    if (read == MOS_NULL || len == 0 || len > MOS_AUDIO_MIDI_CAP ||
        read(ctx, 0, g_midi, len) != (int)len) {
        return 0;
    }
    g_midi_len = len;
    if (!midi_rewind()) {
        g_midi_len = 0;
        return 0;
    }
    g_repeat = repeat < 1 ? 1 : repeat;
    g_pass = 0;
    g_paused = 0;
    g_playing = 1;
    g_handle = g_handle >= 0x7FFF ? 1 : g_handle + 1;
    return g_handle;
}

void mos_audio_midi_stop(int handle)
{
    if (handle == g_handle && g_playing) {
        midi_release(-1, -1);
        g_playing = 0;
    }
}

void mos_audio_midi_pause(int handle, int paused)
{
    if (handle == g_handle && g_playing) {
        g_paused = paused ? 1 : 0;
        if (g_paused) {
            midi_release(-1, -1);
        }
    }
}

int mos_audio_midi_playing(int handle) { return handle == g_handle && g_playing; }

u32 mos_audio_midi_time_ms(int handle)
{
    return handle == g_handle ? g_played / (MOS_AUDIO_RATE / 1000) : 0;
}

/* Run every event due at the current tick, then work out the wait to the
 * next one. Ends the pass (repeat or stop) when every track is done. */
static void midi_advance(void)
{
    for (int guard = 0; guard < 4096 && g_playing; guard++) {
        u32 next = 0xFFFFFFFFu;
        int live = 0;
        for (int i = 0; i < g_tracks; i++) {
            mtrack *t = &g_tr[i];
            while (!t->done && t->next_tick == g_cur_tick) {
                midi_event(t);
                if (!t->done) {
                    read_delta(t);
                }
            }
            if (!t->done) {
                live = 1;
                if (t->next_tick < next) {
                    next = t->next_tick;
                }
            }
        }
        if (!live) {
            midi_release(-1, -1);
            if (++g_pass < g_repeat && midi_rewind()) {
                continue;
            }
            g_playing = 0;
            return;
        }
        if (next > g_cur_tick) {
            g_wait_q16 += (u64)(next - g_cur_tick) * g_spt_q16;
            g_cur_tick = next;
            if ((g_wait_q16 >> 16) > 0) {
                return;
            }
        }
    }
}

/* ------------------------------------------------------------ render -- */

void mos_audio_init(void)
{
    mos_memset(g_v, 0, sizeof(g_v));
    g_age = 0;
    g_playing = 0;
    g_paused = 0;
    g_midi_len = 0;
    g_app_gain = 256;
    mos_clip_stop();
    apply_level();
}

void mos_audio_stop_all(void)
{
    for (int i = 0; i < MOS_AUDIO_VOICES; i++) {
        if (g_v[i].active) {
            g_v[i].releasing = 1;
            g_v[i].held = 0;
        }
    }
    g_playing = 0;
    mos_clip_stop();
}

int mos_audio_busy(void)
{
    return (g_playing && !g_paused) || mos_audio_active() > 0 || mos_clip_busy();
}

int mos_audio_take_peak(void)
{
    const s32 p = g_peak > 32767 ? 32767 : g_peak;
    g_peak = 0;
    return (int)p;
}

void mos_audio_set_app_gain(int gain)
{
    g_app_gain = gain < 0 ? 0 : (gain > 256 ? 256 : gain);
}

#define BLOCK 64

void mos_audio_render(s16 *out, int frames)
{
    int done = 0;
    while (done < frames) {
        int n = frames - done;
        if (g_playing && !g_paused) {
            if ((g_wait_q16 >> 16) == 0) {
                midi_advance();
            }
            if (g_playing) {
                const u64 whole = g_wait_q16 >> 16;
                if (whole > 0 && whole < (u64)n) {
                    n = (int)whole;
                }
            }
        }
        if (n > BLOCK) {
            n = BLOCK;
        }
        s32 app[BLOCK], own[BLOCK];     /* music and the game's; the OS's notes */
        mos_memset(app, 0, sizeof(app));
        mos_memset(own, 0, sizeof(own));
        for (int i = 0; i < MOS_AUDIO_VOICES; i++) {
            s32 *to = g_v[i].midi ? app : own;
            for (int s = 0; s < n && g_v[i].active; s++) {
                to[s] += voice_sample(&g_v[i]);
            }
        }
        if (mos_clip_busy()) {
            mos_clip_mix(app, n);
        }
        for (int s = 0; s < n; s++) {
            s32 mix = own[s] + ((app[s] * g_app_gain) >> 8);
            const s32 loud = mix < 0 ? -mix : mix;
            g_peak = loud > g_peak ? loud : g_peak;
            mix = (mix * g_master) >> 8;
            if (mix > 32767) {
                mix = 32767;
            } else if (mix < -32768) {
                mix = -32768;
            }
            out[done + s] = (s16)mix;
        }
        if (g_playing && !g_paused) {
            const u64 used = (u64)n << 16;
            g_wait_q16 = g_wait_q16 > used ? g_wait_q16 - used : 0;
            g_played += (u32)n;
        }
        done += n;
    }
}
