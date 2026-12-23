/* Francis's OS - UMS9117 sound output, digital side: the AUD and VBC blocks
 * and the FIFO the CPU feeds. The analog side is mos_spk.h.
 *
 * Source of the facts (addresses, bits, order): FPLinux, platforms/ums9117
 * sound driver, which plays this way on the Nokia 3210 4G and Nokia 110 4G
 * (GPL-2.0; read for facts, no code taken). Pins: the TA-1272's own pin
 * table, equal to those two phones'.
 *   0x40000000  AUD: DAC filter and the serial link to the SC2720
 *   0x40020000  VBC: mixer block; DAC FIFOs of 320 samples at +0x1000 (DAC0,
 *               right) and +0x1004 (DAC1, left), their state at +0xbc, +0xc0
 *   0x402d0258  clock selectors
 *   0x402e0000  gates 17-19, resets 18-20, owner of the VBC at +0x20
 * No DMA: every 2 ms the tick interrupt tops the FIFOs up (6.7 ms deep).
 *
 * Evidence for the TA-1272: CODE IMPLEMENTED, run in emulation; not DEVICE
 * VERIFIED until it is heard.
 */
#include "mos_audio.h"
#include "mos_audio_out.h"
#include "mos_platform.h"
#include "mos_spk.h"
#include "mos_t117.h"
#include "t117_regs.h"

#define AUD(x) MEM4(0x40000000u + (x))
#define VBC(x) MEM4(0x40020000u + (x))
#define CLKSEL(x) MEM4(0x402d0258u + (x))

#define FIFO_DEPTH 320u
#define FIFO_EMPTY (1u << 18)
#define FIFO_FULL (1u << 19)

static mos_audio_out g_out;
static mos_spk g_spk;
static int g_on;                    /* sound path open */
static int g_error;                 /* where the last start stopped, T117_AUDIO_* */
static u32 g_starts;
static volatile u32 g_underruns;    /* a FIFO found empty by the tick */
static volatile u32 g_fifo_bad;     /* a FIFO state that makes no sense */
static u32 g_quiet_since;
static int g_level_set = -1;

static void change(volatile u32 *reg, u32 mask, u32 value)
{
    *reg = (*reg & ~mask) | (value & mask);
}

/* Samples waiting in a DAC FIFO, or -1. */
static int fifo_level(u32 state)
{
    const u32 rd = (state >> 9) & 0x1ffu, wr = state & 0x1ffu;
    if (rd >= FIFO_DEPTH || wr >= FIFO_DEPTH) {
        return -1;
    }
    if (state & FIFO_EMPTY) {
        return 0;
    }
    if (state & FIFO_FULL) {
        return (int)FIFO_DEPTH;
    }
    return (int)((wr + FIFO_DEPTH - rd) % FIFO_DEPTH);
}

static int fifo_queued(void)
{
    const int left = fifo_level(VBC(0x0c0u)), right = fifo_level(VBC(0x0bcu));
    if (left < 0 || right < 0) {
        return -1;
    }
    return left > right ? left : right;
}

static void fifo_put(s32 v)
{
    VBC(0x1004u) = (u32)v;
    VBC(0x1000u) = (u32)v;
}

/* From the tick interrupt. */
static void audio_tick(void)
{
    s16 block[48];
    int have = fifo_queued();
    if (have < 0) {
        g_fifo_bad++;
        return;
    }
    if (have == 0) {
        g_underruns++;
    }
    while (have < (int)FIFO_DEPTH) {
        int n = (int)FIFO_DEPTH - have;
        if (n > (int)(sizeof(block) / sizeof(block[0]))) {
            n = (int)(sizeof(block) / sizeof(block[0]));
        }
        mos_audio_out_pull(&g_out, block, n);
        for (int i = 0; i < n; i++) {
            fifo_put(block[i] / 2);     /* the speaker gets left + right */
        }
        have += n;
    }
}

