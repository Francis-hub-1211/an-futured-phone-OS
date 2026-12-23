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
#include "mos_pmic.h"
#include "mos_t117.h"
#include "mos_ta1272.h"
#include "mos_usblog.h"
#include "mos_fat.h"
#include "mos_string.h"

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
#define T117_BL_CURRENT 0x16u       /* per channel: fpdoom TA-1278/TA-1276, same pinmap as this phone */
#define T117_LCDC_W 240u            /* GC9305 panel, MADCTL 0x48 (no row/column swap) */
#define T117_LCDC_H 320u

static void busy_delay(u32 n)
{
    do {
        __asm__ volatile("");
    } while (--n);
}

/* ----------------------------------------------------------- MMU, caches -- */

/* After fpdoom ums9117/entry.c (INIT_MMU, on by default there) and asmcode.s:
 * a flat 1:1 map of 1 MB sections, RAM write-back cacheable, everything else
 * strongly ordered so register writes reach the hardware in order. fpdoom
 * runs this way on the UMS9117 Nokia phones it supports, loaded through the
 * same download mode as this payload. Differences, chosen to be safer:
 *   - only the payload's own 32 MB window (0x80000000..0x81ffffff, see
 *     link.ld) is cached; the rest of RAM stays uncached, so nothing assumes
 *     a RAM size;
 *   - nothing is "no access": with no abort handler installed, a stray access
 *     must not fault. Non-RAM sections are execute-never so the core never
 *     prefetches instructions from registers.
 * The only bus master that reads RAM the CPU writes is the LCD controller's
 * DMA; t117_lcd_refresh cleans the frame to RAM first (DCCMVAC, as fpdoom's
 * clean_dcache_range). Evidence for the TA-1272: CODE IMPLEMENTED. */
#ifdef MOS_DCACHE
static u32 g_ttb[4096] __attribute__((aligned(16384)));
#endif
static int g_dcache;

int t117_dcache_on(void)
{
    return g_dcache;
}

#ifdef MOS_DCACHE
/* Invalidate (not clean) every data/unified cache level by set/way: lines the
 * loader left may be stale, since this payload wrote RAM with the cache off.
 * Cleaning them could write old data over the zeroed .bss. */
static void dcache_invalidate_all(void)
{
    u32 clidr;
    __asm__ volatile("mrc p15, 1, %0, c0, c0, 1" : "=r"(clidr));
    const u32 loc = (clidr >> 24) & 7u;
    for (u32 level = 0; level < loc; level++) {
        if (((clidr >> (level * 3u)) & 7u) < 2u) {
            continue;                       /* no data cache at this level */
        }
        __asm__ volatile("mcr p15, 2, %0, c0, c0, 0\n\tisb" ::"r"(level << 1)); /* CSSELR */
        u32 ccsidr;
        __asm__ volatile("mrc p15, 1, %0, c0, c0, 0" : "=r"(ccsidr));
        const u32 line_shift = (ccsidr & 7u) + 4u;
        const u32 ways = (ccsidr >> 3) & 0x3ffu;        /* ways - 1 */
        const u32 sets = (ccsidr >> 13) & 0x7fffu;      /* sets - 1 */
        const u32 way_shift = ways != 0 ? (u32)__builtin_clz(ways) : 0u;
        for (u32 w = 0; w <= ways; w++) {
            for (u32 s = 0; s <= sets; s++) {
                const u32 v = (level << 1) | (ways != 0 ? w << way_shift : 0u) | s << line_shift;
                __asm__ volatile("mcr p15, 0, %0, c7, c6, 2" ::"r"(v)); /* DCISW */
            }
        }
    }
    __asm__ volatile("mcr p15, 2, %0, c0, c0, 0\n\tdsb\n\tisb" ::"r"(0u));
}

/* Invalidate [start, end) after a DMA wrote it (whole lines only: the
 * buffers given here are line-aligned and sized). */
static void dcache_invalidate_range(const void *start, const void *end)
{
    u32 ctr;
    __asm__ volatile("mrc p15, 0, %0, c0, c0, 1" : "=r"(ctr));
    const u32 line = 4u << ((ctr >> 16) & 15u);
    for (u32 a = (u32)(uintptr_t)start & ~(line - 1u); a < (u32)(uintptr_t)end; a += line) {
        __asm__ volatile("mcr p15, 0, %0, c7, c6, 1" ::"r"(a)); /* DCIMVAC */
    }
    __asm__ volatile("dsb" ::: "memory");
}

/* Clean [start, end) to the point of coherency, for a DMA read. */
static void dcache_clean_range(const void *start, const void *end)
{
    u32 ctr;
    __asm__ volatile("mrc p15, 0, %0, c0, c0, 1" : "=r"(ctr));
    const u32 line = 4u << ((ctr >> 16) & 15u);
    for (u32 a = (u32)(uintptr_t)start & ~(line - 1u); a < (u32)(uintptr_t)end; a += line) {
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" ::"r"(a)); /* DCCMVAC */
    }
    __asm__ volatile("dsb" ::: "memory");
}
#endif

void t117_dcache_clean(const void *start, const void *end)
{
#ifdef MOS_DCACHE
    if (g_dcache) {
        dcache_clean_range(start, end);
    }
#else
    (void)start;
    (void)end;
#endif
}

int t117_cache_init(void)
{
#ifdef MOS_DCACHE
    for (u32 i = 0; i < 4096u; i++) {
        /* section, AP = 3 (read/write), TEX/C/B = 0 (strongly ordered), XN */
        g_ttb[i] = i << 20 | 3u << 10 | 1u << 4 | 2u;
    }
    for (u32 i = 0x800u; i < 0x820u; i++) {
        g_ttb[i] = i << 20 | 3u << 10 | 3u << 2 | 2u;   /* C, B: write-back */
    }
    /* ACTLR as fpdoom sets it: SMP on (the A7 caches need it), prefetch. */
    __asm__ volatile("mcr p15, 0, %0, c1, c0, 1" ::"r"(0x6040u));
    dcache_invalidate_all();
    __asm__ volatile("mcr p15, 0, %0, c8, c7, 0\n\t"  /* TLBIALL */
                     "mcr p15, 0, %0, c7, c5, 0\n\t"  /* ICIALLU */
                     "mcr p15, 0, %0, c7, c5, 6\n\t"  /* BPIALL */
                     "dsb\n\tisb" ::"r"(0u) : "memory");
    /* TTBR0 with fpdoom's walk attributes; TTBCR.N = 0; domain 0 client.
     * fpdoom makes it a manager (0x57), but the XN bit is not checked for
     * manager domains, so it would not keep the core from prefetching
     * instructions out of device registers. As a client, AP = 3 still allows
     * every load and store. */
    __asm__ volatile("mcr p15, 0, %0, c2, c0, 0" ::"r"((u32)(uintptr_t)g_ttb | 0x49u));
    __asm__ volatile("mcr p15, 0, %0, c2, c0, 2" ::"r"(0u));
    __asm__ volatile("mcr p15, 0, %0, c3, c0, 0" ::"r"(1u));
    __asm__ volatile("dsb\n\tisb" ::: "memory");
    u32 sctlr;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
    sctlr |= 1u | 4u | 0x1000u;             /* M, C, I */
    sctlr &= ~(2u | 1u << 28);              /* no alignment trap, TRE off */
    sctlr &= ~(1u << 29 | 1u << 20 | 1u << 19); /* AFE, UWXN, WXN off: AP = 3 is
                                             * read/write and RAM stays executable */
    __asm__ volatile("mcr p15, 0, %0, c1, c0, 0\n\tisb" ::"r"(sctlr) : "memory");
    g_dcache = 1;
#endif
    return g_dcache;
}

