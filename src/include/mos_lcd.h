/* Francis's OS - LCD panel driver for MIPI-DCS SPI controllers (GC9305 family).
 *
 * Split in two, so the logic can be tested without the phone:
 *
 *   bus     how bytes reach the panel: command byte (D/C low), data bytes
 *           (D/C high), optional read, reset and delay. On the TA-1272 this is
 *           an SPI controller whose register layout is still UNKNOWN, so the
 *           phone has no bus backend yet. Tests use a mock panel.
 *   driver  the panel protocol on top: init, read ID, sleep, window + memory
 *           write of RGB565 pixels from a mos_fb.
 *
 * Only standard MIPI DCS commands are sent (see the MOS_DCS_* list): the GC9305
 * family is a DCS-style controller (INFERRED from its 240x320 siblings GC9306 /
 * GC9307). The vendor tuning sequence (gamma, power) that the stock driver
 * sends is UNKNOWN and is not guessed; a panel that needs it may still show a
 * wrong-looking picture after mos_lcd_init until that sequence is recovered.
 */
#ifndef MOS_LCD_H
#define MOS_LCD_H

#include "mos_fb.h"
#include "mos_types.h"

/* MIPI DCS command set (public standard, same codes on GC930x/ST7789/ILI9341). */
#define MOS_DCS_NOP 0x00
#define MOS_DCS_SWRESET 0x01
#define MOS_DCS_RDDID 0x04  /* read display ID: dummy byte + 3 ID bytes */
#define MOS_DCS_SLPIN 0x10
#define MOS_DCS_SLPOUT 0x11
#define MOS_DCS_NORON 0x13
#define MOS_DCS_DISPOFF 0x28
#define MOS_DCS_DISPON 0x29
#define MOS_DCS_CASET 0x2A
#define MOS_DCS_RASET 0x2B
#define MOS_DCS_RAMWR 0x2C
#define MOS_DCS_MADCTL 0x36
#define MOS_DCS_COLMOD 0x3A
#define MOS_DCS_PIXFMT_16 0x05 /* COLMOD value: 16 bit/pixel, RGB565 */

enum {
    MOS_LCD_OK = 0,
    MOS_LCD_ERR_ARG = -1,
    MOS_LCD_ERR_BUS = -2,     /* a bus call failed */
    MOS_LCD_ERR_NO_PANEL = -3,/* ID read back as all 0x00 or all 0xFF */
    MOS_LCD_ERR_NOT_READY = -4
};

typedef struct {
    /* All return 0 on success. `read` and `reset` may be NULL. */
    int (*cmd)(void *ctx, u8 command);
    int (*data)(void *ctx, const u8 *bytes, u32 len);
    int (*read)(void *ctx, u8 command, u8 *out, u32 len);
    int (*reset)(void *ctx);
    void (*delay_ms)(void *ctx, u32 ms);
    void *ctx;
} mos_lcd_bus;

typedef struct {
    mos_lcd_bus bus;
    int width;
    int height;
    u8 madctl;      /* memory access control value sent at init */
    u32 id;         /* 24-bit display ID, 0 when not read */
    int ready;      /* init completed */
    int asleep;
    u32 frames;     /* flushes completed */
    u32 bus_errors;
    u8 line[2 * 320]; /* one converted row, big-endian RGB565 */
} mos_lcd;

/* Hardware reset (if the bus has one), SLPOUT + 120 ms, COLMOD 16 bit,
 * MADCTL, NORON, DISPON. Reads the ID when the bus can read and refuses a
 * panel that answers all 0x00/0xFF (nothing on the bus). width/height must be
 * 1..320. */
int mos_lcd_init(mos_lcd *lcd, const mos_lcd_bus *bus, int width, int height, u8 madctl);

/* RDDID: the three ID bytes as 0xAABBCC. Needs a bus with `read`. */
int mos_lcd_read_id(mos_lcd *lcd, u32 *id);

/* Sends the rectangle (x, y, w, h) of fb, clipped to both the fb and the
 * panel: CASET, RASET, RAMWR, then rows as big-endian RGB565. */
int mos_lcd_flush(mos_lcd *lcd, const mos_fb *fb, int x, int y, int w, int h);

/* SLPIN / SLPOUT (+120 ms). */
int mos_lcd_sleep(mos_lcd *lcd, int sleep);

#endif /* MOS_LCD_H */
