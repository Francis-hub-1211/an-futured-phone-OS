/* Francis's OS - TA-1272 speaker output via VBC + external PA (see
 * mos_audio_vbc.h). Stub: no verified registers, so no MMIO, no sound.
 *
 * The structure is complete: a double-buffer ring, the feed that keeps it full
 * from the OS mixer, and the three hardware steps isolated as vbc_hw_*. Only
 * those three bodies are missing, and each names exactly what it needs. Until
 * they exist this file must not write to any address - a wrong audio/PMIC
 * register can hang the SoC or stress the power path - so mos_audio_vbc_init()
 * leaves the output disabled and nothing here runs on the device. */
#include "mos_audio_vbc.h"

#include "mos_audio.h"
#include "mos_audio_feed.h"
#include "mos_platform.h"

/* 4 x 10 ms at 16 kHz: a 40 ms ring, ~100 refill interrupts per second. The
 * numbers are the driver's own choice and do not depend on the hardware. */
#define VBC_BUFS 4
#define VBC_FRAMES (MOS_AUDIO_RATE / 100)

static s16 g_ring[VBC_BUFS * VBC_FRAMES];
static mos_audio_feed g_feed;
static int g_started;

/* --- hardware steps: unimplemented, no verified addresses --------------- */

/* Program the VBC DAC (base/clock/format/rate UNKNOWN) and start the cyclic
 * DMA over g_ring (DMA channel UNKNOWN); power up the SC2720 codec over ADI
 * and route it to the speaker PGA (ADI base and codec registers UNKNOWN).
 * Returns 1 when it has really started output; 0 while unimplemented. */
static int vbc_hw_start(int rate_hz)
{
    (void)rate_hz;
    return 0;
}

/* Stop the DMA and mute the VBC DAC. */
static void vbc_hw_stop(void) {}

/* Enable or disable the external speaker amplifier. On sprd this replays an
 * NV-stored MIPI-style write sequence (__sprd_codec_ext_pa_ctl), not a single
 * GPIO level; the sequence is UNKNOWN. */
static void ext_pa_set(int on) { (void)on; }

/* --- public ------------------------------------------------------------- */

void mos_audio_vbc_init(void)
{
    mos_audio_feed_init(&g_feed, g_ring, VBC_BUFS, VBC_FRAMES);
    mos_audio_feed_prime(&g_feed); /* harmless: renders silence into the ring */

    if (vbc_hw_start(MOS_AUDIO_RATE)) {
        ext_pa_set(1);
        mos_audio_set_output(1);
        g_started = 1;
        mos_log("audio: VBC output started\n");
    } else {
        /* Honest default: the device has no verified audio driver yet. */
        mos_audio_set_output(0);
        g_started = 0;
        mos_log("audio: no VBC driver (registers unverified); silent\n");
    }
}

void mos_audio_vbc_on_dma_complete(void)
{
    if (!g_started) {
        return;
    }
    if (mos_audio_feed_on_complete(&g_feed) * VBC_FRAMES > MOS_AUDIO_RATE / 2) {
        /* Half a second of silence: drop the amplifier to save power. The
         * next sound re-primes and restarts (handled when a real backend
         * exists). */
        ext_pa_set(0);
        vbc_hw_stop();
        g_started = 0;
    }
}
