/* Francis's OS - UMS9117 (T117) hardware for the TA-1272: system timer, ADI
 * (PMIC) access, pin setup, backlight and the SPI1 link to the GC9305 panel.
 *
 * Source: fpdoom by Ilya Kurdyukov, ums9117/syscode.c, syscomm.c, lcd_spi.h
 * (https://github.com/ilyakurdyukov/fpdoom, released into the public domain
 * under the Unlicense). Register addresses and sequences are fpdoom's; the
 * code is rewritten for this OS's driver seams (mos_lcd_bus). fpdoom runs on
 * UMS9117 Nokia phones loaded through the download mode (FDL), as this
 * payload is.
 *
 * Evidence level for the TA-1272 (Nokia 215 4G): CODE IMPLEMENTED, BUILD
 * PASSED. The addresses are the chip's (UMS9117), proven on other phones by
 * fpdoom; nothing here has run on a TA-1272 yet. The board-specific values are
 * marked where they are used:
 *   - the panel sits on SPI1: fphelper_t117 on the user's KernelImg reports
 *     "LCD pins = 0 ... guess: SPI1 display", the same test fpdoom makes at
 *     run time (pin register 0x402a00c8 == 0);
 *   - pinmap: the table from the phone's own firmware, given at build time
 *     (PINMAP=path, see tools/mkpinmap.py); without it pins are left as the
 *     boot ROM set them;
 *   - backlight current 0x16 on all four channels: fpdoom's value for the
 *     Nokia 225 4G (TA-1276), "--bl_extra rgbw=0x16". INFERRED for TA-1272;
 *   - keypad: the controller is the chip's (0x40250000, fpdoom syscode.h);
 *     which rows and columns carry keys comes from the TA-1272 keymap already
 *     in the repo (ta1272_hw_extracted.h), which fphelper_t117 also extracts
 *     identically from the user's KernelImg.
 *
 * Writes go only to on-chip registers and the PMIC; nothing touches flash.
 */
#include "mos_kpd.h"
#include "mos_lcd.h"
#include "mos_t117.h"
#include "mos_ta1272.h"

#define MEM4(a) (*(volatile u32 *)(a))

#define AHB_CR(x) MEM4(0x20e00000u + (x))
#define APB_CR(x) MEM4(0x402e0000u + (x))
#define LCM_CR(x) MEM4(0x20a00000u + (x))
#define ADI_BASE 0x40600000u
#define SPI1_BASE 0x70b00000u       /* fpdoom: sys_data.spi = 0x70b << 20 */

/* Panel and backlight values (see the header comment). */
#define T117_SPI_MODE 1u            /* fpdoom "--spi_mode 1" for GC9305 phones */
#define T117_SPI_SRC_HZ 192000000u  /* SPI clock source set by 0x21500054 = 3 */
#define T117_PANEL_SPI_HZ 48000000u /* fpdoom lcd_config.h, GC9305 entry */
#define T117_BL_CURRENT 0x16u       /* per channel, INFERRED from TA-1276 */

static void busy_delay(u32 n)
{
    do {
        __asm__ volatile("");
    } while (--n);
}

/* ----------------------------------------------------------------- timer -- */

/* fpdoom syscomm.c: "system timer, 1ms step". */
u32 t117_millis(void)
{
    return MEM4(0x4023000cu);
}

void t117_wait_ms(u32 ms)
{
    const u32 start = t117_millis();
    while (t117_millis() - start < ms) {
    }
}

/* ------------------------------------------------------------------- ADI -- */

static u32 adi_read(u32 addr)
{
    s32 a;
    MEM4(ADI_BASE + 0x28u) = addr;
    do {
        a = (s32)MEM4(ADI_BASE + 0x2cu);
    } while (a < 0);
    return (u16)a;
}

static int adi_write(u32 addr, u32 val)
{
    const u32 t0 = t117_millis();
    while (MEM4(ADI_BASE + 0x30u) & 0x800u) {
        if (t117_millis() - t0 > 3u) {
            return -1;                  /* fpdoom stops here; we report it */
        }
    }
    MEM4(addr) = val;
    return 0;
}

/* ------------------------------------------------------------------- pins -- */

/* fpdoom syscode.c pin_init: (address, value) pairs until an address outside
 * the PMIC pin block (0x40608xxx) and the chip pin block (0x402a0xxx). */