/* -------------------------------------------------------------- USB log -- */

/* After fpdoom ums9117/usbio.c (public domain). The payload is loaded through
 * the boot ROM's USB download mode, so the controller is on and enumerated
 * (Spreadtrum 1782:4d00, a serial port on the PC) when kmain starts; fpdoom
 * relies on the same. Addresses and bits are fpdoom's:
 *   0x20200000  USB device controller (EP0 FIFO at +0x20, flags at +0x12)
 *   0x20201be0 + ep * 32  per-endpoint DMA: +4 start, +8 control/status
 *               (bit 18 done, bit 26 acknowledge), +0x14 transfer descriptor
 *   endpoint 5  bulk IN (to the PC); endpoint 6 bulk OUT (not used here)
 * Differences: fpdoom's usb_write spins until the PC has read the data; here
 * a transfer is started and checked later, so with no PC the OS never stops.
 * The EP0 waits are bounded. Nothing is received: the OUT endpoint is left
 * unarmed, so the controller never writes into this payload's memory.
 * Evidence for the TA-1272: CODE IMPLEMENTED. */
#define USB_DEV 0x20200000u
#define USB_EP_DMA(ep) (0x20201be0u + (u32)(ep) * 32u)
#define MEM1(a) (*(volatile u8 *)(a))
#define MEM2(a) (*(volatile u16 *)(a))

typedef struct {
    u32 ptr;
    u16 len1, len2;
    u32 flags;
} usb_trans;

static usb_trans g_usb_tx __attribute__((aligned(16)));
static int g_usb_size64;
static u32 g_usb_events;

/* Waits (at most 5 ms) for the EP0 stage to finish; 0 when it did. */
static int usb_ep0_wait(void)
{
    const u32 t0 = t117_millis();
    while (!(MEM2(USB_DEV + 0x2u) & 1u)) {
        if (t117_millis() - t0 > 5u) {
            return -1;
        }
    }
    return 0;
}

static const u8 k_usb_dev_desc[18] __attribute__((aligned(4))) = {
    0x12, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 0x40, 0x82,
    0x17, 0x00, 0x4d, 0xff, 0xff, 0x00, 0x00, 0x00, 0x01};

static u8 g_usb_config_desc[32] __attribute__((aligned(4))) = {
    0x09, 0x02, 0x20, 0x00, 0x01, 0x01, 0x00, 0xc0, 0x32, 0x09, 0x04,
    0x00, 0x00, 0x02, 0xff, 0x00, 0x00, 0x00, 0x07, 0x05, 0x85, 0x02,
    0x00, 0x02, 0x00, 0x07, 0x05, 0x06, 0x02, 0x00, 0x02, 0x00};

static void usb_ep_config(void)
{
    const u32 b = USB_DEV;
    const u16 n = g_usb_size64 ? 64u : 0x200u;
    MEM1(b + 0xe) = 5;
    MEM2(b + 0x6) = 0x21;
    MEM2(b + 0x8) = 0x40;
    MEM1(b + 0x62) = 0x17;
    MEM2(b + 0x64) = 0x108;
    MEM2(b + 0x150) = n;
    MEM1(b + 0x152) = 0x48;
    MEM1(b + 0x153) = 0x20;
    MEM1(b + 0x153) |= 0x94;
    MEM1(b + 0xe) = 6;
    MEM1(b + 0x63) = 0x17;
    MEM2(b + 0x66) = 8;
    MEM2(b + 0x164) = n;
    MEM1(b + 0x166) = 0x90;
    MEM1(b + 0x167) |= 0xa8;
}

static void usb_send_desc(const u8 *setup)
{
    MEM1(USB_DEV + 0x12u) |= 0x40;
    const u32 type = setup[3];
    u32 n = setup[6];
    const u8 *d;
    u32 size;
    if (type == 1) {
        d = k_usb_dev_desc;
        size = sizeof(k_usb_dev_desc);
    } else if (type == 2) {
        if (g_usb_size64) {             /* full speed: 64-byte bulk packets */
            g_usb_config_desc[9 + 9 + 4] = 64;
            g_usb_config_desc[9 + 9 + 5] = 0;
            g_usb_config_desc[9 + 9 + 7 + 4] = 64;
            g_usb_config_desc[9 + 9 + 7 + 5] = 0;
        }
        d = g_usb_config_desc;
        size = sizeof(g_usb_config_desc);
    } else {
        return;
    }
    if (n > size) {
        n = size;
    }
    for (u32 i = 0; i < n; i++) {
        MEM1(USB_DEV + 0x20u) = d[i];
    }
    MEM1(USB_DEV + 0x12u) |= 0x0a;
}

/* One EP0 setup packet, as fpdoom's usb_sys_events. fpdoom's loop reads the
 * FIFO with i incremented twice per pass (4 reads into buf[0], [2], [4],
 * [6]); the FIFO register at +0x20 is read as a byte. Here the 8 bytes of
 * the setup packet are read in order. UNVERIFIED which of the two the
 * controller expects: if the PC cannot open the port, this is the first
 * place to look. */
