/* Francis's OS - sound of MRE apps: the vm_audio_*, vm_midi_* and volume calls.
 *
 * Signatures, result codes and formats are facts from the SDK header vmmm.h
 * (docs/mcr/MCR_TANKCITY_DEEP_RESEARCH.md names the sources); how games use
 * them was read from call traces of 15 games. What plays is the OS mixer:
 * MP3 and PCM WAV through mos_clip.h, MIDI through mos_audio.h. The bytes stay
 * in guest memory while they play, as on the original phones.
 *
 * A callback into the app never runs inside one of its own calls. It is noted
 * and made by mre_sound_tick, before the app's timers. So a game that starts
 * its music again from the "end of file" callback loops it, as it expects.
 *
 * vm_midi_play(resid, ...) names its file by a number only the app knows: the
 * app registers a function for that (vm_reg_res_provider), which is asked in
 * the next tick.
 *
 * INFERRED, not stated by the header: times are milliseconds; a repeat count
 * below 1 means once; vm_audio_stop/pause/resume call the function they were
 * given with the matching VM_AUDIO_RESULT_* code.
 */
#include "mre_internal.h"

#include "mos_audio.h"
#include "mos_clip.h"
#include "mos_string.h"

#define AUDIO_OK 0u
#define AUDIO_FAILED 0xffffffffu        /* VM_AUDIO_FAILED, VM_MIDI_FAILED: -1 */
#define RESULT_STOP 1u
#define RESULT_PAUSE 2u
#define RESULT_RESUME 3u
#define RESULT_END 5u                   /* VM_AUDIO_RESULT_END_OF_FILE */
#define MIDI_STOPPED 2u                 /* VM_STATE_MIDI_STOP */
#define VOLUME_MAX 6u
#define VOLUME_DEFAULT 3u

/* ------------------------------------------------------------- reading -- */

/* mos_clip_read functions. They look the bytes up on every call, so a file
 * the app deleted or an app that went away ends the sound, nothing worse. */
static int read_guest(const mre_runtime *rt, u32 addr, u32 size, u32 off, u8 *dst, u32 n)
{
    if (off >= size) {
        return 0;
    }
    n = n > size - off ? size - off : n;
    const u8 *p = mcr_arm_region_of(&rt->cpu, addr + off, n);
    if (p == MOS_NULL) {
        return -1;
    }
    mos_memcpy(dst, p, n);
    return (int)n;
}

static int read_bytes(void *ctx, u32 off, u8 *dst, u32 n)
{
    const mre_runtime *rt = (const mre_runtime *)ctx;
    return read_guest(rt, rt->snd.clip_addr, rt->snd.clip_size, off, dst, n);
}

static int read_file(void *ctx, u32 off, u8 *dst, u32 n)
{
    mre_runtime *rt = (mre_runtime *)ctx;
    u32 addr = 0, size = 0;
    if (!mre_fs_lookup(rt, rt->snd.clip_file, &addr, &size)) {
        return -1;
    }
    return read_guest(rt, addr, size, off, dst, n);
}

/* ---------------------------------------------------------------- MIDI -- */

static void midi_forget(mre_runtime *rt)
{
    if (rt->snd.midi_os > 0) {
        mos_audio_midi_stop(rt->snd.midi_os);
    }
    rt->snd.midi_os = 0;
    rt->snd.midi_id = 0;
    rt->snd.midi_cb = 0;
    rt->snd.midi_as_clip = 0;
    rt->snd.res_wanted = 0;
}

/* The file is copied by the player. 1 when it plays. */
static int midi_start(mre_runtime *rt, u32 addr, u32 len, int repeat)
{
    const u8 *smf = addr == 0 || len == 0 || len > MOS_AUDIO_MIDI_CAP
                        ? MOS_NULL : mcr_arm_region_of(&rt->cpu, addr, len);
    rt->snd.midi_os = smf == MOS_NULL ? 0 : mos_audio_midi_play(smf, len, repeat);
    return rt->snd.midi_os > 0;
}

static u32 midi_new(mre_runtime *rt, u32 cb)
{
    midi_forget(rt);
    rt->snd.last_id = rt->snd.last_id >= 0x7fffu ? 1u : rt->snd.last_id + 1u;
    rt->snd.midi_id = rt->snd.last_id;
    rt->snd.midi_cb = cb;
    return rt->snd.midi_id;
}