static void pin_init(const u32 *pinmap)
{
    APB_CR(0x1000) = 0x100000u;
    APB_CR(0x10b0) = 0x1000u;
    for (u32 guard = 0; guard < 1024u; guard++) {
        const u32 addr = pinmap[0];
        const u32 val = pinmap[1];
        pinmap += 2;
        if (addr - 0x40608000u < 0x1000u) {
            adi_write(addr, val & 0xffffu);
        } else if (addr - 0x402a0000u < 0x1000u) {
            MEM4(addr) = val;
        } else {
            break;
        }
    }
    MEM4(0x402a0018u) &= 0xe0000000u;
}

/* -------------------------------------------------------------- backlight -- */

static int whtled_on(void)
{
    return (adi_read(0x40608000u + 0x180u) >> 12) & 1u;
}

/* fpdoom backlight_init (BACKLIGHT_METHOD 1). */
static void backlight_init(void)
{
    adi_write(0x40608c08u, adi_read(0x40608c08u) | 0x200u);
    adi_write(0x40608c10u, adi_read(0x40608c10u) | 0x80u);   /* 0x80 backlight */
    adi_write(0x40608decu, adi_read(0x40608decu) & ~5u);
    adi_write(0x406081c8u, adi_read(0x406081c8u) & ~0xffu);
    for (u32 i = 0; i < 4; i++) {
        adi_write(0x406081b8u + i * 4u, adi_read(0x406081b8u + i * 4u) & ~0x3fu);
    }
}

/* fpdoom sys_brightness, "new method" (no PWM flicker); 0..100. */
void t117_brightness(u32 percent)
{
    u32 tmp;
    u32 mask = 0;
    if (percent > 100u) {
        percent = 100u;
    }
    tmp = adi_read(0x406081d8u) | 1u;
    if (percent != 0) {
        for (u32 i = 0; i < 4; i++) {
            mask |= 0xcu << (i * 4u);       /* all four channels in use */
        }
        tmp &= ~1u;
    }
    adi_write(0x406081d8u, tmp);
    adi_write(0x40608180u, mask);
    for (u32 i = 0; i < 4; i++) {
        const u32 level = (percent * T117_BL_CURRENT + 50u) / 100u;
        adi_write(0x406081b8u + i * 4u, (adi_read(0x406081b8u + i * 4u) & ~0x3fu) | level);
    }
}

/* ------------------------------------------------------------------- SPI -- */

typedef volatile struct {
    u32 txd, clkd, ctl0, ctl1;
    u32 ctl2, ctl3, ctl4, ctl5;
    u32 int_en, int_clr, int_raw, int_mask;
    u32 sts1, sts2, dspwait, sts3;
    u32 ctl6, sts4, fifo_rst, ctl7;
    u32 sts5, ctl8, ctl9, ctl10;
    u32 ctl11, ctl12, sts6, sts7;
    u32 sts8, sts9;
} spi_regs;

#define SPI ((spi_regs *)SPI1_BASE)

static void spi_set_mode(u32 v) { SPI->ctl7 = (SPI->ctl7 & ~(7u << 3)) | v << 3; }
static void spi_set_chnl_len(u32 v) { SPI->ctl0 = (SPI->ctl0 & ~(0x1fu << 2)) | (v & 0x1fu) << 2; }
static void spi_set_cd(u32 data) { SPI->ctl8 = (SPI->ctl8 & ~(1u << 15)) | data << 15; }

static void spi_set_len(u32 data_len)
{
    SPI->ctl8 = (SPI->ctl8 & ~0x3ffu) | (data_len >> 16);
    SPI->ctl9 = (SPI->ctl9 & ~0xffffu) | (data_len & 0xffffu);
}

static void spi_set_rx_len(u32 data_len)
{
    SPI->ctl10 = (SPI->ctl10 & ~0x3ffu) | (data_len >> 16);
    SPI->ctl11 = (SPI->ctl11 & ~0xffffu) | (data_len & 0xffffu);
}

/* Waits for the end of a transfer; -1 after 50 ms (a dead bus must not hang
 * the OS: fpdoom spins forever here). */
static int spi_wait_tx(void)
{
    const u32 t0 = t117_millis();
    while (!(SPI->int_raw & (1u << 8))) {           /* TX_END_IRQ */
        if (t117_millis() - t0 > 50u) {
            return -1;
        }
    }
    SPI->int_clr |= 1u << 8;
    while (SPI->sts2 & (1u << 8)) {                 /* BUSY */
        if (t117_millis() - t0 > 50u) {
            return -1;
        }
    }
    while (!(SPI->sts2 & (1u << 7))) {              /* TXF_REAL_EMPTY */
        if (t117_millis() - t0 > 50u) {
            return -1;
        }
    }
    return 0;
}

