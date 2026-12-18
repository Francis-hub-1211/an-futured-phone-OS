/* Francis's OS - TA-1272 speaker output via the SoC VBC + external PA.
 *
 * STATUS: not implemented. The OS audio engine (src/audio) and the feed
 * (mos_audio_feed) are finished and tested, but the register-level steps below
 * need addresses that are NOT verified for the UMS9117 / TA-1272, so this
 * driver does not touch hardware and the phone stays silent
 * (mos_audio_output() == 0). See docs/hardware/TA1272_AUDIO_RESEARCH.md.
 *
 * To finish it, only the three vbc_hw_* bodies in mos_audio_vbc.c need filling
 * once these are known (and then mos_audio_set_output(1) and DEVICE VERIFIED
 * after a tone is actually heard):
 *   1. VBC register base, DAC enable/format/sample-rate sequence.
 *   2. The DMA channel that feeds the VBC DAC, cyclic over the ring buffer.
 *   3. SC2720 codec power-up over ADI, output routed to the speaker PGA.
 *   4. External PA enable (an NV-stored MIPI-style write sequence on sprd,
 *      not a single GPIO - see __sprd_codec_ext_pa_ctl / mipi_enable_config).
 */
#ifndef MOS_AUDIO_VBC_H
#define MOS_AUDIO_VBC_H

/* Set up the feed over the DMA ring and report status. Does not start output
 * while the driver is a stub; leaves mos_audio_output() at 0. */
void mos_audio_vbc_init(void);

/* Would be called from the VBC DMA buffer-complete interrupt to refill the
 * finished buffer. A no-op until the driver starts the DMA. */
void mos_audio_vbc_on_dma_complete(void);

#endif