static void usb_ep0_event(void)
{
    if (!(MEM1(USB_DEV + 0x12u) & 1u)) {
        return;
    }
    u8 setup[8];
    for (int i = 0; i < 8; i++) {
        setup[i] = MEM1(USB_DEV + 0x20u);
    }
    g_usb_events++;
    if (setup[0] & 0x60) {              /* class request, e.g. the port opened */
        MEM1(USB_DEV + 0x12u) |= 0x48;
        if (usb_ep0_wait() == 0 && (setup[0] & 0x7f) == 0x21 && setup[2]) {
            usb_ep_config();
        }
    } else if (setup[1] == 5) {         /* SET_ADDRESS */
        MEM1(USB_DEV + 0x12u) |= 0x48;
        if (usb_ep0_wait() == 0) {
            MEM1(USB_DEV) = setup[2];
        }
    } else if (setup[1] == 6) {         /* GET_DESCRIPTOR */
        usb_send_desc(setup);
    } else if (setup[1] == 9) {         /* SET_CONFIGURATION */
        MEM1(USB_DEV + 0x12u) |= 0x48;
        (void)usb_ep0_wait();
    } else if (setup[1] == 0) {         /* GET_STATUS and the like: zeros */
        MEM1(USB_DEV + 0x12u) |= 0x40;
        const u32 n = setup[6] | (u32)setup[7] << 8;
        for (u32 i = 0; i < n && i < 64u; i++) {
            MEM1(USB_DEV + 0x20u) = 0;
        }
        MEM1(USB_DEV + 0x12u) |= 0x0a;
    }
}

void t117_usb_poll(void)
{
    if (MEM1(USB_DEV + 0xau) & 4u) {
        g_usb_size64 = (MEM1(USB_DEV + 0x1u) & 0x10u) == 0;
    }
    if (MEM2(USB_DEV + 0x2u) & 1u) {
        MEM1(USB_DEV + 0xeu) = 0;
        usb_ep0_event();
    }
}

u32 t117_usb_events(void)
{
    return g_usb_events;
}

static int usb_tx_start(void *ctx, const u8 *buf, u32 len)
{
    (void)ctx;
    if (len == 0 || len > 0xffffu) {
        return -1;
    }
    usb_trans *tr = &g_usb_tx;
    tr->ptr = (u32)(uintptr_t)buf;
    tr->len1 = 0x20;
    tr->len2 = (u16)len;
    tr->flags = 5;
    t117_dcache_clean(buf, buf + len);
    t117_dcache_clean(tr, (const u8 *)tr + sizeof(*tr));
    const u32 b = USB_EP_DMA(5);
    MEM4(b + 8u) |= 4u;
    MEM4(b + 0x14u) = (u32)(uintptr_t)tr;
    MEM4(b + 4u) |= 1u;
    return 0;
}

static int usb_tx_busy(void *ctx)
{
    (void)ctx;
    const u32 b = USB_EP_DMA(5);
    const u32 a = MEM4(b + 8u);
    if (!(a & 1u << 18)) {
        return 1;
    }
    MEM4(b + 8u) = a | 1u << 26;        /* acknowledge, as fpdoom */
    return 0;
}

static const mos_usblog_port k_usb_port = {usb_tx_start, usb_tx_busy, MOS_NULL};

const mos_usblog_port *t117_usb_log_port(void)
{
    return &k_usb_port;
}

/* -------------------------------------------------------------- idle -- */

/* See mos_t117.h. Nothing here comes from the phone's firmware: the CBAR
 * register, the GIC-400 register map (GICD_CTLR 0x000, ISENABLER0 0x100,
 * ISPENDR0 0x200, IPRIORITYR 0x400, IIDR 0x008; GICC_CTLR 0x000, PMR 0x004,
 * IIDR 0x0fc) and the timer PPIs are the ARM architecture's and the
 * Cortex-A7's. Evidence for the TA-1272: CODE IMPLEMENTED; the firmware's
 * own strings name a gic_phy.c driver, so a GIC is there. */
static u32 g_gicd, g_gicc, g_cnt_per_ms, g_idle_ready;

static u64 cntpct(void)
{
    u32 lo, hi;
    __asm__ volatile("isb\n\tmrrc p15, 0, %0, %1, c14" : "=r"(lo), "=r"(hi));
    return (u64)hi << 32 | lo;
}

static void cntp_set(u32 ticks, u32 ctl)
{
    __asm__ volatile("mcr p15, 0, %0, c14, c2, 0" ::"r"(ticks));  /* CNTP_TVAL */
    __asm__ volatile("mcr p15, 0, %0, c14, c2, 1\n\tisb" ::"r"(ctl)); /* CNTP_CTL */
}

int t117_idle_init(void)
{
    g_idle_ready = 0;
    u32 cbar;
    __asm__ volatile("mrc p15, 4, %0, c15, c0, 0" : "=r"(cbar));
    const u32 periph = cbar & 0xffff8000u;
    if (periph == 0) {
        return -1;
    }
    g_gicd = periph + 0x1000u;
    g_gicc = periph + 0x2000u;
    if ((MEM4(g_gicd + 0x008u) & 0xfffu) != 0x43bu || (MEM4(g_gicc + 0x0fcu) & 0xfffu) != 0x43bu) {
        return -2;                          /* implementer is not ARM */
    }
    /* timer rate, measured against the 1 ms system timer */
    const u32 t0 = t117_millis();
    while (t117_millis() == t0) {
    }
    const u64 c0 = cntpct();
    const u32 t1 = t117_millis();
    while (t117_millis() - t1 < 20u) {
    }
    const u64 ticks = cntpct() - c0;
    g_cnt_per_ms = (u32)(ticks / 20u);
    if (g_cnt_per_ms == 0) {
        return -3;
    }
    /* the two physical-timer PPIs: priority 0xa0, enabled; distributor and
     * CPU interface on (both groups: whichever this core runs in) */
    for (u32 id = 29; id <= 30; id++) {
        MEM1(g_gicd + 0x400u + id) = 0xa0u;
    }
    MEM4(g_gicd + 0x100u) = 1u << 29 | 1u << 30;
    MEM4(g_gicd + 0x000u) |= 3u;
    MEM4(g_gicc + 0x004u) = 0xf0u;
    MEM4(g_gicc + 0x000u) |= 3u;
    /* proof before any WFI: fire the timer and see it pending at the GIC */
    cntp_set(g_cnt_per_ms, 1u);
    const u32 t2 = t117_millis();
    int seen = 0;
    while (t117_millis() - t2 < 5u && !seen) {
        seen = (MEM4(g_gicd + 0x200u) & (1u << 29 | 1u << 30)) != 0;
    }
    cntp_set(0, 2u);                        /* off, masked */
    if (!seen) {
        return -4;
    }
    g_idle_ready = 1;
    return 0;
}

void t117_idle(u32 ms)
{
    if (!g_idle_ready || ms == 0) {
        return;
    }
    cntp_set(ms * g_cnt_per_ms, 1u);
    __asm__ volatile("dsb\n\twfi" ::: "memory");
    cntp_set(0, 2u);                        /* the level drops: no longer pending */
}

u32 t117_idle_info(u32 *periphbase, u32 *timer_khz)
{
    if (periphbase != MOS_NULL) {
        *periphbase = g_gicd ? g_gicd - 0x1000u : 0u;
    }
    if (timer_khz != MOS_NULL) {
        *timer_khz = g_cnt_per_ms;
    }
    return g_idle_ready;
}