/* Volume 1..9 through the DAC's digital gain, with the codes Nokia fitted. */
static void apply_level(void)
{
    int level = mos_audio_level();
    level = level < 1 ? 1 : (level > MOS_SPK_LEVELS ? MOS_SPK_LEVELS : level);
    const u32 code = mos_spk_gain[level - 1];
    change(&VBC(0x044u), 0xffffu, code << 7 | code | 1u << 15 | 1u << 14);
    g_level_set = mos_audio_level();
}

static void pins(void)
{
    static const struct {
        u8 at;
        u32 pad;
    } k_pins[] = {{0x00, 0x8e001u}, {0x08, 0x8e001u}, {0x0c, 0x8e001u},
                  {0x14, 0x8e000u}, {0x18, 0x8e000u}, {0x1c, 0x8e001u}};
    for (u32 i = 0; i < sizeof(k_pins) / sizeof(k_pins[0]); i++) {
        change(&MEM4(0x402a00f0u + k_pins[i].at), 0x30u, 0);
        change(&MEM4(0x402a04f0u + k_pins[i].at), 0x001bf8cfu, k_pins[i].pad);
    }
}

static void digital_off(void)
{
    change(&AUD(0x0cu), 1u << 14, 1u << 14);    /* mute */
    change(&AUD(0x00u), 5u, 0);
    change(&VBC(0x018u), 3u, 0);
    VBC(0x000u) = 1u;
    VBC(0x000u) = 2u;
    change(&VBC(0x0c8u), 3u, 0);
    (void)VBC(0x018u);
    APB_CR(0x2000u) = 7u << 17;                 /* clocks off */
}

static int digital_on(void)
{
    if (APB_CR(0x0008u) & 7u << 18) {
        return T117_AUDIO_BUSY;                 /* held in reset by someone */
    }
    if (APB_CR(0x0020u) & (3u << 18 | 3u << 10 | 3u << 4)) {
        return T117_AUDIO_BUSY;                 /* the modem's DSP owns the VBC */
    }
    pins();
    change(&CLKSEL(0x00u), 1u, 0);
    change(&CLKSEL(0x04u), 3u, 0);
    change(&CLKSEL(0x08u), 1u, 0);
    change(&CLKSEL(0x0cu), 1u << 16, 0);
    APB_CR(0x1000u) = 7u << 17;
    t117_wait_ms(1);
    /* a block without its clock would abort the CPU: look before writing */
    u32 v;
    if (t117_probe_read(0x40000000u, &v) != 0 || t117_probe_read(0x40020018u, &v) != 0) {
        APB_CR(0x2000u) = 7u << 17;
        return T117_AUDIO_NO_BLOCK;
    }
    APB_CR(0x1008u) = 1u << 20;
    t117_wait_ms(1);
    APB_CR(0x2008u) = 1u << 20;
    APB_CR(0x1008u) = 3u << 18;
    t117_wait_ms(1);
    APB_CR(0x2008u) = 3u << 18;
    t117_wait_ms(6);
    AUD(0x00u) = 0;
    VBC(0x018u) = 0;
    VBC(0x0a0u) = 0;                            /* no interrupts of its own */
    VBC(0x038u) = 0;
    VBC(0x03cu) = 0;
    VBC(0x0c8u) = 0;
    /* DAC: 48 kHz, 24-bit frames to the codec, muted for now */
    AUD(0x10u) = 0x100u;
    AUD(0x14u) = 0x8u;
    AUD(0x38u) = 0x9999u;
    AUD(0x3cu) = 1u;
    change(&AUD(0x08u), 1u << 14 | 1u << 12 | 1u << 11 | 3u << 7 | 1u << 3 | 1u << 1, 3u << 7);
    AUD(0x0cu) = 0x80b1u | 1u << 14;
    VBC(0x040u) = 0;
    apply_level();
    VBC(0x0e4u) = 0xa0a0u;
    VBC(0x000u) = 1u;                           /* empty both FIFOs */
    VBC(0x000u) = 2u;
    change(&VBC(0x0c8u), 3u, 3u);
    change(&VBC(0x018u), 3u, 3u);
    if (fifo_queued() != 0) {
        digital_off();
        return T117_AUDIO_FIFO;
    }
    return 0;
}

