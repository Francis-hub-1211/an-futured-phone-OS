/* Francis's OS - TA-1272 board drivers: glue between the board table, the
 * generic LCD / keypad drivers and whatever bus backend the platform has.
 *
 *   platform  attaches a bus backend (SPI for the panel, matrix reader for the
 *             keypad) BEFORE mos_hw_init(&mos_board_ta1272). On the phone there
 *             is none yet: the SPI and KPD controller register layouts are
 *             UNKNOWN, so both devices end INITIALIZATION_FAILED / NO_CHANNEL,
 *             which is what the HDCM should say about them today.
 *   board     mos_board_ta1272 binds MOS_DEV_LCD and MOS_DEV_KEYPAD to the
 *             init functions below.
 *   runtime   the platform's panel_present / key_poll hooks call
 *             ta1272_lcd_present / ta1272_key_poll.
 */
#ifndef MOS_TA1272_H
#define MOS_TA1272_H

#include "mos_fb.h"
#include "mos_kpd.h"
#include "mos_lcd.h"

#define TA1272_PANEL_W 240
#define TA1272_PANEL_H 320
/* MADCTL sent after the GC9305 vendor sequence: 0x48 (MX | BGR), the value
 * fpdoom uses for the GC9305 on the Nokia 225 4G (TA-1276), a UMS9117 sibling
 * with the same panel. STRONGLY_SUPPORTED for the TA-1272; a mirrored or
 * swapped-colour picture on the device would mean it differs. */
#define TA1272_PANEL_MADCTL 0x48
/* Debounce: 3 equal scans. Repeat: 500 ms, then every 120 ms (OS choice). */
#define TA1272_KPD_DEBOUNCE 3
#define TA1272_KPD_REPEAT_DELAY 500u
#define TA1272_KPD_REPEAT_RATE 120u

/* NULL detaches. Keeps a copy of the struct. */
void ta1272_attach_lcd_bus(const mos_lcd_bus *bus);
void ta1272_attach_kpd_backend(const mos_kpd_backend *backend);

/* Board-table init hooks: 0 on success, else a MOS_HW_WHY_* reason. */
int ta1272_lcd_hw_init(void);
int ta1272_kpd_hw_init(void);

/* Runtime: full-frame flush when the panel is ready (no-op otherwise), and the
 * next key press/repeat from the matrix (MOS_KEY_NONE when none). */
int ta1272_lcd_present(const mos_fb *fb);
int ta1272_key_poll(u32 now_ms);

/* The TA-1272 keymap as a driver layout (from ta1272_hw_extracted.h). */
const mos_kpd_layout *ta1272_kpd_layout(void);

/* For diagnostics and tests. */
mos_lcd *ta1272_lcd(void);
mos_kpd *ta1272_kpd(void);

#endif /* MOS_TA1272_H */
