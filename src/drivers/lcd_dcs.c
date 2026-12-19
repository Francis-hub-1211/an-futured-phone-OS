#include "mos_lcd.h"

#include "mos_string.h"

/* Timings from the MIPI DCS controllers' datasheets (SLPOUT needs 120 ms before
 * the next SLPIN and 5 ms before other commands; HW reset needs 120 ms). The
 * longer value is used everywhere: the cost is a one-off at boot. */
#define LCD_RESET_MS 120u
#define LCD_SLEEP_MS 120u

static int bus_cmd(mos_lcd *lcd, u8 c)
{
    if (lcd->bus.cmd(lcd->bus.ctx, c) != 0) {
        lcd->bus_errors++;
        return MOS_LCD_ERR_BUS;
    }
    return MOS_LCD_OK;
}

static int bus_data(mos_lcd *lcd, const u8 *p, u32 n)
{
    if (n == 0) {
        return MOS_LCD_OK;
    }
    if (lcd->bus.data(lcd->bus.ctx, p, n) != 0) {
        lcd->bus_errors++;
        return MOS_LCD_ERR_BUS;
    }
    return MOS_LCD_OK;
}

static int send(mos_lcd *lcd, u8 c, const u8 *p, u32 n)
{
    int rc = bus_cmd(lcd, c);
    if (rc == MOS_LCD_OK) {
        rc = bus_data(lcd, p, n);
    }
    return rc;
}

static void delay(mos_lcd *lcd, u32 ms)
{
    if (lcd->bus.delay_ms != MOS_NULL) {
        lcd->bus.delay_ms(lcd->bus.ctx, ms);
    }
}

int mos_lcd_read_id(mos_lcd *lcd, u32 *id)
{
    if (lcd == MOS_NULL || id == MOS_NULL || lcd->bus.read == MOS_NULL) {
        return MOS_LCD_ERR_ARG;
    }
    u8 b[4];
    mos_memset(b, 0, sizeof(b));
    if (lcd->bus.read(lcd->bus.ctx, MOS_DCS_RDDID, b, 4) != 0) {
        lcd->bus_errors++;
        return MOS_LCD_ERR_BUS;
    }
    /* Byte 0 is the dummy read cycle; the ID is bytes 1..3. */
    *id = ((u32)b[1] << 16) | ((u32)b[2] << 8) | b[3];
    return MOS_LCD_OK;
}

int mos_lcd_exec(mos_lcd *lcd, const u8 *seq)
{
    if (lcd == MOS_NULL || seq == MOS_NULL) {
        return MOS_LCD_ERR_ARG;
    }
    for (u32 guard = 0; guard < 4096u; guard++) {
        const u32 a = *seq++;
        if (a == 0) {
            return MOS_LCD_OK;
        }
        const u32 len = a & 0x1fu;
        const u32 kind = a >> 5;
        int rc = MOS_LCD_OK;
        if (kind == 4) {                    /* command, then len data bytes */
            rc = bus_cmd(lcd, *seq++);
            if (rc == MOS_LCD_OK && len != 0) {
                rc = lcd->bus.data(lcd->bus.ctx, seq, len) == 0 ? MOS_LCD_OK : MOS_LCD_ERR_BUS;
            }
            seq += len;
        } else if (kind == 0) {             /* data only */
            rc = lcd->bus.data(lcd->bus.ctx, seq, len) == 0 ? MOS_LCD_OK : MOS_LCD_ERR_BUS;
            seq += len;
        } else if (kind == 2) {             /* delay */
            delay(lcd, len << 8 | *seq++);
        } else {
            return MOS_LCD_ERR_ARG;
        }
        if (rc != MOS_LCD_OK) {
            lcd->bus_errors++;
            return rc;
        }
    }
    return MOS_LCD_ERR_ARG;                 /* no END marker */
}

int mos_lcd_init(mos_lcd *lcd, const mos_lcd_bus *bus, int width, int height, u8 madctl)
{
    return mos_lcd_init_seq(lcd, bus, width, height, madctl, MOS_NULL, 0);
}

