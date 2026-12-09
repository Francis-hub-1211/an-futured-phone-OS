/* MasstelOS - MCR AudioBridge.
 *
 * Status: INTERFACE_ONLY. The HAL has no audio hook (mos_platform.h) and MCR
 * found no verified parameter list for vm_audio_play_bytes or
 * vm_midi_play_by_bytes, so this header defines the seam a future driver will
 * plug into and nothing more. Any call returns MCR_ERR_UNSUPPORTED today.
 *
 * The firmware does contain a full audio stack (audio_hal.c, apm_codec.c,
 * layer1_audio.c in KernelImg, see docs/TA1272_PERIPHERAL_ANALYSIS.md), but a
 * driver cannot be written from file names alone.
 */
#ifndef MCR_AUDIO_H
#define MCR_AUDIO_H

#include "mcr.h"

typedef struct {
    /* PCM: 16-bit signed mono, sample rate fixed by the driver (not guessed). */
    mcr_status (*play_pcm)(void *ctx, const u8 *pcm, u32 bytes, u16 rate_hz);
    mcr_status (*play_midi)(void *ctx, const u8 *smf, u32 bytes);
    void (*stop)(void *ctx);
    mcr_status (*set_volume)(void *ctx, int percent);
} mcr_audio_ops;

typedef struct {
    const mcr_audio_ops *ops;
    void *ctx;
    u32 plays;
    u32 refusals;
    u8 ready;
} mcr_audio;

mcr_status mcr_audio_init(mcr_audio *a, const mcr_audio_ops *ops, void *ctx);
void mcr_audio_shutdown(mcr_audio *a);
mcr_status mcr_audio_play_pcm(mcr_audio *a, const u8 *pcm, u32 bytes, u16 rate_hz);
mcr_status mcr_audio_play_midi(mcr_audio *a, const u8 *smf, u32 bytes);
void mcr_audio_stop(mcr_audio *a);
mcr_status mcr_audio_set_volume(mcr_audio *a, int percent);

#endif /* MCR_AUDIO_H */
