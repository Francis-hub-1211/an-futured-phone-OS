/* Francis's OS - UMS9117 (T117) chip support for the TA-1272 payload
 * (src/platform/arm/t117_hw.c, after fpdoom, public domain). ARM build only. */
#ifndef MOS_T117_H
#define MOS_T117_H

#include "mos_kpd.h"
#include "mos_lcd.h"
#include "mos_types.h"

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

/* Keypad: the chip's scanning controller, reported as a key matrix for
 * mos_kpd (debounce and repeat stay there). */
const mos_kpd_backend *t117_kpd_backend(void);

/* The pinmap built in by tools/mkpinmap.py (build/t117_pinmap.c): address /
 * value pairs, t117_pinmap_words 0 when none was given. */
extern const u32 t117_pinmap[];
extern const u32 t117_pinmap_words;

#endif
