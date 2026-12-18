/* Francis's OS - audio feed (see mos_audio_feed.h). */
#include "mos_audio_feed.h"

#include "mos_audio.h"

static s16 *buffer(mos_audio_feed *f, int index) { return f->storage + (long)index * f->frames; }

static u32 render_into(mos_audio_feed *f, int index)
{
    s16 *b = buffer(f, index);
    mos_audio_render(b, f->frames);
    for (int i = 0; i < f->frames; i++) {
        if (b[i] != 0) {
            return 0; /* this buffer carries sound */
        }
    }
    return 1; /* fully silent */
}

int mos_audio_feed_init(mos_audio_feed *f, s16 *storage, int nbuf, int frames)
{
    if (f == MOS_NULL || storage == MOS_NULL || nbuf < 2 || frames < 1) {
        return 0;
    }
    f->storage = storage;
    f->nbuf = nbuf;
    f->frames = frames;
    f->fill = 0;
    f->silent_runs = 0;
    f->completions = 0;
    return 1;
}

void mos_audio_feed_prime(mos_audio_feed *f)
{
    if (f == MOS_NULL || f->storage == MOS_NULL) {
        return;
    }
    for (int i = 0; i < f->nbuf; i++) {
        render_into(f, i);
    }
    f->fill = 0;
    f->silent_runs = 0;
}

u32 mos_audio_feed_on_complete(mos_audio_feed *f)
{
    if (f == MOS_NULL || f->storage == MOS_NULL) {
        return 0;
    }
    const u32 silent = render_into(f, f->fill);
    f->fill = f->fill + 1 >= f->nbuf ? 0 : f->fill + 1;
    f->completions++;
    f->silent_runs = silent ? f->silent_runs + 1 : 0;
    return f->silent_runs;
}

const s16 *mos_audio_feed_next_buffer(const mos_audio_feed *f)
{
    if (f == MOS_NULL || f->storage == MOS_NULL) {
        return MOS_NULL;
    }
    return f->storage + (long)f->fill * f->frames;
}
