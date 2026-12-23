/* Francis's OS - SC2720 codec and speaker amplifier (see mos_spk.h). */
#include "mos_spk.h"

const u8 mos_spk_gain[MOS_SPK_LEVELS] = {70, 64, 60, 54, 47, 42, 36, 29, 26};

/* Registers (offsets in the PMIC window). */
#define MODULE_EN0 0xc08u
#define ARM_CLK_EN0 0xc0cu
#define SOFT_RST0 0xc14u
#define XTL_WAIT 0xde8u         /* bit 8: keep the 26 MHz crystal output on */
#define AUDIO_CTRL0 0xe08u
#define ANA_PMU0 0x700u
#define ANA_PMU3 0x70cu
#define ANA_PMU4 0x710u
#define ANA_PMU5 0x714u
#define ANA_CLK0 0x718u
#define ANA_CDC1 0x720u
#define ANA_CDC2 0x724u
#define ANA_CDC3 0x728u
#define ANA_CDC4 0x72cu
#define ANA_DCL0 0x73cu
#define ANA_CLK1 0x77cu
#define CFGA_LP_MODULE 0x830u
#define CFGA_ANA_ET2 0x834u
#define CFGA_CLK_EN 0x838u

#define B(n) (1u << (n))

#define RST_AUDIO (B(13) | B(12) | B(8))
#define PMU0_VB_EN B(15)
#define PMU0_VB_SLEEP_PD B(13)
#define PMU0_BG_EN B(12)
#define PMU0_BIAS_EN B(11)
#define PMU0_VBG_CONFIG (B(6) | B(4) | B(3))
#define CLK0_DA_DRV (B(9) | B(8))
#define CDC2_OUTPUTS 0x3fffu    /* every output amplifier and its driver */
#define CDC2_DAS_EN B(13)
#define CDC2_PA_EN B(0)
#define CDC3_DALR_OFFSET B(12)
#define CDC3_DAS_OFFSET B(11)
#define CDC3_OUTPUT_MIXERS (B(9) | B(8) | B(7) | B(6))
#define CDC3_DACS_TO_PA B(6)
#define CDC3_HEADMIC_TO_PA B(5)
#define DAC_LR (B(4) | B(2))

/* What this driver changes, to be put back by mos_spk_off in reverse order. */
static const struct {
    u16 reg;
    u16 mask;
} k_touched[MOS_SPK_SAVED] = {
    {XTL_WAIT, B(8)},
    {MODULE_EN0, B(4)},
    {SOFT_RST0, RST_AUDIO},
    {ARM_CLK_EN0, B(1) | B(0)},
    {ANA_PMU0, PMU0_VB_EN | PMU0_VB_SLEEP_PD | PMU0_BG_EN | PMU0_BIAS_EN | PMU0_VBG_CONFIG},
    {ANA_CLK0, B(14) | B(12) | B(10) | CLK0_DA_DRV},
    {ANA_DCL0, B(6) | B(5) | B(1) | B(0)},
    {ANA_CLK1, 0x00ffu},
    {CFGA_CLK_EN, B(4) | B(2) | B(1) | B(0)},
    {AUDIO_CTRL0, B(3)},
    {CFGA_LP_MODULE, DAC_LR},
    {CFGA_ANA_ET2, 0x000fu},
    {ANA_CDC1, B(13) | B(12) | B(5) | B(4) | B(3) | 7u},
    {ANA_PMU3, 7u << 7},
    {ANA_PMU4, 7u << 8 | B(7)},
    {ANA_PMU5, B(14) | 7u << 9},
    {ANA_CDC4, 0xf0ffu},
    {ANA_CDC3, CDC3_DALR_OFFSET | CDC3_DAS_OFFSET | CDC3_OUTPUT_MIXERS | CDC3_HEADMIC_TO_PA},
    {ANA_CDC2, CDC2_OUTPUTS},
};

/* One step: the bits of mask become value; pulse steps set the bits and clear
 * them again; then a wait in milliseconds. */
typedef struct {
    u16 reg;
    u16 mask;
    u16 value;
    u8 pulse;
    u8 wait;
} step;

