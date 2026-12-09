/* MasstelOS - MCR AudioBridge implementation (interface only). */
#include "mcr_audio.h"

mcr_status mcr_audio_init(mcr_audio *a, const mcr_audio_ops *ops, void *ctx)
{
    if (a == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    a->ops = ops;
    a->ctx = ctx;
    a->plays = 0;
    a->refusals = 0;
    a->ready = 1;
    return MCR_OK;
}

void mcr_audio_shutdown(mcr_audio *a)
{
    if (a == MOS_NULL) {
        return;
    }
    a->ops = MOS_NULL;
    a->ctx = MOS_NULL;
    a->ready = 0;
}

mcr_status mcr_audio_play_pcm(mcr_audio *a, const u8 *pcm, u32 bytes, u16 rate_hz)
{
    if (a == MOS_NULL || !a->ready || pcm == MOS_NULL || bytes == 0 || rate_hz == 0) {
        return MCR_ERR_ARG;
    }
    if (a->ops == MOS_NULL || a->ops->play_pcm == MOS_NULL) {
        a->refusals++;
        return MCR_ERR_UNSUPPORTED;
    }
    a->plays++;
    return a->ops->play_pcm(a->ctx, pcm, bytes, rate_hz);
}

mcr_status mcr_audio_play_midi(mcr_audio *a, const u8 *smf, u32 bytes)
{
    if (a == MOS_NULL || !a->ready || smf == MOS_NULL || bytes == 0) {
        return MCR_ERR_ARG;
    }
    if (a->ops == MOS_NULL || a->ops->play_midi == MOS_NULL) {
        a->refusals++;
        return MCR_ERR_UNSUPPORTED;
    }
    a->plays++;
    return a->ops->play_midi(a->ctx, smf, bytes);
}

void mcr_audio_stop(mcr_audio *a)
{
    if (a == MOS_NULL || !a->ready || a->ops == MOS_NULL || a->ops->stop == MOS_NULL) {
        return;
    }
    a->ops->stop(a->ctx);
}

mcr_status mcr_audio_set_volume(mcr_audio *a, int percent)
{
    if (a == MOS_NULL || !a->ready || percent < 0 || percent > 100) {
        return MCR_ERR_ARG;
    }
    if (a->ops == MOS_NULL || a->ops->set_volume == MOS_NULL) {
        a->refusals++;
        return MCR_ERR_UNSUPPORTED;
    }
    return a->ops->set_volume(a->ctx, percent);
}