/* ------------------------------------------------------------- microSD -- */

/* After fpdoom ums9117/sdio.c (public domain): SDIO0 at 0x20300000, its
 * enable/reset bits at 0x20e01000/0x20e01004, the clock source at
 * 0x2150006c (1 = 26 MHz base), the card's two supplies in the SC2720
 * (LDO_SDCORE at 0xd00, LDO_SDIO at 0xd0c, bit 0 = power down), and the pin
 * setup fpdoom writes before use. The command sequence is the SD standard's.
 * Differences from fpdoom, chosen to be safer:
 *   - every wait has a time limit (fpdoom spins);
 *   - transfers go through a 512-byte, cache-line aligned buffer of this
 *     driver, cleaned/invalidated around the DMA in the cached build;
 *   - block or byte addressing follows the card's CCS bit (fpdoom treats
 *     every SD 2.0 card as block-addressed, which would misread a <= 2 GB
 *     SDSC card);
 *   - no high-speed switch: 25 MHz is enough to load a game and avoids the
 *     extra CMD6 data transfer.
 * fpdoom notes that the card-detect bit does not work, so "no card" shows as
 * ACMD41 timing out. Evidence for the TA-1272: CODE IMPLEMENTED. */
typedef volatile struct {
    u32 blk_cnt, blk_size, arg, tr_mode;
    u32 resp[4];
    u32 dummy1, state, ctrl1, clk_ctrl;
    u32 int_st, int_en, int_sig, ctrl2;
    u32 cap1, cap2, dummy2[2];
    u32 force_evt, adma_err, adma2_addr_l, adma2_addr_h;
} t117_sdio_regs;

#define SDIO0 ((t117_sdio_regs *)0x20300000u)
#define SDIO_BASE_FREQ 26000000u

enum {
    SD_CMD_DATA = 1u << 21, SD_CMD_IND_CHK = 1u << 20, SD_CMD_CRC_CHK = 1u << 19,
    SD_SUB_CMD = 1u << 18,
    SD_RESP_0 = 0u << 16, SD_RESP_136 = 1u << 16, SD_RESP_48 = 2u << 16, SD_RESP_48B = 3u << 16,
    SD_CMD_READ = 1u << 4, SD_CMD_DMA = 1u << 0,
    SD_INT_RESP_ERR = 1u << 27, SD_INT_DATA_END = 1u << 22, SD_INT_DATA_CRC = 1u << 21,
    SD_INT_DATA_TIMEOUT = 1u << 20, SD_INT_CMD_INDEX = 1u << 19, SD_INT_CMD_END = 1u << 18,
    SD_INT_CMD_CRC = 1u << 17, SD_INT_CMD_TIMEOUT = 1u << 16, SD_INT_ERR = 1u << 15,
    SD_INT_DMA = 1u << 3, SD_INT_TR_DONE = 1u << 1, SD_INT_CMD_DONE = 1u << 0,
};

#define SD_CMD(n, resp) ((u32)(n) << 24 | (resp))
#define SD_INT_COMMON (SD_INT_CMD_DONE | SD_INT_RESP_ERR | SD_INT_CMD_INDEX | SD_INT_CMD_END | \
                       SD_INT_CMD_CRC | SD_INT_CMD_TIMEOUT)
#define SD_INT_NOIDX (SD_INT_CMD_DONE | SD_INT_RESP_ERR | SD_INT_CMD_END | SD_INT_CMD_CRC | \
                      SD_INT_CMD_TIMEOUT)
#define SD_INT_DATA (SD_INT_NOIDX | SD_INT_DATA_END | SD_INT_DATA_CRC | SD_INT_DATA_TIMEOUT | \
                     SD_INT_TR_DONE | SD_INT_DMA)

static int pmic_read(void *ctx, u32 reg, u32 *value);
static int pmic_write(void *ctx, u32 reg, u32 value);

static u8 g_sd_block[512] __attribute__((aligned(64)));
static u32 g_sd_shift = 9;          /* 9: byte addresses (SDSC), 0: block (SDHC) */
static int g_sd_ready;
static int g_sd_step;               /* where init stopped, for Diagnostics */
static u32 g_sd_errors;

/* Waits for bits of a register with a time limit; 0 when they came. */
static int sd_wait_set(volatile u32 *reg, u32 bits, int want_set, u32 ms)
{
    const u32 t0 = t117_millis();
    while (((*reg & bits) != 0) != want_set) {
        if (t117_millis() - t0 > ms) {
            return -1;
        }
    }
    return 0;
}

static int sd_clk_on(void)
{
    SDIO0->clk_ctrl |= 1u;                          /* internal clock */
    if (sd_wait_set(&SDIO0->clk_ctrl, 2u, 1, 50u) != 0) {
        return -1;                                  /* not stable */
    }
    SDIO0->clk_ctrl |= 4u;                          /* SD clock out */
    return 0;
}

static int sd_freq(u32 hz)
{
    u32 div = (SDIO_BASE_FREQ - 1u) / hz;
    if (div > 0x3ffu) {
        div = 0x3ffu;
    }
    SDIO0->clk_ctrl &= ~4u;
    SDIO0->clk_ctrl &= ~1u;
    SDIO0->clk_ctrl = (SDIO0->clk_ctrl & ~0xffc0u) | (div & 0xffu) << 8 | (div >> 8) << 6;
    return sd_clk_on();
}

/* One command; returns the interrupt status (SD_INT_ERR set on failure, and
 * also on a time-out of the wait itself). */
static u32 sd_cmd(u32 tr, u32 arg, u32 ints, int data, u32 *resp)
{
    if (!data) {
        tr |= SD_SUB_CMD;
    }
    SDIO0->int_en = 0;
    SDIO0->int_st = ~0u;
    SDIO0->int_en = ints;
    if (data) {
        SDIO0->blk_size = 512;
        SDIO0->blk_cnt = 1;
        SDIO0->adma2_addr_l = (u32)(uintptr_t)g_sd_block;
        SDIO0->adma2_addr_h = 0;
        t117_dcache_clean(g_sd_block, g_sd_block + sizeof(g_sd_block));
    }
    SDIO0->arg = arg;
    SDIO0->tr_mode = tr;
    const u32 done = data ? SD_INT_TR_DONE | SD_INT_ERR : SD_INT_CMD_DONE | SD_INT_ERR;
    const u32 t0 = t117_millis();
    u32 st;
    while (!((st = SDIO0->int_st) & done)) {
        if (t117_millis() - t0 > 500u) {
            g_sd_errors++;
            return SD_INT_ERR | SD_INT_CMD_TIMEOUT;
        }
    }
    if (st & SD_INT_ERR) {
        g_sd_errors++;
    } else if (resp != MOS_NULL) {
        for (int i = 0; i < 4; i++) {
            resp[i] = SDIO0->resp[i];
        }
    }
    return st;
}