static int start(void)
{
    g_starts++;
    int rc = digital_on();
    if (rc != 0) {
        return rc;
    }
    rc = mos_spk_prepare(&g_spk, t117_pmic_bus());
    if (rc == MOS_SPK_OK) {
        mos_audio_out_init(&g_out);
        for (u32 i = 0; i < FIFO_DEPTH; i++) {
            fifo_put(0);                        /* silence before the amplifier opens */
        }
        rc = mos_spk_open(&g_spk);
    }
    if (rc != MOS_SPK_OK) {
        (void)mos_spk_off(&g_spk);
        digital_off();
        return rc == MOS_SPK_ERR_BUSY ? T117_AUDIO_BUSY : T117_AUDIO_CODEC;
    }
    change(&AUD(0x00u), 5u, 5u);                /* the DAC lanes run */
    change(&AUD(0x0cu), 1u << 14, 0);
    if (t117_tick_use(T117_TICK_AUDIO, 1, audio_tick) != 0) {
        (void)mos_spk_off(&g_spk);
        digital_off();
        return T117_AUDIO_NO_TICK;
    }
    g_on = 1;
    return 0;
}

static void stop(void)
{
    /* The sound has faded out already: amplifier first, so nothing clicks. */
    (void)mos_spk_off(&g_spk);
    (void)t117_tick_use(T117_TICK_AUDIO, 0, MOS_NULL);
    digital_off();
    g_on = 0;
}

int t117_audio_init(void)
{
    if (!mos_sc2720_probe(t117_pmic_bus())) {
        g_error = T117_AUDIO_CODEC;
        mos_audio_set_output(0);
        return g_error;
    }
    mos_audio_init();
    mos_audio_set_hw_volume(1);
    mos_audio_set_output(1);
    g_error = 0;
    return 0;
}

/* Volume 0 with the amplifier off: notes still end and music moves on. */
static void discard(u32 now)
{
    static u32 last;
    s16 block[64];
    u32 ms = now - last;
    last = now;
    if (!mos_audio_busy()) {
        return;
    }
    for (ms = ms > 100u ? 100u : ms; ms >= 4u; ms -= 4u) {
        mos_audio_render(block, 64);
    }
    last -= ms;                         /* the odd milliseconds count next time */
}

/* Amplifier off after this long without a sound: it costs battery and hisses. */
#define QUIET_MS 6000u

void t117_audio_poll(int busy)
{
    if (!mos_audio_output()) {
        return;
    }
    const int sounding = mos_audio_busy() && mos_audio_level() > 0;
    const u32 now = t117_millis();
    if (!g_on) {
        if (!sounding) {
            discard(now);
            return;
        }
        g_error = start();
        if (g_error != 0) {
            mos_log("audio: speaker not started (%d)\n", g_error);
            mos_audio_stop_all();
            mos_audio_set_output(0);            /* the shell stops asking */
            return;
        }
        mos_log("audio: speaker on\n");
        g_quiet_since = t117_millis();
    }
    if (mos_audio_level() != g_level_set) {
        apply_level();
    }
    if (sounding) {
        g_quiet_since = now;
    }
    /* Ahead by 64 ms, or twice that while a game may hold the loop longer. */
    (void)mos_audio_out_fill(&g_out, busy ? 2048u : 1024u);
    if (now - g_quiet_since > QUIET_MS && (s32)(now - g_quiet_since) > 0) {
        stop();
        mos_log("audio: speaker off\n");
    }
}

void t117_audio_info(t117_audio_state *s)
{
    s->on = g_on;
    s->error = g_error;
    s->starts = g_starts;
    s->underruns = g_underruns;
    s->fifo_bad = g_fifo_bad;
    s->missed = g_out.missed;
}
