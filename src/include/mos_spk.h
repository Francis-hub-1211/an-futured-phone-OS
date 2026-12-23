/* Francis's OS - loudspeaker path of the SC2720 PMIC (analog side).
 *
 * The UMS9117 sends sound to the audio codec inside the SC2720, whose own
 * speaker amplifier drives the loudspeaker; t117_audio.c has the digital side.
 *
 * Where the facts come from (register numbers, bits, order, waits; the code
 * here is written for this OS):
 *   - FPLinux, platforms/ums9117 sound driver (GPL-2.0; read for facts only).
 *     It plays through this codec and amplifier on the Nokia 3210 4G and the
 *     Nokia 110 4G, which have the same chip and PMIC as the TA-1272.
 *   - The TA-1272's own firmware package: its pin table sets the six audio
 *     pins exactly as those two phones do, and its NV item 426, mode
 *     "Handsfree", selects the integrated speaker amplifier (play_dev 0x22),
 *     amplifier word 0x8c, gain level 2 and the volume codes below.
 * Evidence for the TA-1272: CODE IMPLEMENTED, HOST TESTED against a register
 * model. Not DEVICE VERIFIED until sound is heard from the phone.
 *
 * Left out on purpose: the headphone outputs and their DC calibration. The
 * headphone amplifiers stay off and muted.
 */
#ifndef MOS_SPK_H
#define MOS_SPK_H

#include "mos_pmic.h"
#include "mos_types.h"

/* NV 426 "Handsfree" of the TA-1272. Amplifier word: bits 2:0 frequency,
 * bit 3 spread spectrum, bit 4 class D, bits 7:5 EMI setting. */
#define MOS_SPK_PA_WORD 0x8cu
#define MOS_SPK_PA_LEVEL 2u
/* Attenuation codes of the digital gain for volume 1..9 (a larger code is
 * quieter, 127 is about -77 dB). */
#define MOS_SPK_LEVELS 9
extern const u8 mos_spk_gain[MOS_SPK_LEVELS];

#define MOS_SPK_SAVED 19
typedef struct {
    const mos_pmic_bus *bus;
    u16 saved[MOS_SPK_SAVED];   /* the registers as found, for mos_spk_off */
    int prepared;
    int open;
    /* the step table being run, the next step, and the wait before it */
    int job;
    int at;
    u32 wait_from;
    u32 wait;
} mos_spk;

enum {
    MOS_SPK_OK = 0,
    MOS_SPK_ERR_BUS = -1,       /* the PMIC did not answer, or is no SC2720 */
    MOS_SPK_ERR_BUSY = -2,      /* an audio output is already on, not ours */
    MOS_SPK_ERR_VERIFY = -3     /* the amplifier bits did not stay set */
};

/* The two below take about 60 ms together, nearly all of it waiting, so they
 * do not wait: they return MOS_SPK_MORE until called often enough, then
 * MOS_SPK_OK or an error. */
#define MOS_SPK_MORE 1
/* Powers the codec (about 8 ms). No sound path is open yet. */
int mos_spk_prepare(mos_spk *s, const mos_pmic_bus *bus);
/* Opens the amplifier (about 40 ms). The digital side must already be sending
 * silence. */
int mos_spk_open(mos_spk *s);
/* Closes the amplifier and stops the converters; prepare stays valid. */
int mos_spk_close(mos_spk *s);
/* Closes, then puts every register back as it was found. */
int mos_spk_off(mos_spk *s);

#endif /* MOS_SPK_H */
