/* Francis's OS - music player (see mos_player.h). */
#include "mos_player.h"

#include "mos_audio.h"
#include "mos_clip.h"
#include "mos_string.h"

static int ends_with(const char *name, const char *ext)
{
    const int n = (int)mos_strlen(name), e = (int)mos_strlen(ext);
    if (n <= e) {
        return 0;
    }
    for (int i = 0; i < e; i++) {
        const char c = name[n - e + i];
        if ((c >= 'A' && c <= 'Z' ? c + 32 : c) != ext[i]) {
            return 0;
        }
    }
    return 1;
}

int mos_player_can_play(const char *name)
{
    return name != MOS_NULL && (ends_with(name, ".mp3") || ends_with(name, ".wav") ||
                                ends_with(name, ".mid") || ends_with(name, ".midi"));
}

/* ctx is the file's name. */
static int read_card(void *ctx, u32 off, u8 *dst, u32 n)
{
    return mos_sd_read((const char *)ctx, off, dst, n);
}

static int start(mos_player *p, u32 at_ms)
{
    mos_clip_stop();
    p->handle = p->midi ? mos_audio_midi_play_file(read_card, p->file, p->size, 1)
                        : mos_clip_play(read_card, p->file, p->size, at_ms);
    p->state = p->handle > 0 ? MOS_PLAYER_PLAYING : MOS_PLAYER_CLOSED;
    return p->handle > 0;
}

int mos_player_open(mos_player *p, const char *file, u32 now_ms)
{
    char name[MOS_SD_NAME_LEN];
    u8 head[4];
    u32 size = 0, length = 0;
    int kind = MOS_CLIP_NONE;
    if (file == MOS_NULL || mos_strlen(file) >= sizeof(name) || !mos_sd_find(file, &size)) {
        return 0;
    }
    /* Look before the file that plays now is given up. What it is shows in its
     * content, not in its name. */
    mos_strlcpy(name, file, sizeof(name));
    const int midi = read_card(name, 0, head, 4) == 4 && mos_memcmp(head, "MThd", 4) == 0;
    if (midi ? size > MOS_AUDIO_MIDI_CAP
             : (kind = mos_clip_probe(read_card, name, size, &length)) == MOS_CLIP_NONE) {
        return 0;
    }
    mos_player_close(p);
    mos_strlcpy(p->file, name, sizeof(p->file));
    p->size = size;
    p->length_ms = length;
    p->midi = midi;
    p->wav = kind == MOS_CLIP_WAV;
    if (!start(p, 0)) {
        return 0;
    }
    mos_memset(p->bar, 0, sizeof(p->bar));
    p->bar_at = 0;
    p->bar_ms = now_ms;
    (void)mos_audio_take_peak();
    return 1;
}

void mos_player_close(mos_player *p)
{
    if (p->state == MOS_PLAYER_PLAYING || p->state == MOS_PLAYER_PAUSED) {
        if (p->midi) {
            mos_audio_midi_stop(p->handle);
        } else if (mos_clip_current() == p->handle) {
            mos_clip_stop();
        }
    }
    p->state = MOS_PLAYER_CLOSED;
    p->handle = 0;
}

static void set_paused(mos_player *p, int paused)
{
    if (p->midi) {
        mos_audio_midi_pause(p->handle, paused);
    } else {
        mos_clip_pause(paused);
    }
    p->state = paused ? MOS_PLAYER_PAUSED : MOS_PLAYER_PLAYING;
}

void mos_player_pause(mos_player *p)
{
    if (p->state == MOS_PLAYER_PLAYING) {
        set_paused(p, 1);
    }
}

void mos_player_toggle(mos_player *p, u32 now_ms)
{
    if (p->state == MOS_PLAYER_PLAYING || p->state == MOS_PLAYER_PAUSED) {
        set_paused(p, p->state == MOS_PLAYER_PLAYING);
    } else if (p->state == MOS_PLAYER_DONE) {
        (void)start(p, 0);
    }
    p->bar_ms = now_ms;
}

void mos_player_seek(mos_player *p, s32 delta_ms)
{
    if (p->state == MOS_PLAYER_CLOSED || (p->midi && delta_ms > 0)) {
        return;
    }
    const int paused = p->state == MOS_PLAYER_PAUSED;
    const u32 now = p->state == MOS_PLAYER_DONE ? p->length_ms : mos_player_time_ms(p);
    u32 to = delta_ms < 0 ? (now > (u32)-delta_ms ? now - (u32)-delta_ms : 0) : now + (u32)delta_ms;
    if (p->midi) {
        to = 0;
    } else if (p->length_ms != 0 && to >= p->length_ms) {
        if (p->state == MOS_PLAYER_DONE) {
            return;
        }
        to = p->length_ms > 500u ? p->length_ms - 500u : 0;     /* let it end by itself */
    }
    if (start(p, to) && paused) {
        set_paused(p, 1);
    }
}

u32 mos_player_time_ms(const mos_player *p)
{
    if (p->state == MOS_PLAYER_DONE) {
        return p->length_ms;
    }
    if (p->state == MOS_PLAYER_CLOSED) {
        return 0;
    }
    const u32 t = p->midi ? mos_audio_midi_time_ms(p->handle) : mos_clip_time_ms();
    return p->length_ms != 0 && t > p->length_ms ? p->length_ms : t;
}

int mos_player_tick(mos_player *p, u32 now_ms)
{
    if (p->state != MOS_PLAYER_PLAYING) {
        return 0;
    }
    if (p->midi ? !mos_audio_midi_playing(p->handle) : mos_clip_current() != p->handle) {
        (void)mos_clip_take_ended();
        p->state = MOS_PLAYER_DONE;
        mos_memset(p->bar, 0, sizeof(p->bar));
        return 1;
    }
    if (now_ms - p->bar_ms < MOS_PLAYER_BAR_MS) {
        return 0;
    }
    p->bar_ms = now_ms;
    /* by height, so the beat shows; full scale of a recording is 24576 */
    int level = (mos_audio_take_peak() + 800) / 1600;
    level = level > 15 ? 15 : level;
    p->bar[p->bar_at] = (u8)level;
    p->bar_at = (p->bar_at + 1) % MOS_PLAYER_BARS;
    return 1;
}
