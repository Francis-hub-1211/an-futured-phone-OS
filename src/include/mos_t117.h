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

/* CPU idle between passes of the main loop (power saving), opt-in from
 * Diagnostics. Uses only architecture-defined parts of the Cortex-A7: the
 * GIC found through CP15 CBAR (distributor at +0x1000, CPU interface at
 * +0x2000, Cortex-A7 MPCore TRM) and the Generic Timer's own interrupts
 * (PPI 29 secure / 30 non-secure physical timer). Interrupts stay masked in
 * the CPU: no handler is needed, the pending timer only wakes WFI.
 * t117_idle_init checks every step and returns 0 when idle can be used, or a
 * negative step: -1 no CBAR, -2 no ARM GIC there, -3 Generic Timer not
 * running, -4 the timer interrupt never reached the GIC as pending.
 * t117_idle sleeps until the timer fires after ms (or sooner on any other
 * enabled interrupt). */
int t117_idle_init(void);
void t117_idle(u32 ms);
u32 t117_idle_info(u32 *periphbase, u32 *timer_khz);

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