int mos_lcd_init_seq(mos_lcd *lcd, const mos_lcd_bus *bus, int width, int height, u8 madctl,
                     const u8 *vendor, u32 want_id)
{
    if (lcd == MOS_NULL || bus == MOS_NULL || bus->cmd == MOS_NULL || bus->data == MOS_NULL ||
        width < 1 || width > 320 || height < 1 || height > 320) {
        return MOS_LCD_ERR_ARG;
    }
    mos_memset(lcd, 0, sizeof(*lcd));
    lcd->bus = *bus;
    lcd->width = width;
    lcd->height = height;
    lcd->madctl = madctl;

    if (lcd->bus.reset != MOS_NULL) {
        if (lcd->bus.reset(lcd->bus.ctx) != 0) {
            lcd->bus_errors++;
            return MOS_LCD_ERR_BUS;
        }
        delay(lcd, LCD_RESET_MS);
    }

    if (lcd->bus.read != MOS_NULL) {
        u32 id = 0;
        const int rc = mos_lcd_read_id(lcd, &id);
        if (rc != MOS_LCD_OK) {
            return rc;
        }
        if (id == 0 || id == 0xFFFFFFu) {
            return MOS_LCD_ERR_NO_PANEL; /* floating or shorted bus */
        }
        lcd->id = id;
    }
    if (want_id != 0 && lcd->id != want_id) {
        return MOS_LCD_ERR_NO_PANEL;        /* not the panel the sequence is for */
    }

    int rc;
    if (vendor != MOS_NULL) {
        u8 win[4];
        if ((rc = mos_lcd_exec(lcd, vendor)) != MOS_LCD_OK ||
            (rc = send(lcd, MOS_DCS_MADCTL, &lcd->madctl, 1)) != MOS_LCD_OK) {
            return rc;
        }
        win[0] = 0;
        win[1] = 0;
        win[2] = (u8)((width - 1) >> 8);
        win[3] = (u8)(width - 1);
        if ((rc = send(lcd, MOS_DCS_CASET, win, 4)) != MOS_LCD_OK) {
            return rc;
        }
        win[2] = (u8)((height - 1) >> 8);
        win[3] = (u8)(height - 1);
        if ((rc = send(lcd, MOS_DCS_RASET, win, 4)) != MOS_LCD_OK) {
            return rc;
        }
        lcd->ready = 1;
        return MOS_LCD_OK;
    }

    rc = bus_cmd(lcd, MOS_DCS_SLPOUT);
    if (rc != MOS_LCD_OK) {
        return rc;
    }
    delay(lcd, LCD_SLEEP_MS);
    const u8 pixfmt = MOS_DCS_PIXFMT_16;
    if ((rc = send(lcd, MOS_DCS_COLMOD, &pixfmt, 1)) != MOS_LCD_OK ||
        (rc = send(lcd, MOS_DCS_MADCTL, &lcd->madctl, 1)) != MOS_LCD_OK ||
        (rc = bus_cmd(lcd, MOS_DCS_NORON)) != MOS_LCD_OK ||
        (rc = bus_cmd(lcd, MOS_DCS_DISPON)) != MOS_LCD_OK) {
        return rc;
    }
    lcd->ready = 1;
    return MOS_LCD_OK;
}

static int set_window(mos_lcd *lcd, int x0, int y0, int x1, int y1)
{
    u8 p[4];
    p[0] = (u8)(x0 >> 8);
    p[1] = (u8)x0;
    p[2] = (u8)(x1 >> 8);
    p[3] = (u8)x1;
    int rc = send(lcd, MOS_DCS_CASET, p, 4);
    if (rc != MOS_LCD_OK) {
        return rc;
    }
    p[0] = (u8)(y0 >> 8);
    p[1] = (u8)y0;
    p[2] = (u8)(y1 >> 8);
    p[3] = (u8)y1;
    return send(lcd, MOS_DCS_RASET, p, 4);
}

