/* Francis's OS - UMS9117 (T117) chip support for the TA-1272 payload
 * (src/platform/arm/t117_hw.c, after fpdoom, public domain). ARM build only. */
#ifndef MOS_T117_H
#define MOS_T117_H

#include "mos_kpd.h"
#include "mos_lcd.h"
#include "mos_pmic.h"
#include "mos_types.h"

/* MMU and data cache (build with MOS_DCACHE, see t117_hw.c): turns them on
 * the way fpdoom's UMS9117 entry does. Call first thing in kmain. Returns 1
 * when the cache is on, 0 in a build without MOS_DCACHE. t117_dcache_on
 * reports the state for Diagnostics. */
int t117_cache_init(void);
int t117_dcache_on(void);

/* Clean [start, end) from the data cache to RAM before a DMA reads it; a
 * no-op while the cache is off. */
void t117_dcache_clean(const void *start, const void *end);

/* USB log port (after fpdoom ums9117/usbio.c): the bulk-IN endpoint 5 of the
 * USB link the boot ROM set up for the download, as a mos_usblog_port. Never
 * waits. t117_usb_poll answers the PC's control requests (port opened, port
 * settings) and must be called often. */
struct mos_usblog_port;
const struct mos_usblog_port *t117_usb_log_port(void);
void t117_usb_poll(void);
u32 t117_usb_events(void);   /* control requests answered so far */

/* microSD on SDIO0 (after fpdoom ums9117/sdio.c): power, pins, card
 * identification, 4-bit bus at 25 MHz. t117_sd_init returns 0 when a card
 * answered (then t117_sd_dev reads and writes its 512-byte blocks), or a
 * negative step number where it stopped; t117_sd_state says it in words. */
struct mos_blockdev;
int t117_sd_init(void);
const struct mos_blockdev *t117_sd_dev(void);
const char *t117_sd_state(void);
u32 t117_sd_errors(void);

/* Exception vectors, interrupts and the tick (t117_irq.c). _install first of
 * all in kmain: until then a CPU fault goes nowhere. */
void t117_vectors_install(void);
typedef struct {
    u32 kind;           /* 1 undefined, 2 stray, 3 code fetch, 4 data access, 7 FIQ */
    u32 pc, cpsr;
    u32 status;         /* DFSR, or IFSR for 3 */
    u32 address;        /* the address that failed */
    const u32 *regs;    /* r0-r12, sp, lr */
} t117_fault_info;
/* fn reports a fault (screen, log) and may stay in there; afterwards the CPU
 * sleeps for good. */
void t117_on_fault(void (*fn)(const t117_fault_info *));
/* Reads a register that may not answer (a block without its clock aborts the
 * CPU). 0 and the value, or -1. */
int t117_probe_read(u32 addr, u32 *value);

/* The tick: the UMS9117's own timer interrupting every 2 ms for sound, or
 * every 10 ms to wake an idle main loop. It runs, and interrupts are enabled,
 * only while someone uses it. 0 when interrupts really arrive; -1 the timer
 * does not answer, -2 no interrupt came (then it is off again). */
#define T117_TICK_AUDIO 1u
#define T117_TICK_IDLE 2u
int t117_tick_use(u32 user, int on, void (*audio_tick)(void));
u32 t117_ticks(void);
u32 t117_stray_irqs(void);
/* Sleeps until the next interrupt; returns at once while no tick runs. */
void t117_idle(void);

/* Speaker (t117_audio.c, mos_spk.h): plays what the mixer has. _init only
 * looks for the PMIC and tells the mixer there is an output. _poll, called
 * often from the main loop, opens the amplifier when a sound starts (about
 * 80 ms, without waiting inside a call), keeps samples ahead of the
 * interrupt, and closes the amplifier after a few quiet seconds. */
enum {
    T117_AUDIO_BUSY = -1,       /* the sound blocks belong to something else */
    T117_AUDIO_NO_BLOCK = -2,   /* they do not answer */
    T117_AUDIO_FIFO = -3,       /* the FIFO did not empty */
    T117_AUDIO_CODEC = -4,      /* the SC2720 refused */
    T117_AUDIO_NO_TICK = -5     /* no interrupts to feed it */
};
typedef struct {
    int on;
    int error;
    u32 starts;
    u32 underruns;              /* ticks that found the FIFO empty */
    u32 fifo_bad;
    u32 missed;                 /* samples the mixer delivered too late */
    u32 ahead_ms;               /* mixed ahead of the speaker */
} t117_audio_state;
int t117_audio_init(void);
void t117_audio_poll(void);
/* 1 while such a start is in progress: do not sleep, call again soon. */
int t117_audio_starting(void);
void t117_audio_info(t117_audio_state *s);

/* System timer, 1 ms per step. */
u32 t117_millis(void);
void t117_wait_ms(u32 ms);

/* Pins (from the phone's own pinmap when one was built in) and the SPI1 link
 * to the panel, ready for the ID read, and the keypad controller. Call before
 * the LCD and keypad init. */
void t117_board_init(void);

/* Backlight: set up, then on at percent (0..100). After the LCD init. */
void t117_backlight_on(u32 percent);
void t117_brightness(u32 percent);

/* Bus for mos_lcd_init_seq: SPI1, GC9305 at 48 MHz. */
const mos_lcd_bus *t117_lcd_bus(void);

/* LCD controller (LCDC) DMA refresh after fpdoom: the whole 240x320 frame
 * goes from RAM to the panel without the CPU. t117_lcdc_init after the
 * panel init; 0 when one test frame finished, -1 otherwise (stay on the byte
 * path). t117_lcd_refresh matches ta1272_lcd_refresh_fn: it waits for the
 * previous frame, starts this one and returns; -1 on any timeout. */
int t117_lcdc_init(void);
int t117_lcd_refresh(const mos_fb *fb);

/* The SC2720 PMIC's registers over the ADI (offset r at 0x40608000 + r), for
 * the battery driver in mos_pmic.h. */
const mos_pmic_bus *t117_pmic_bus(void);

/* Power (red) key through the PMIC's EIC, set up as fpdoom does. _init
 * returns 0 when the PMIC answered; t117_power_key: 1 pressed, 0 released,
 * -1 not available. */
int t117_power_key_init(void);
int t117_power_key(void);

/* Keypad: the chip's scanning controller, reported as a key matrix for
 * mos_kpd (debounce and repeat stay there). */
const mos_kpd_backend *t117_kpd_backend(void);

/* The pinmap built in by tools/mkpinmap.py (build/t117_pinmap.c): address /
 * value pairs, t117_pinmap_words 0 when none was given. */
extern const u32 t117_pinmap[];
extern const u32 t117_pinmap_words;

#endif