static int sd_ok(u32 st)
{
    return (st & SD_INT_CMD_DONE) && !(st & SD_INT_ERR);
}

int t117_sd_init(void)
{
    u32 resp[4];
    g_sd_ready = 0;
    g_sd_step = 1;
    MEM4(0x20e01000u) = 0x80u;                      /* SDIO0 enable */
    MEM4(0x20e01004u) = 0x800u;                     /* reset */
    busy_delay(0x100);
    MEM4(0x20e02004u) = 0x800u;
    for (u32 i = 0; i < 6u * 4u; i += 4u) {         /* pins, as fpdoom */
        MEM4(0x402a0120u + i) = 0;
    }
    for (u32 i = 0; i < 5u * 4u; i += 4u) {
        MEM4(0x402a0520u + i) = 0x100080u;
    }
    MEM4(0x402a0520u + 5u * 4u) = 0x180000u;
    g_sd_step = 2;                                  /* card supplies on */
    u32 v;
    if (pmic_read(MOS_NULL, 0xd00u, &v) != 0 || pmic_write(MOS_NULL, 0xd00u, v & ~1u) != 0 ||
        pmic_read(MOS_NULL, 0xd0cu, &v) != 0 || pmic_write(MOS_NULL, 0xd0cu, v & ~1u) != 0) {
        return -g_sd_step;
    }
    MEM4(0x2150006cu) = (MEM4(0x2150006cu) & ~7u) | 1u;   /* 26 MHz base */
    g_sd_step = 3;                                  /* controller reset */
    SDIO0->clk_ctrl |= 1u << 24;
    if (sd_wait_set(&SDIO0->clk_ctrl, 1u << 24, 0, 50u) != 0 || sd_freq(400000u) != 0) {
        return -g_sd_step;
    }
    SDIO0->clk_ctrl = (SDIO0->clk_ctrl & ~(15u << 16)) | 8u << 16;  /* data time-out */
    SDIO0->ctrl2 &= ~(1u << 27);                    /* no CMD23 */

    g_sd_step = 4;                                  /* CMD0, CMD8 */
    sd_cmd(SD_CMD(0, SD_RESP_0), 0, SD_INT_CMD_DONE, 0, MOS_NULL);
    int v2 = 0;
    u32 t0 = t117_millis();
    for (;;) {
        const u32 st = sd_cmd(SD_CMD(8, SD_RESP_48) | SD_CMD_IND_CHK | SD_CMD_CRC_CHK, 0x1aa,
                              SD_INT_COMMON, 0, resp);
        if (sd_ok(st) && (resp[0] & 0xfffu) == 0x1aau) {
            v2 = 1;
            break;
        }
        if (!(st & SD_INT_CMD_TIMEOUT) || t117_millis() - t0 > 500u) {
            break;                                  /* an SD 1.x card, or none */
        }
        t117_wait_ms(20);
    }
    g_sd_step = 5;                                  /* ACMD41: power-up */
    t0 = t117_millis();
    for (;;) {
        u32 st = sd_cmd(SD_CMD(55, SD_RESP_48) | SD_CMD_IND_CHK | SD_CMD_CRC_CHK, 0,
                        SD_INT_COMMON, 0, MOS_NULL);
        if (sd_ok(st)) {
            st = sd_cmd(SD_CMD(41, SD_RESP_48), 0xff8000u | (u32)v2 << 30,
                        SD_INT_CMD_DONE | SD_INT_RESP_ERR | SD_INT_CMD_END | SD_INT_CMD_TIMEOUT,
                        0, resp);
            if (sd_ok(st) && (resp[0] & 0x80000000u)) {
                break;                              /* ready */
            }
        }
        /* time-out: no card; a card that answers may take up to a second */
        if (t117_millis() - t0 > ((st & SD_INT_CMD_TIMEOUT) ? 500u : 2000u)) {
            return -g_sd_step;
        }
        t117_wait_ms(20);
    }
    g_sd_shift = v2 && (resp[0] & 0x40000000u) ? 0u : 9u;   /* CCS */
    g_sd_step = 6;                                  /* CID, RCA, CSD, select */
    if (!sd_ok(sd_cmd(SD_CMD(2, SD_RESP_136) | SD_CMD_CRC_CHK, 0, SD_INT_NOIDX, 0, resp)) ||
        !sd_ok(sd_cmd(SD_CMD(3, SD_RESP_48) | SD_CMD_IND_CHK | SD_CMD_CRC_CHK, 0, SD_INT_COMMON,
                      0, resp))) {
        return -g_sd_step;
    }
    const u32 rca = resp[0] & 0xffff0000u;
    if (!sd_ok(sd_cmd(SD_CMD(9, SD_RESP_136) | SD_CMD_CRC_CHK, rca, SD_INT_NOIDX, 0, resp)) ||
        sd_freq(25000000u) != 0 ||
        !sd_ok(sd_cmd(SD_CMD(7, SD_RESP_48B) | SD_CMD_IND_CHK | SD_CMD_CRC_CHK, rca,
                      SD_INT_COMMON, 0, resp))) {
        return -g_sd_step;
    }
    g_sd_step = 7;                                  /* 4-bit bus, 512-byte blocks */
    if (!sd_ok(sd_cmd(SD_CMD(55, SD_RESP_48) | SD_CMD_IND_CHK | SD_CMD_CRC_CHK, rca,
                      SD_INT_COMMON, 0, MOS_NULL)) ||
        !sd_ok(sd_cmd(SD_CMD(6, SD_RESP_48) | SD_CMD_IND_CHK | SD_CMD_CRC_CHK, 2, SD_INT_COMMON,
                      0, resp))) {
        return -g_sd_step;
    }
    SDIO0->ctrl1 = (SDIO0->ctrl1 & ~0x22u) | 2u;
    if (!sd_ok(sd_cmd(SD_CMD(16, SD_RESP_48) | SD_CMD_IND_CHK | SD_CMD_CRC_CHK, 512,
                      SD_INT_COMMON, 0, resp))) {
        return -g_sd_step;
    }
    g_sd_step = 0;
    g_sd_ready = 1;
    return 0;
}

/* After a failed transfer: reset the command and data lines, as the SD Host
 * Controller standard asks before the next command (Software Reset register,
 * CMD and DAT bits; the "all" bit next to them is the one fpdoom uses, and the
 * register layout is the standard's). Without it one CRC error could leave
 * the card unreadable until it is started again. */
static void sd_recover(void)
{
    SDIO0->clk_ctrl |= 3u << 25;
    (void)sd_wait_set(&SDIO0->clk_ctrl, 3u << 25, 0, 10u);
}