int mos_lcd_flush(mos_lcd *lcd, const mos_fb *fb, int x, int y, int w, int h)
{
    if (lcd == MOS_NULL || fb == MOS_NULL || fb->pixels == MOS_NULL) {
        return MOS_LCD_ERR_ARG;
    }
    if (!lcd->ready || lcd->asleep) {
        return MOS_LCD_ERR_NOT_READY;
    }
    /* Clip to the framebuffer and to the panel. */
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w;
    int y1 = y + h;
    const int max_w = fb->width < lcd->width ? fb->width : lcd->width;
    const int max_h = fb->height < lcd->height ? fb->height : lcd->height;
    if (x1 > max_w) {
        x1 = max_w;
    }
    if (y1 > max_h) {
        y1 = max_h;
    }
    if (x0 >= x1 || y0 >= y1) {
        return MOS_LCD_OK; /* nothing visible */
    }

    int rc = set_window(lcd, x0, y0, x1 - 1, y1 - 1);
    if (rc == MOS_LCD_OK) {
        rc = bus_cmd(lcd, MOS_DCS_RAMWR);
    }
    for (int row = y0; rc == MOS_LCD_OK && row < y1; row++) {
        const u16 *src = fb->pixels + row * fb->width + x0;
        const int n = x1 - x0;
        for (int i = 0; i < n; i++) {
            lcd->line[2 * i] = (u8)(src[i] >> 8); /* panel wants big-endian */
            lcd->line[2 * i + 1] = (u8)src[i];
        }
        rc = bus_data(lcd, lcd->line, (u32)(2 * n));
    }
    if (rc == MOS_LCD_OK) {
        lcd->frames++;
    }
    return rc;
}

int mos_lcd_sleep(mos_lcd *lcd, int sleep)
{
    if (lcd == MOS_NULL || !lcd->ready) {
        return MOS_LCD_ERR_NOT_READY;
    }
    const int rc = bus_cmd(lcd, sleep ? MOS_DCS_SLPIN : MOS_DCS_SLPOUT);
    if (rc != MOS_LCD_OK) {
        return rc;
    }
    delay(lcd, LCD_SLEEP_MS);
    lcd->asleep = sleep != 0;
    return MOS_LCD_OK;
}

int mos_lcd_changed_rect(const u16 *now, const u16 *before, int w, int h, int *x, int *y,
                         int *rw, int *rh)
{
    int top = -1;
    int bottom = -1;
    int left = w;
    int right = -1;
    if (now == MOS_NULL || before == MOS_NULL || w <= 0 || h <= 0) {
        return 0;
    }
    for (int row = 0; row < h; row++) {
        const u16 *a = now + row * w;
        const u16 *b = before + row * w;
        if (mos_memcmp(a, b, (u32)w * 2u) == 0) {
            continue;
        }
        if (top < 0) {
            top = row;
        }
        bottom = row;
        int c = 0;
        while (c < left && a[c] == b[c]) {
            c++;
        }
        if (c < left) {
            left = c;
        }
        c = w - 1;
        while (c > right && a[c] == b[c]) {
            c--;
        }
        if (c > right) {
            right = c;
        }
    }
    if (top < 0) {
        return 0;
    }
    *x = left;
    *y = top;
    *rw = right - left + 1;
    *rh = bottom - top + 1;
    return 1;
}

u32 mos_lcd_send_us(int path, int w, int h, int panel_w, int panel_h)
{
    /* 32-bit math only (no 64-bit division on the ARM payload); panels up to
     * 1024x1024 fit. */
    if (w <= 0 || h <= 0 || panel_w <= 0 || panel_h <= 0 || panel_w > 1024 || panel_h > 1024) {
        return 0;
    }
    if (w > panel_w) {
        w = panel_w;
    }
    if (h > panel_h) {
        h = panel_h;
    }
    if (path == MOS_LCD_PATH_DMA) {
        const u32 bits = (u32)panel_w * (u32)panel_h * MOS_LCD_DMA_BITS_PER_PX;
        return (bits + MOS_LCD_SPI_MHZ - 1u) / MOS_LCD_SPI_MHZ + MOS_LCD_DMA_START_US;
    }
    /* CASET + 4, RASET + 4, RAMWR, then the pixels. */
    const u32 bytes = 11u + (u32)w * (u32)h * 2u;
    return bytes * (MOS_LCD_BYTE_NS / 1000u) + (bytes * (MOS_LCD_BYTE_NS % 1000u) + 999u) / 1000u;
}
