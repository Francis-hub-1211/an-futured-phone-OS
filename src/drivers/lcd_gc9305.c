/* Francis's OS - GlaxyCore GC9305 init sequence for Nokia 4G feature phones.
 *
 * Source: fpdoom by Ilya Kurdyukov, ums9117/lcd_config.h, cmd9305_nokia_init
 * (https://github.com/ilyakurdyukov/fpdoom, released into the public domain
 * under the Unlicense). Only the macro names are changed to this OS's
 * (mos_lcd.h MOS_LCD_SEQ_*); the bytes are fpdoom's.
 *
 * Evidence for the TA-1272 (Nokia 215 4G):
 *   - fpdoom lists this table for the Nokia 225 4G (TA-1276): same UMS9117
 *     chip, 240x320 GC9305 panel, MADCTL 0x48, SPI at 48 MHz, "--spi_mode 1".
 *   - The TA-1272's own firmware has one LCD entry, id 0x009305 (fphelper_t117
 *     on the user's KernelImg, 2026-12-18).
 * So: STRONGLY_SUPPORTED for this phone, not DEVICE VERIFIED. The driver sends
 * it only to a panel that answers id 0x009305 (mos_lcd_init_seq want_id).
 * The "SPI 2DATA" line fpdoom adds for its 2-data-line mode is left out: this
 * OS drives the panel in 1-line mode.
 */
#include "mos_lcd.h"

const u8 mos_lcd_gc9305_seq[] = {
    MOS_LCD_SEQ_CMD(0xfe, 0), // Inter Register Enable 1
    MOS_LCD_SEQ_CMD(0xef, 0), // Inter Register Enable 2
    MOS_LCD_SEQ_CMD(0x35, 1), 0x00,
    MOS_LCD_SEQ_CMD(0x3a, 1), 0x05, // Pixel Format Set
    MOS_LCD_SEQ_CMD(0x20, 0),
    MOS_LCD_SEQ_CMD(0x38, 0),
    MOS_LCD_SEQ_CMD(0x13, 0),
    MOS_LCD_SEQ_CMD(0xa4, 2), 0x44,0x44,
    MOS_LCD_SEQ_CMD(0xa5, 2), 0x42,0x42,
    MOS_LCD_SEQ_CMD(0xa6, 2), 0x2a,0x2a,
    MOS_LCD_SEQ_CMD(0xa7, 2), 0x2b,0x2b,
    MOS_LCD_SEQ_CMD(0xa8, 2), 0x18,0x18,
    MOS_LCD_SEQ_CMD(0xa9, 2), 0x2a,0x2a,
    MOS_LCD_SEQ_CMD(0xaa, 2), 0x88,0x88,
    MOS_LCD_SEQ_CMD(0xac, 1), 0x00,
    MOS_LCD_SEQ_CMD(0xaf, 1), 0x55,
    MOS_LCD_SEQ_CMD(0xe1, 2), 0x10,0x26,
    MOS_LCD_SEQ_CMD(0xe3, 2), 0x01,0x10,
    MOS_LCD_SEQ_CMD(0xe8, 2), 0x11,0x77, // Frame Rate
    MOS_LCD_SEQ_CMD(0xe0, 1), 0x0f,
    MOS_LCD_SEQ_CMD(0xe4, 1), 0x00,
    MOS_LCD_SEQ_CMD(0xe5, 1), 0x00,
    MOS_LCD_SEQ_CMD(0xe6, 1), 0x00,
    MOS_LCD_SEQ_CMD(0xe7, 2), 0x00,0x00,
    MOS_LCD_SEQ_CMD(0xea, 7), 0x51,0x95,0x00,0x00,0x00,0x00,0x00,
    MOS_LCD_SEQ_CMD(0xeb, 1), 0x30,
    MOS_LCD_SEQ_CMD(0xec, 3), 0x33,0x22,0x88,
    MOS_LCD_SEQ_CMD(0xed, 2), 0x18,0x08,
    MOS_LCD_SEQ_CMD(0xee, 1), 0x00,
    MOS_LCD_SEQ_CMD(0xa0, 1), 0x00,
    MOS_LCD_SEQ_CMD(0xa1, 1), 0x00,
    MOS_LCD_SEQ_CMD(0xa2, 1), 0x00,
    MOS_LCD_SEQ_CMD(0xa3, 1), 0x00,
    MOS_LCD_SEQ_CMD(0xab, 2), 0x00,0x00,
    MOS_LCD_SEQ_CMD(0xad, 1), 0x33,
    MOS_LCD_SEQ_CMD(0xae, 1), 0x2b,
    MOS_LCD_SEQ_CMD(0xde, 1), 0x00,
    MOS_LCD_SEQ_CMD(0xff, 1), 0x61,
    MOS_LCD_SEQ_CMD(0xdf, 1), 0x08,
    MOS_LCD_SEQ_CMD(0xb6, 3), 0x00,0x80,0x27,
    MOS_LCD_SEQ_CMD(0xf0, 6), 0x02,0x02,0x00,0x03,0x07,0x0e,
    MOS_LCD_SEQ_CMD(0xf1, 6), 0x01,0x01,0x00,0x18,0x2e,0x13,
    MOS_LCD_SEQ_CMD(0xf2, 6), 0x0f,0x09,0x2b,0x05,0x05,0x3b,
    MOS_LCD_SEQ_CMD(0xf3, 6), 0x14,0x0d,0x55,0x04,0x02,0x65,
    MOS_LCD_SEQ_CMD(0xf4, 6), 0x0d,0x15,0x14,0x11,0x16,0x0f,
    MOS_LCD_SEQ_CMD(0xf5, 6), 0x02,0x0f,0x0c,0x33,0x36,0x0f,
    MOS_LCD_SEQ_CMD(0xfd, 1), 0x00,
    MOS_LCD_SEQ_CMD(0x2a, 4), 0x00,0x00,0x00,0xef,
    MOS_LCD_SEQ_CMD(0x2b, 4), 0x00,0x00,0x01,0x3f,
    MOS_LCD_SEQ_CMD(0x44, 2), 0x00,0x40,
    MOS_LCD_SEQ_CMD(0x11, 0), // Sleep Out Mode
    MOS_LCD_SEQ_DELAY(120),
    MOS_LCD_SEQ_CMD(0x29, 0), // Display ON
    MOS_LCD_SEQ_END
};