/* One block, up to three times: reading or writing the same block again is
 * harmless. */
static int sd_transfer(u32 tr, u32 arg, u32 ints)
{
    for (int attempt = 0; attempt < 3; attempt++) {
        if (sd_ok(sd_cmd(tr, arg, ints, 1, MOS_NULL))) {
            return 0;
        }
        sd_recover();
    }
    return -1;
}

static int sd_read_block(void *ctx, u32 lba, u8 *buf)
{
    (void)ctx;
    if (!g_sd_ready) {
        return -1;
    }
    if (sd_transfer(SD_CMD(17, SD_RESP_48) | SD_CMD_IND_CHK | SD_CMD_CRC_CHK | SD_CMD_DMA |
                        SD_CMD_READ | SD_CMD_DATA,
                    lba << g_sd_shift, SD_INT_DATA) != 0) {
        return -1;
    }
#ifdef MOS_DCACHE
    if (t117_dcache_on()) {
        dcache_invalidate_range(g_sd_block, g_sd_block + sizeof(g_sd_block));
    }
#endif
    mos_memcpy(buf, g_sd_block, sizeof(g_sd_block));
    return 0;
}

static int sd_write_block(void *ctx, u32 lba, const u8 *buf)
{
    (void)ctx;
    if (!g_sd_ready) {
        return -1;
    }
    mos_memcpy(g_sd_block, buf, sizeof(g_sd_block));
    return sd_transfer(SD_CMD(24, SD_RESP_48) | SD_CMD_IND_CHK | SD_CMD_CRC_CHK | SD_CMD_DMA |
                           SD_CMD_DATA,
                       lba << g_sd_shift, SD_INT_DATA & ~SD_INT_DATA_END);
}

static const mos_blockdev k_sd_dev = {sd_read_block, sd_write_block, MOS_NULL};

const mos_blockdev *t117_sd_dev(void)
{
    return &k_sd_dev;
}

u32 t117_sd_errors(void)
{
    return g_sd_errors;
}

const char *t117_sd_state(void)
{
    static const char *const k_steps[] = {"sẵn sàng",          "chưa khởi tạo",
                                          "không bật được nguồn thẻ", "bộ điều khiển không phản hồi",
                                          "CMD0/CMD8",         "không có thẻ (ACMD41)",
                                          "đọc thông tin thẻ lỗi", "đặt bus 4-bit lỗi"};
    if (g_sd_ready) {
        return k_steps[0];
    }
    return g_sd_step >= 1 && g_sd_step <= 7 ? k_steps[g_sd_step] : "?";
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

/* fpdoom's adi_read with a time limit: it runs during boot, before anything
 * is on the screen, where a silent PMIC must not stop the OS. */
static int adi_read(u32 addr, u32 *value)
{
    const u32 t0 = t117_millis();
    MEM4(ADI_BASE + 0x28u) = addr;
    for (;;) {
        const u32 a = MEM4(ADI_BASE + 0x2cu);
        if (!(a & 0x80000000u)) {
            *value = a & 0xffffu;
            return 0;
        }
        if (t117_millis() - t0 > 3u) {
            return -1;
        }
    }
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

/* Read, change the bits of mask, write; nothing is written after a failed
 * read. */
static int adi_update(u32 addr, u32 mask, u32 bits)
{
    u32 v;
    if (adi_read(addr, &v) != 0) {
        return -1;
    }
    return adi_write(addr, (v & ~mask) | bits);
}

/* PMIC registers through the ADI, for src/drivers/pmic_sc2720.c. The SC2720
 * sees offset r at 0x40600000 + 0x8000 + r (mainline spi-sprd-adi.c,
 * ADI_10BIT_SLAVE_OFFSET; the backlight registers above sit in the same
 * window). Unlike adi_read this checks which register answered. */
#define T117_PMIC_WINDOW (ADI_BASE + 0x8000u)

/* Wait until the ADI write FIFO is empty (REG_ADI_ARM_FIFO_STS bit 10), so a
 * read issued next cannot overtake a write still queued: mainline drains it
 * before writes, FPLinux's UMS9117 driver after every transaction. */
static int adi_drain(void)
{
    const u32 t0 = t117_millis();
    while (!(MEM4(ADI_BASE + 0x30u) & 0x400u)) {        /* BIT_FIFO_EMPTY */
        if (t117_millis() - t0 > 3u) {
            return -1;
        }
    }
    return 0;
}

static int pmic_read(void *ctx, u32 reg, u32 *value)
{
    (void)ctx;
    if (reg >= 0x1000u || adi_drain() != 0) {
        return -1;
    }
    const u32 t0 = t117_millis();
    MEM4(ADI_BASE + 0x28u) = T117_PMIC_WINDOW + reg;     /* REG_ADI_RD_CMD */
    for (;;) {
        const u32 a = MEM4(ADI_BASE + 0x2cu);            /* REG_ADI_RD_DATA */
        if (!(a & 0x80000000u)) {                        /* BIT_RD_CMD_BUSY */
            /* Bits 30:16 echo the address read. FPLinux uses mainline's r3
             * rule for UMS9117 (echo = command bits 16:2); r2 parts echo bits
             * 14:0. Accept either, compared inside this 4 KiB window, and
             * refuse an answer that belongs to another register. */
            const u32 echo = (a >> 16) & 0x7fffu;
            const int r3 = (echo & 0x3ffu) == ((reg >> 2) & 0x3ffu);
            const int r2 = (echo & 0xfffu) == (reg & 0xffcu);
            if (!r3 && !r2) {
                return -1;
            }
            *value = a & 0xffffu;
            return 0;
        }
        if (t117_millis() - t0 > 3u) {
            return -1;
        }
    }
}

static int pmic_write(void *ctx, u32 reg, u32 value)
{
    (void)ctx;
    if (reg >= 0x1000u || adi_drain() != 0) {
        return -1;
    }
    return adi_write(T117_PMIC_WINDOW + reg, value & 0xffffu);
}

static u32 pmic_millis(void *ctx)
{
    (void)ctx;
    return t117_millis();
}

static const mos_pmic_bus k_pmic = {pmic_read, pmic_write, pmic_millis, MOS_NULL};

const mos_pmic_bus *t117_pmic_bus(void)
{
    return &k_pmic;
}

/* Power key: the PMIC's EIC, debounced level of input 1 at 0x40608280 (low =
 * pressed). Set-up as fpdoom ums9117/syscode.c eic_enable (public domain):
 * the same five read-modify-writes and the debounce mask for input 1. */
static int g_pwr_ready;

static int pmic_or(u32 reg, u32 bits)
{
    u32 v;
    if (pmic_read(MOS_NULL, reg, &v) != 0) {
        return -1;
    }
    return pmic_write(MOS_NULL, reg, v | bits);
}

int t117_power_key_init(void)
{
    if (pmic_or(0x0c8u, 0x10u) != 0 || pmic_write(MOS_NULL, 0x298u, 0) != 0 ||
        pmic_or(0xc08u, 0x08u) != 0 || pmic_or(0xe40u, 0x01u) != 0 ||
        pmic_or(0xc10u, 0x08u) != 0 || pmic_or(0x284u, 1u << 1) != 0) {   /* EIC_DBNC_DMSK */
        g_pwr_ready = 0;
        return -1;
    }
    g_pwr_ready = 1;
    return 0;
}

int t117_power_key(void)
{
    u32 v;
    if (!g_pwr_ready || pmic_read(MOS_NULL, 0x280u, &v) != 0) {          /* EIC_DBNC_DATA */
        return -1;
    }
    return ((v >> 1) & 1u) ^ 1u;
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
    u32 v;
    return adi_read(0x40608000u + 0x180u, &v) == 0 && ((v >> 12) & 1u);
}

/* fpdoom backlight_init (BACKLIGHT_METHOD 1). */
static void backlight_init(void)
{
    adi_update(0x40608c08u, 0x200u, 0x200u);
    adi_update(0x40608c10u, 0x80u, 0x80u);          /* 0x80 backlight */
    adi_update(0x40608decu, 5u, 0);
    adi_update(0x406081c8u, 0xffu, 0);
    for (u32 i = 0; i < 4; i++) {
        adi_update(0x406081b8u + i * 4u, 0x3fu, 0);
    }
}

/* fpdoom sys_brightness, "new method" (no PWM flicker); 0..100. */
void t117_brightness(u32 percent)
{
    u32 mask = 0;
    if (percent > 100u) {
        percent = 100u;
    }
    if (percent != 0) {
        for (u32 i = 0; i < 4; i++) {
            mask |= 0xcu << (i * 4u);       /* all four channels in use */
        }
    }
    adi_update(0x406081d8u, 1u, percent != 0 ? 0u : 1u);
    adi_write(0x40608180u, mask);
    for (u32 i = 0; i < 4; i++) {
        const u32 level = (percent * T117_BL_CURRENT + 50u) / 100u;
        adi_update(0x406081b8u + i * 4u, 0x3fu, level);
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
 * describe, which is what mos_kpd's backend returns; mos_kpd_latch keeps a tap
 * shorter than one slow frame from being lost. */
static mos_kpd_latch g_kpd_latch;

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
                mos_kpd_latch_event(&g_kpd_latch, (int)((k >> 4) & 7u), (int)(k & 7u), i < 4,
                                    TA1272_KPD_DEBOUNCE);
            }
        }
    }
    mos_kpd_latch_read(&g_kpd_latch, rows, count);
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
    mos_memset(&g_kpd_latch, 0, sizeof(g_kpd_latch));
}