/* A file the player rejects still gets a handle and stays silent, so the game
 * runs on. */
static u32 play_midi_bytes(mre_runtime *rt, u32 addr, u32 len, u32 repeat, u32 cb)
{
    const u32 id = midi_new(rt, cb);
    (void)midi_start(rt, addr, len, (int)repeat);
    return id;
}

u32 mre_h_midi_play_bytes(mre_runtime *rt, const u32 *a)
{
    return play_midi_bytes(rt, a[0], a[1], a[2], a[3]);
}

/* (buf, len, start_time, repeat, path, cb): the start time is not used. */
u32 mre_h_midi_play_bytes_ex(mre_runtime *rt, const u32 *a)
{
    return play_midi_bytes(rt, a[0], a[1], a[3], mre_arg(rt, 5));
}

static u32 play_midi_res(mre_runtime *rt, u32 res, u32 repeat, u32 cb)
{
    const u32 id = midi_new(rt, cb);
    rt->snd.res_id = res;
    rt->snd.res_repeat = repeat;
    rt->snd.res_wanted = 1;
    return id;
}

u32 mre_h_midi_play(mre_runtime *rt, const u32 *a)
{
    return play_midi_res(rt, a[0], a[1], a[2]);
}

/* (resid, start_time, repeat, path, cb) */
u32 mre_h_midi_play_ex(mre_runtime *rt, const u32 *a)
{
    return play_midi_res(rt, a[0], a[2], a[4]);
}

u32 mre_h_midi_stop(mre_runtime *rt, const u32 *a)
{
    if (a[0] != 0 && a[0] == rt->snd.midi_id) {
        midi_forget(rt);
    }
    return 0;
}

u32 mre_h_midi_stop_all(mre_runtime *rt, const u32 *a)
{
    (void)a;
    midi_forget(rt);
    return 0;
}

static u32 midi_pause(mre_runtime *rt, u32 id, int paused)
{
    if (id == 0 || id != rt->snd.midi_id) {
        return AUDIO_FAILED;
    }
    if (rt->snd.midi_os > 0) {
        mos_audio_midi_pause(rt->snd.midi_os, paused);
    }
    return 0;
}

u32 mre_h_midi_pause(mre_runtime *rt, const u32 *a) { return midi_pause(rt, a[0], 1); }
u32 mre_h_midi_resume(mre_runtime *rt, const u32 *a) { return midi_pause(rt, a[0], 0); }

u32 mre_h_midi_get_time(mre_runtime *rt, const u32 *a)
{
    if (a[1] != 0) {
        const int os = a[0] == rt->snd.midi_id ? rt->snd.midi_os : 0;
        mcr_arm_write_u32(&rt->cpu, a[1], os > 0 ? mos_audio_midi_time_ms(os) : 0);
    }
    return 0;
}

/* ---------------------------------------------------------- recordings -- */

static void clip_forget(mre_runtime *rt)
{
    if (rt->snd.midi_as_clip) {
        midi_forget(rt);
    }
    mos_clip_stop();
    rt->snd.clip_os = 0;
    rt->snd.clip_cb = 0;
}

/* The bytes at addr as a recording; a MIDI file is played as one. Formats the
 * OS has no decoder for (AAC, AMR, iMelody) succeed silently, as before. */
static u32 play_clip(mre_runtime *rt, u32 addr, u32 size, mos_clip_read read, u32 start, u32 cb)
{
    clip_forget(rt);
    if (size >= 14u && size <= MOS_AUDIO_MIDI_CAP) {
        const u8 *p = mcr_arm_region_of(&rt->cpu, addr, size);
        if (p != MOS_NULL && mos_memcmp(p, "MThd", 4) == 0) {
            (void)midi_new(rt, 0);
            if (midi_start(rt, addr, size, 1)) {
                rt->snd.midi_as_clip = 1;
                rt->snd.clip_cb = cb;
            }
            return AUDIO_OK;
        }
    }
    rt->snd.clip_addr = addr;
    rt->snd.clip_size = size;
    rt->snd.clip_os = mos_clip_play(read, rt, size, start);
    rt->snd.clip_cb = rt->snd.clip_os > 0 ? cb : 0;
    return AUDIO_OK;
}