static const step k_prepare[] = {
    {XTL_WAIT, B(8), B(8), 0, 0},
    {MODULE_EN0, B(4), B(4), 0, 0},
    {SOFT_RST0, RST_AUDIO, 0, 1, 0},
    {ARM_CLK_EN0, B(1) | B(0), B(1) | B(0), 0, 0},
    {CFGA_CLK_EN, B(2), B(2), 0, 0},
    /* the soft driver is set up before its supply comes on */
    {ANA_DCL0, B(1), B(1), 0, 0},
    {ANA_DCL0, B(6), B(6), 0, 0},
    {ANA_PMU0, PMU0_VBG_CONFIG, B(6) | B(3), 0, 0},
    {ANA_PMU0, PMU0_VB_SLEEP_PD, 0, 0, 0},
    {ANA_PMU0, PMU0_VB_EN, PMU0_VB_EN, 0, 2},
    {ANA_CLK0, B(14) | B(12), B(14) | B(12), 0, 0},
    {ANA_CLK0, B(10), 0, 1, 0},
    {ANA_CLK0, CLK0_DA_DRV, CLK0_DA_DRV, 0, 0},
    {ANA_DCL0, B(5), 0, 1, 0},
    {ANA_DCL0, B(0), 0, 1, 0},
    {ANA_CLK1, 0x00ffu, 0x000du, 0, 0},
    {CFGA_CLK_EN, B(4) | B(2) | B(1) | B(0), B(4) | B(2) | B(1) | B(0), 0, 0},
    {ANA_PMU0, PMU0_BG_EN | PMU0_BIAS_EN, PMU0_BG_EN | PMU0_BIAS_EN, 0, 0},
    {ANA_PMU0, PMU0_VB_SLEEP_PD, PMU0_VB_SLEEP_PD, 0, 6},
    {AUDIO_CTRL0, B(3), B(3), 0, 0},
    {CFGA_ANA_ET2, B(3) | B(2), 0, 0, 0},
    {ANA_CDC1, B(13) | B(12), 0, 0, 0},
    {ANA_CDC1, B(5) | B(4) | B(3), B(4), 0, 0},
    {ANA_CDC4, 0x00ffu, 0x00ffu, 0, 0},         /* headphones muted */
};

static const step k_open[] = {
    {ANA_PMU0, PMU0_BG_EN | PMU0_VB_SLEEP_PD, PMU0_BG_EN | PMU0_VB_SLEEP_PD, 0, 6},
    {ANA_CLK0, CLK0_DA_DRV, CLK0_DA_DRV, 0, 0},
    {CFGA_LP_MODULE, DAC_LR, DAC_LR, 0, 0},
    {ANA_CDC3, CDC3_DALR_OFFSET, CDC3_DALR_OFFSET, 0, 0},
    {ANA_CDC3, CDC3_HEADMIC_TO_PA, 0, 0, 0},
    {CFGA_ANA_ET2, B(1) | B(0), 0, 0, 0},       /* the amplifier gets left + right */
    {ANA_CDC1, 7u, 2u, 0, 0},
    {ANA_CDC3, CDC3_DAS_OFFSET, CDC3_DAS_OFFSET, 0, 0},
    {ANA_CDC4, 0xf000u, (MOS_SPK_PA_LEVEL * 5u) << 12, 0, 0},
    {ANA_PMU3, 7u << 7, 0, 0, 0},               /* over-voltage limit 5.8 V */
    {ANA_PMU5, B(14), (MOS_SPK_PA_WORD >> 4 & 1u) << 14, 0, 0},
    {ANA_PMU4, B(7), (MOS_SPK_PA_WORD >> 3 & 1u) << 7, 0, 0},
    {ANA_PMU4, 7u << 8, (MOS_SPK_PA_WORD >> 5 & 7u) << 8, 0, 0},
    {ANA_PMU5, 7u << 9, (MOS_SPK_PA_WORD & 7u) << 9, 0, 20},
    {ANA_CDC2, CDC2_DAS_EN, CDC2_DAS_EN, 0, 0},
    {ANA_CDC2, CDC2_PA_EN, CDC2_PA_EN, 0, 11},
    {ANA_CDC3, CDC3_DACS_TO_PA, CDC3_DACS_TO_PA, 0, 0},
};

static const step k_close[] = {
    /* the amplifier has no mute: its input goes first, its power later */
    {ANA_CDC3, CDC3_DACS_TO_PA, 0, 0, 11},
    {ANA_CDC2, CDC2_DAS_EN, 0, 0, 0},
    {ANA_CDC2, CDC2_PA_EN, 0, 0, 0},
    {CFGA_LP_MODULE, DAC_LR, 0, 0, 0},
    {ANA_CDC3, CDC3_DALR_OFFSET, 0, 0, 0},
    {ANA_CLK0, CLK0_DA_DRV, 0, 0, 0},
    {ANA_PMU0, PMU0_BG_EN | PMU0_VB_SLEEP_PD, 0, 0, 0},
};

static int update(const mos_pmic_bus *bus, u32 reg, u32 mask, u32 value)
{
    u32 v = 0;
    if (bus->read(bus->ctx, reg, &v) != 0) {
        return -1;
    }
    return bus->write(bus->ctx, reg, ((v & ~mask) | (value & mask)) & 0xffffu) != 0 ? -1 : 0;
}