static const mos_kpd_backend k_kpd = {kpd_read, MOS_NULL};

const mos_kpd_backend *t117_kpd_backend(void)
{
    return &k_kpd;
}

/* ------------------------------------------------------- mos_lcd_bus glue -- */

/* ------------------------------------------------- LCDC full-frame refresh --
 *
 * fpdoom ums9117/syscode.c lcdc_init + sys_start_refresh/sys_wait_refresh and
 * lcd_spi.h spi_refresh_init/spi_refresh_next, SPI branch, spi_mode 1. The
 * LCD controller reads the RGB565 frame from RAM and pushes it into the SPI1
 * TX FIFO by itself; the CPU only starts it. Register layout: fpdoom
 * syscode.h lcdc_base_t. Unlike fpdoom, every wait has a time limit, and a
 * failure hands the panel back to the byte path. */

typedef volatile struct {
    u32 ctrl, disp_size, lcm_start, lcm_size;       /* 0x00 */
    u32 bg_color, fifo_status, sync_delay, pad0;
    struct {                                        /* 0x20 */
        u32 ctrl, y_base_addr, uv_base_addr, size_xy;
        u32 pitch, disp_xy, pad[6];
    } img;
    struct {                                        /* 0x50, 0x80, 0xb0 */
        u32 ctrl, base_addr, alpha_base_addr, size_xy;
        u32 pitch, disp_xy, alpha, grey_rgb;
        u32 ck, pad[3];
    } ocd[3];
    struct {                                        /* 0xe0 */
        u32 ctrl, base_addr, start_xy, size_xy;
        u32 pitch, pad[3];
    } cap;
    struct {                                        /* 0x100 */
        u32 ctrl, contrast, saturation, brightness;
    } y2r;
    struct {                                        /* 0x110 */
        u32 en, clr, status, raw;
    } irq;
} lcdc_regs;

_Static_assert(__builtin_offsetof(lcdc_regs, img) == 0x20, "LCDC img at 0x20");
_Static_assert(__builtin_offsetof(lcdc_regs, ocd) == 0x50, "LCDC ocd1 at 0x50");
_Static_assert(__builtin_offsetof(lcdc_regs, cap) == 0xe0, "LCDC cap at 0xe0");
_Static_assert(__builtin_offsetof(lcdc_regs, y2r) == 0x100, "LCDC y2r at 0x100");
_Static_assert(__builtin_offsetof(lcdc_regs, irq) == 0x110, "LCDC irq at 0x110");
_Static_assert(__builtin_offsetof(spi_regs, ctl7) == 0x4c, "SPI ctl7 at 0x4c");
_Static_assert(__builtin_offsetof(spi_regs, ctl12) == 0x64, "SPI ctl12 at 0x64");

#define LCDC ((lcdc_regs *)0x20800000u)
#define T117_REFRESH_MS 100u        /* a full frame is ~26 ms at 48 MHz */

static int g_lcdc_on;               /* lcdc_init done */
static int g_window_dirty;          /* the byte path set a partial CASET/RASET */
static int g_spi_refresh_mode;      /* SPI1 set up for 17-bit RGB565 frames */

static int spi_wait_idle(void)
{
    const u32 t0 = t117_millis();
    while (!(SPI->sts2 & (1u << 7))) {              /* TXF_REAL_EMPTY */
        if (t117_millis() - t0 > 50u) {
            return -1;
        }
    }
    while (SPI->sts2 & (1u << 8)) {                 /* BUSY */
        if (t117_millis() - t0 > 50u) {
            return -1;
        }
    }
    return 0;
}

/* sys_wait_refresh: nothing to wait for unless a refresh was started. */
static int lcdc_wait(void)
{
    if (!(LCDC->irq.en & 1u)) {
        return 0;
    }
    const u32 t0 = t117_millis();
    while ((LCDC->irq.raw & 1u) == 0) {
        if (t117_millis() - t0 > T117_REFRESH_MS) {
            return -1;
        }
    }
    LCDC->irq.clr |= 1u;
    LCDC->irq.en &= ~1u;
    return 0;
}