/* fpdoom spi_send: one byte, as a command (D/C low) or data. */
static int spi_send(int is_data, u32 byte)
{
    if (!is_data) {
        spi_set_cd(0);
    }
    spi_set_len(1);
    SPI->ctl12 |= 2u;                               /* SW_TX_REQ */
    SPI->txd = byte;
    const int rc = spi_wait_tx();
    if (!is_data) {
        spi_set_cd(1);
    }
    return rc;
}

/* fpdoom spi_send_recv in the 16-bit read setup: command in the high byte,
 * the register's answer in the low byte. */
static int spi_read_reg(u32 command, u8 *out)
{
    spi_set_len(1);
    spi_set_rx_len(1);
    SPI->ctl12 |= 3u;                               /* SW_TX_REQ | SW_RX_REQ */
    SPI->txd = command << 8;
    if (spi_wait_tx() != 0) {
        return -1;
    }
    const u32 t0 = t117_millis();
    while (SPI->sts2 & (1u << 5)) {                 /* RXF_REAL_EMPTY */
        if (t117_millis() - t0 > 50u) {
            return -1;
        }
    }
    *out = (u8)SPI->txd;
    return 0;
}

static int g_spi_write_mode;

/* After the ID is read: the panel's write speed, 8-bit frames, mode 1. */
static void spi_write_setup(void)
{
    if (g_spi_write_mode) {
        return;
    }
    u32 clkd = T117_SPI_SRC_HZ / (T117_PANEL_SPI_HZ << 1);
    if (clkd != 0) {
        clkd--;
    }
    SPI->clkd = clkd;
    spi_set_chnl_len(8);
    spi_set_mode(T117_SPI_MODE);
    g_spi_write_mode = 1;
}

/* fpdoom lcm_init (SPI branch) + lcd_spi_init up to the ID read. */
static void spi_open(void)
{
    AHB_CR(0x1000) = 0x1000u;       /* AHB_PWR_ON: LCM enable */
    LCM_CR(0) = 0;
    LCM_CR(0x10) = 1;
    LCM_CR(0x14) = 0xa50100u;

    APB_CR(0x1134) = 0x200u;        /* SPI1 enable */
    MEM4(0x21500054u) = 3;          /* SPI1 clock: 192 MHz */
    busy_delay(100);
    MEM4(0x71301004u) = 0x40u;      /* SPI1 reset */
    busy_delay(1000);
    MEM4(0x71302004u) = 0x40u;
    busy_delay(1000);

    SPI->int_en = 0;
    SPI->ctl0 = 0xf00u | 2u | 8u << 2;
    SPI->ctl1 &= ~0x3000u;
    SPI->ctl4 = 0x8000u;
    SPI->ctl5 = 0;
    SPI->clkd = 19;                 /* slow, for the ID read */
    spi_set_mode(T117_SPI_MODE < 3u ? 5u : 6u);
    spi_set_chnl_len(16);
    SPI->ctl2 = (SPI->ctl2 & ~0x1fu) | 7u;          /* 3-wire read start */
    SPI->ctl1 |= 3u << 12;                          /* receive + transmit */
    spi_set_cd(0);
    SPI->ctl0 = (SPI->ctl0 | 1u << 8) & ~(1u << 8); /* select CS0 */
    g_spi_write_mode = 0;
}

/* ---------------------------------------------------------------- keypad -- */

/* fpdoom syscode.h keypad_base_t, at 0x40250000 on the UMS9117. */
typedef volatile struct {
    u32 ctrl, int_en, int_raw, int_mask;
    u32 int_clr, dummy_14, polarity, debounce;
    u32 long_key, sleep_cnt, clk_divide, key_status;
} kpd_regs;

#define KPD ((kpd_regs *)0x40250000u)

/* The controller scans the matrix itself and reports events: int_raw bits 0-3
 * are presses and 4-7 releases in four slots, and slot n's key is byte n of
 * key_status, bits 4-6 the keymap row and 0-2 its column (fpdoom sys_event;
 * the keymap is indexed row * 8 + column). This keeps the matrix those events
 * describe, which is what mos_kpd's backend returns. */
static u8 g_kpd_down[MOS_KPD_MAX_ROWS];

static int kpd_read(void *ctx, u8 *rows, int count)
{
    (void)ctx;
    const u32 ev = KPD->int_raw & 0xffu;
    if (ev != 0) {
        const u32 st = KPD->key_status;
        KPD->int_clr = 0xfffu;
        if (!(st & 8u)) {
            for (u32 i = 0; i < 8; i++) {
                if (!((ev >> i) & 1u)) {
                    continue;
                }
                const u32 k = st >> ((i & 3u) * 8u);
                const u32 r = (k >> 4) & 7u;
                const u32 c = k & 7u;
                if (r < MOS_KPD_MAX_ROWS) {
                    if (i < 4) {
                        g_kpd_down[r] |= (u8)(1u << c);
                    } else {
                        g_kpd_down[r] &= (u8)~(1u << c);
                    }
                }
            }
        }
    }
    for (int r = 0; r < count; r++) {
        rows[r] = r < MOS_KPD_MAX_ROWS ? g_kpd_down[r] : 0;
    }
    return 0;
}