static u32 play_bytes(mre_runtime *rt, u32 addr, u32 len, u32 start, u32 cb)
{
    if (addr == 0 || len == 0 || mcr_arm_region_of(&rt->cpu, addr, len) == MOS_NULL) {
        return AUDIO_FAILED;
    }
    return play_clip(rt, addr, len, read_bytes, start, cb);
}

/* (data, len, format, start_time, path, cb). The content tells the format. */
u32 mre_h_audio_play_bytes(mre_runtime *rt, const u32 *a)
{
    return play_bytes(rt, a[0], a[1], a[3], mre_arg(rt, 5));
}

/* (data, len, format, path, cb) */
u32 mre_h_audio_play_bytes_nb(mre_runtime *rt, const u32 *a)
{
    return play_bytes(rt, a[0], a[1], 0, a[4]);
}

static u32 play_file(mre_runtime *rt, u32 wpath, u32 start, u32 cb)
{
    u32 addr = 0, size = 0;
    if (!mre_fs_path(rt, wpath, rt->snd.clip_file) ||
        !mre_fs_lookup(rt, rt->snd.clip_file, &addr, &size) || size == 0) {
        return AUDIO_FAILED;
    }
    return play_clip(rt, addr, size, read_file, start, cb);
}

u32 mre_h_audio_play_file(mre_runtime *rt, const u32 *a)
{
    return play_file(rt, a[0], 0, a[1]);
}

/* (name, start_time, path, cb) */
u32 mre_h_audio_play_file_ex(mre_runtime *rt, const u32 *a)
{
    return play_file(rt, a[0], a[1], a[3]);
}

static void later(mre_runtime *rt, u32 cb, u32 result)
{
    rt->snd.later_cb = cb;
    rt->snd.later_result = result;
}

u32 mre_h_audio_stop(mre_runtime *rt, const u32 *a)
{
    clip_forget(rt);
    later(rt, a[0], RESULT_STOP);
    return AUDIO_OK;
}

u32 mre_h_audio_stop_all(mre_runtime *rt, const u32 *a)
{
    (void)a;
    clip_forget(rt);
    return AUDIO_OK;
}

static u32 clip_pause(mre_runtime *rt, int paused, u32 cb)
{
    if (rt->snd.midi_as_clip) {
        mos_audio_midi_pause(rt->snd.midi_os, paused);
    } else {
        mos_clip_pause(paused);
    }
    later(rt, cb, paused ? RESULT_PAUSE : RESULT_RESUME);
    return AUDIO_OK;
}

u32 mre_h_audio_pause(mre_runtime *rt, const u32 *a) { return clip_pause(rt, 1, a[0]); }
u32 mre_h_audio_resume(mre_runtime *rt, const u32 *a) { return clip_pause(rt, 0, a[0]); }

u32 mre_h_audio_get_time(mre_runtime *rt, const u32 *a)
{
    (void)a;
    return rt->snd.midi_as_clip ? mos_audio_midi_time_ms(rt->snd.midi_os) : mos_clip_time_ms();
}

typedef struct {
    const mre_runtime *rt;
    u32 addr, size;
} span;

static int read_span(void *ctx, u32 off, u8 *dst, u32 n)
{
    const span *s = (const span *)ctx;
    return read_guest(s->rt, s->addr, s->size, off, dst, n);
}

static u32 duration(mre_runtime *rt, u32 addr, u32 size)
{
    span s = {rt, addr, size};
    u32 ms = 0;
    if (addr == 0 || size == 0 || mos_clip_probe(read_span, &s, size, &ms) == MOS_CLIP_NONE) {
        return AUDIO_FAILED;
    }
    return ms;
}

u32 mre_h_audio_bytes_duration(mre_runtime *rt, const u32 *a) { return duration(rt, a[0], a[1]); }

u32 mre_h_audio_duration(mre_runtime *rt, const u32 *a)
{
    char name[MRE_FS_NAME];
    u32 addr = 0, size = 0;
    if (!mre_fs_path(rt, a[0], name) || !mre_fs_lookup(rt, name, &addr, &size)) {
        return AUDIO_FAILED;
    }
    return duration(rt, addr, size);
}