/* Back to 8-bit byte frames for commands sent by the byte path. */
static int spi_leave_refresh(void)
{
    if (!g_spi_refresh_mode) {
        return 0;
    }
    if (lcdc_wait() != 0 || spi_wait_idle() != 0) {
        return -1;
    }
    SPI->ctl7 &= ~(1u << 14);                       /* RGB565_EN */
    spi_set_chnl_len(8);
    g_spi_refresh_mode = 0;
    return 0;
}

/* sys_start_refresh with page_reset (fpdoom sets it for spi_mode 1): a fresh
 * Memory Write before each frame, then the frame length and the start. */
static int lcdc_start(void)
{
    if (spi_wait_idle() != 0) {
        return -1;
    }
    SPI->ctl7 &= ~(1u << 14);                       /* RGB565_EN */
    spi_set_chnl_len(8);
    if (g_window_dirty) {
        /* The DMA frame fills the whole panel: put the window back first. */
        static const u8 k_full[2][4] = {{0, 0, (T117_LCDC_W - 1u) >> 8, (T117_LCDC_W - 1u) & 0xffu},
                                        {0, 0, (T117_LCDC_H - 1u) >> 8, (T117_LCDC_H - 1u) & 0xffu}};
        for (int c = 0; c < 2; c++) {
            if (spi_send(0, c == 0 ? 0x2au : 0x2bu) != 0) {   /* CASET / RASET */
                return -1;
            }
            for (int i = 0; i < 4; i++) {
                if (spi_send(1, k_full[c][i]) != 0) {
                    return -1;
                }
            }
        }
        g_window_dirty = 0;
    }
    if (spi_send(0, 0x2cu) != 0) {                  /* Memory Write */
        return -1;
    }
    SPI->ctl7 |= 1u << 14;                          /* RGB565_EN */
    spi_set_chnl_len(17);
    g_spi_refresh_mode = 1;
    if (spi_wait_idle() != 0) {                     /* spi_refresh_next */
        return -1;
    }
    spi_set_len((u32)T117_LCDC_W * T117_LCDC_H);
    SPI->ctl12 |= 2u;                               /* SW_TX_REQ */
    LCDC->irq.en |= 1u;
    LCDC->ctrl |= 8u;                               /* start refresh */
    return 0;
}

int t117_lcdc_init(void)
{
    if (spi_leave_refresh() != 0) {
        return -1;
    }
    spi_write_setup();

    AHB_CR(0x1000) = 0x800u;        /* AHB_PWR_ON: LCDC enable */
    AHB_CR(0x1004) = 2u;
    t117_wait_ms(10);
    AHB_CR(0x2004) = 2u;

    LCDC->ctrl |= 1u;               /* lcdc_enable */
    LCDC->ctrl |= 2u;               /* fmark_mode = 1 */
    LCDC->ctrl &= ~4u;              /* fmark_pol = 0 */
    LCDC->bg_color = 0;
    LCDC->disp_size = T117_LCDC_W | (u32)T117_LCDC_H << 16;
    LCDC->lcm_start = 0;
    LCDC->lcm_size = T117_LCDC_W | (u32)T117_LCDC_H << 16;

    /* spi_refresh_init, spi_mode 1 */
    SPI->ctl7 |= 0x80u;             /* SPI_TX_HLD_EN */
    spi_set_cd(1);
    SPI->ctl7 |= 1u << 14;          /* RGB565_EN */
    spi_set_chnl_len(17);
    g_spi_refresh_mode = 1;

    /* capture: the SPI1 TX FIFO, mode 0 */
    LCDC->cap.ctrl |= 0x20u;
    LCDC->cap.ctrl &= ~(3u << 6);
    LCDC->ctrl &= ~(7u << 5);
    LCDC->cap.base_addr = (SPI1_BASE + 0u) >> 2;    /* SPI_TXD */

    /* One refresh with no image layer, as fpdoom does: the panel shows the
     * background colour and the controller proves it finishes a frame. */
    if (lcdc_start() != 0 || lcdc_wait() != 0) {
        LCDC->irq.en &= ~1u;
        (void)spi_leave_refresh();
        return -1;
    }

    u32 a = LCDC->img.ctrl;
    a &= ~2u;                                       /* no colour key */
    a = (a & ~(15u << 4)) | 5u << 4;                /* format 5: RGB565 */
    a = (a & ~(3u << 8)) | 2u << 8;                 /* little endian */
    LCDC->img.ctrl = a;
    LCDC->img.pitch = T117_LCDC_W;
    LCDC->img.size_xy = T117_LCDC_W | (u32)T117_LCDC_H << 16;
    LCDC->img.disp_xy = 0;
    g_lcdc_on = 1;
    return 0;
}

/* ta1272_lcd_refresh_fn: starts a DMA of the whole frame and returns; the
 * next call (or any byte-path command) waits for it to finish first. The
 * frame must be 4-byte aligned. The CPU keeps drawing while the DMA reads,
 * so a frame drawn meanwhile can tear; two frame buffers would cure that.
 * With the data cache on (MOS_DCACHE) the frame is cleaned to RAM before
 * the start, as fpdoom's clean_dcache_range does. */
int t117_lcd_refresh(const mos_fb *fb)
{
    if (!g_lcdc_on || fb == MOS_NULL || fb->width != T117_LCDC_W || fb->height != T117_LCDC_H ||
        ((u32)(uintptr_t)fb->pixels & 3u) != 0) {
        return -1;
    }
    if (lcdc_wait() != 0) {
        LCDC->irq.en &= ~1u;
        g_lcdc_on = 0;
        return -1;
    }
#ifdef MOS_DCACHE
    if (g_dcache) {
        dcache_clean_range(fb->pixels, fb->pixels + (u32)fb->width * (u32)fb->height);
    }
#endif
    LCDC->img.y_base_addr = (u32)(uintptr_t)fb->pixels >> 2;
    LCDC->img.ctrl |= 1u;
    if (lcdc_start() != 0) {
        LCDC->irq.en &= ~1u;
        g_lcdc_on = 0;
        return -1;
    }
    return 0;
}

static int bus_cmd(void *ctx, u8 command)
{
    (void)ctx;
    if (spi_leave_refresh() != 0) {
        return -1;
    }
    if (command == 0x2au || command == 0x2bu) {
        g_window_dirty = 1;         /* maybe a partial window: LCDC resets it */
    }
    spi_write_setup();
    return spi_send(0, command);
}

static int bus_data(void *ctx, const u8 *bytes, u32 len)
{
    (void)ctx;
    if (spi_leave_refresh() != 0) {
        return -1;
    }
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