/* fpdoom keypad_init: power, reset, then enable the rows and columns that
 * carry keys (fpdoom always leaves the two lowest of each set). */
static void kpd_open(void)
{
    const mos_kpd_layout *l = ta1272_kpd_layout();
    u32 rmask = 0;      /* fpdoom "col": keymap rows */
    u32 cmask = 0;      /* fpdoom "row": keymap columns */
    for (int r = 0; r < l->rows; r++) {
        for (int c = 0; c < l->cols; c++) {
            if (l->codes[r * l->stride + c] != 0xFFFFu) {
                rmask |= 1u << r;
                cmask |= 1u << c;
            }
        }
    }
    rmask &= 0xfcu;
    cmask &= 0xfcu;

    APB_CR(0x1000) = 0x100u;        /* APB_PWR_ON */
    APB_CR(0x1010) = 2u;
    APB_CR(0x1008) = 0x100u;        /* reset */
    busy_delay(1000);
    APB_CR(0x2008) = 0x100u;
    busy_delay(1000);

    KPD->int_clr = 0xfffu;
    KPD->clk_divide = 1;
    KPD->debounce = 16;
    KPD->int_en = 0xfffu;
    KPD->polarity = 0xffffu;
    u32 ctrl = KPD->ctrl;
    ctrl |= 1u;                     /* enable */
    ctrl &= ~2u;                    /* no sleep */
    ctrl |= 4u;                     /* long press */
    ctrl &= ~0xfcfc00u;
    ctrl |= cmask << 16 | rmask << 8;
    KPD->ctrl = ctrl;
    for (int r = 0; r < MOS_KPD_MAX_ROWS; r++) {
        g_kpd_down[r] = 0;
    }
}

static const mos_kpd_backend k_kpd = {kpd_read, MOS_NULL};

const mos_kpd_backend *t117_kpd_backend(void)
{
    return &k_kpd;
}

/* ------------------------------------------------------- mos_lcd_bus glue -- */

static int bus_cmd(void *ctx, u8 command)
{
    (void)ctx;
    spi_write_setup();
    return spi_send(0, command);
}

static int bus_data(void *ctx, const u8 *bytes, u32 len)
{
    (void)ctx;
    spi_write_setup();
    for (u32 i = 0; i < len; i++) {
        if (spi_send(1, bytes[i]) != 0) {
            return -1;
        }
    }
    return 0;
}

/* This controller reads one register byte per frame, so RDDID (a dummy byte
 * and three ID bytes in one read) is answered from RDID1-3 (0xDA-0xDC), the
 * way fpdoom reads the ID on these phones. Only RDDID is supported. */
static int bus_read(void *ctx, u8 command, u8 *out, u32 len)
{
    (void)ctx;
    if (command != MOS_DCS_RDDID || len < 4 || g_spi_write_mode) {
        return -1;
    }
    out[0] = 0;
    for (u32 i = 0; i < 3; i++) {
        if (spi_read_reg(0xdau + i, &out[1 + i]) != 0) {
            return -1;
        }
    }
    return 0;
}

/* fpdoom lcm_reset(10, 0): three steps, 10 ms apart. Skipped when the
 * backlight is already on (a bootloader left the panel running), as fpdoom
 * does. */
static int bus_reset(void *ctx)
{
    (void)ctx;
    if (whtled_on()) {
        return 0;
    }
    u32 method = 0;
    for (int i = 0; i < 3; i++) {
        MEM4(0x402e160cu + (method << 12)) = 1;     /* +0x1000 set, +0x2000 clear */
        method ^= 1u;
        t117_wait_ms(10);
    }
    return 0;
}

static void bus_delay(void *ctx, u32 ms)
{
    (void)ctx;
    t117_wait_ms(ms);
}

static const mos_lcd_bus k_bus = {bus_cmd, bus_data, bus_read, bus_reset, bus_delay, MOS_NULL};

const mos_lcd_bus *t117_lcd_bus(void)
{
    return &k_bus;
}

void t117_board_init(void)
{
    if (t117_pinmap_words != 0) {
        pin_init(t117_pinmap);
    }
    spi_open();
    kpd_open();
}

/* fpdoom order: backlight set up after the panel, then the brightness. */
void t117_backlight_on(u32 percent)
{
    backlight_init();
    t117_brightness(percent);
}