u32 mre_h_audio_beep(mre_runtime *rt, const u32 *a)
{
    (void)rt;
    (void)a;
    (void)mos_audio_tone(1000, 120, 140, MOS_WAVE_SQUARE);
    return 0;
}

/* -------------------------------------------------------------- volume -- */

/* 0..6. Many games never set it, and the OS has a volume of its own, so the
 * default (3) and above are full; below it the game is quieter. */
static void apply_volume(const mre_runtime *rt)
{
    static const u16 k_gain[VOLUME_DEFAULT] = {0, 90, 160};
    mos_audio_set_app_gain(rt->snd.volume < VOLUME_DEFAULT ? k_gain[rt->snd.volume] : 256);
}

u32 mre_h_set_volume(mre_runtime *rt, const u32 *a)
{
    const s32 v = (s32)a[0];
    rt->snd.volume = (u8)(v < 0 ? 0 : (v > (s32)VOLUME_MAX ? VOLUME_MAX : (u32)v));
    apply_volume(rt);
    return 0;
}

u32 mre_h_get_volume(mre_runtime *rt, const u32 *a)
{
    (void)a;
    return rt->snd.volume;
}

/* ----------------------------------------------------------- lifecycle -- */

void mre_sound_reset(mre_runtime *rt)
{
    mos_memset(&rt->snd, 0, sizeof(rt->snd));
    rt->snd.volume = VOLUME_DEFAULT;
    apply_volume(rt);
}

/* Asks the app for the file vm_midi_play named, and plays it. */
static mcr_status play_wanted(mre_runtime *rt, u32 budget)
{
    u32 addr = 0, len = 0;
    const u32 id = rt->snd.midi_id;
    rt->snd.res_wanted = 0;
    if (rt->snd.provider == 0) {
        return MCR_OK;
    }
    if (rt->snd.len_slot == 0) {
        rt->snd.len_slot = mre_mem_alloc(rt, 4);
        if (rt->snd.len_slot == 0) {
            return MCR_OK;
        }
    }
    mcr_arm_write_u32(&rt->cpu, rt->snd.len_slot, 0);
    const mcr_status st = mre_event_call_ret(rt, rt->snd.provider, rt->snd.res_id,
                                             rt->snd.len_slot, 0, budget, &addr);
    if (st != MCR_OK || rt->exit_requested || rt->snd.midi_id != id) {
        return st;
    }
    if (mcr_arm_read_u32(&rt->cpu, rt->snd.len_slot, &len)) {
        (void)midi_start(rt, addr, len, (int)rt->snd.res_repeat);
    }
    return MCR_OK;
}

mcr_status mre_sound_tick(mre_runtime *rt, u32 budget)
{
    mcr_status st = MCR_OK;
    if (rt->snd.res_wanted) {
        st = play_wanted(rt, budget);
    }
    if (st == MCR_OK && rt->snd.later_cb != 0 && !rt->exit_requested) {
        const u32 cb = rt->snd.later_cb;
        rt->snd.later_cb = 0;
        st = mre_event_call(rt, cb, rt->snd.later_result, 0, 0, budget);
    }
    if (st == MCR_OK && rt->snd.midi_os > 0 && !rt->exit_requested &&
        !mos_audio_midi_playing(rt->snd.midi_os)) {
        const u32 id = rt->snd.midi_id, midi_cb = rt->snd.midi_cb;
        const u32 clip_cb = rt->snd.midi_as_clip ? rt->snd.clip_cb : 0;
        rt->snd.midi_os = 0;
        rt->snd.midi_as_clip = 0;
        if (clip_cb != 0) {
            st = mre_event_call(rt, clip_cb, RESULT_END, 0, 0, budget);
        } else if (midi_cb != 0) {
            st = mre_event_call(rt, midi_cb, id, MIDI_STOPPED, 0, budget);
        }
    }
    if (st == MCR_OK && rt->snd.clip_os > 0 && !rt->exit_requested) {
        if (mos_clip_take_ended() == rt->snd.clip_os) {
            const u32 cb = rt->snd.clip_cb;
            rt->snd.clip_os = 0;
            rt->snd.clip_cb = 0;
            if (cb != 0) {
                st = mre_event_call(rt, cb, RESULT_END, 0, 0, budget);
            }
        }
    }
    return st;
}