static int do_step(const mos_pmic_bus *bus, const step *p)
{
    int rc = update(bus, p->reg, p->mask, p->pulse ? p->mask : p->value);
    if (p->pulse) {
        rc |= update(bus, p->reg, p->mask, 0);
    }
    return rc;
}

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* Runs steps up to the next wait that is not over. */
static int advance(mos_spk *s, int job, const step *p, int n)
{
    const mos_pmic_bus *bus = s->bus;
    if (s->job != job) {
        s->job = job;
        s->at = 0;
        s->wait = 0;
    }
    for (;;) {
        /* one more than asked: the clock may be about to step */
        if (s->wait != 0 && bus->millis(bus->ctx) - s->wait_from <= s->wait) {
            return MOS_SPK_MORE;
        }
        s->wait = 0;
        if (s->at >= n) {
            s->job = 0;
            return MOS_SPK_OK;
        }
        if (do_step(bus, &p[s->at]) != 0) {
            s->job = 0;
            return MOS_SPK_ERR_BUS;
        }
        s->wait = p[s->at++].wait;
        s->wait_from = bus->millis(bus->ctx);
    }
}

/* Closing waits (once, 11 ms), and an error does not stop the rest. */
static int run_close(const mos_pmic_bus *bus)
{
    int rc = MOS_SPK_OK;
    for (int i = 0; i < COUNT(k_close); i++) {
        if (do_step(bus, &k_close[i]) != 0) {
            rc = MOS_SPK_ERR_BUS;
        }
        const u32 t0 = bus->millis(bus->ctx);
        while (k_close[i].wait != 0 && bus->millis(bus->ctx) - t0 <= k_close[i].wait) {
        }
    }
    return rc;
}

enum { JOB_PREPARE = 1, JOB_OPEN = 2 };

static int restore(mos_spk *s)
{
    int rc = MOS_SPK_OK;
    for (int i = MOS_SPK_SAVED - 1; i >= 0; i--) {
        if (update(s->bus, k_touched[i].reg, k_touched[i].mask, s->saved[i]) != 0) {
            rc = MOS_SPK_ERR_BUS;
        }
    }
    return rc;
}

/* Is it an SC2720, and is nobody else using its sound outputs? Notes every
 * register as it was. */
static int look(mos_spk *s)
{
    if (!mos_sc2720_probe(s->bus)) {
        return MOS_SPK_ERR_BUS;
    }
    u32 rst = 0, cdc2 = 0, cdc3 = 0;
    for (int i = 0; i < MOS_SPK_SAVED; i++) {
        u32 v = 0;
        if (s->bus->read(s->bus->ctx, k_touched[i].reg, &v) != 0) {
            return MOS_SPK_ERR_BUS;
        }
        s->saved[i] = (u16)v;
        rst = k_touched[i].reg == SOFT_RST0 ? v : rst;
        cdc2 = k_touched[i].reg == ANA_CDC2 ? v : cdc2;
        cdc3 = k_touched[i].reg == ANA_CDC3 ? v : cdc3;
    }
    if ((rst & RST_AUDIO) || (cdc2 & CDC2_OUTPUTS) || (cdc3 & CDC3_OUTPUT_MIXERS)) {
        return MOS_SPK_ERR_BUSY;        /* left as found */
    }
    return MOS_SPK_OK;
}

int mos_spk_prepare(mos_spk *s, const mos_pmic_bus *bus)
{
    if (s->prepared) {
        return MOS_SPK_OK;
    }
    if (s->job != JOB_PREPARE) {
        s->bus = bus;
        s->open = 0;
        const int rc = look(s);
        if (rc != MOS_SPK_OK) {
            return rc;
        }
    }
    const int rc = advance(s, JOB_PREPARE, k_prepare, COUNT(k_prepare));
    if (rc < 0) {
        (void)restore(s);
    }
    s->prepared = rc == MOS_SPK_OK;
    return rc;
}

int mos_spk_open(mos_spk *s)
{
    if (!s->prepared) {
        return MOS_SPK_ERR_BUS;
    }
    if (s->open) {
        return MOS_SPK_OK;
    }
    int rc = advance(s, JOB_OPEN, k_open, COUNT(k_open));
    if (rc == MOS_SPK_MORE) {
        return rc;
    }
    if (rc == MOS_SPK_OK) {
        u32 v = 0;
        const u32 want = CDC2_DAS_EN | CDC2_PA_EN;
        if (s->bus->read(s->bus->ctx, ANA_CDC2, &v) != 0) {
            rc = MOS_SPK_ERR_BUS;
        } else if ((v & CDC2_OUTPUTS) != want) {
            rc = MOS_SPK_ERR_VERIFY;
        }
    }
    if (rc != MOS_SPK_OK) {
        (void)run_close(s->bus);
        return rc;
    }
    s->open = 1;
    return MOS_SPK_OK;
}

int mos_spk_close(mos_spk *s)
{
    if (!s->prepared || !s->open) {
        return MOS_SPK_OK;
    }
    const int rc = run_close(s->bus);
    if (rc == MOS_SPK_OK) {
        s->open = 0;                    /* otherwise the next call tries again */
    }
    return rc;
}

int mos_spk_off(mos_spk *s)
{
    if (!s->prepared) {
        return MOS_SPK_OK;
    }
    s->job = 0;
    int rc = mos_spk_close(s);
    const int r2 = restore(s);
    if (rc == MOS_SPK_OK) {
        rc = r2;
    }
    if (rc == MOS_SPK_OK) {
        s->prepared = 0;
    }
    return rc;
}
