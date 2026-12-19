/* Francis's OS - end-to-end driver simulation (host diagnostic).
 *
 *   SIMULATED, not DEVICE VERIFIED.
 *
 * This drives the WHOLE real driver stack with mock bus backends, on the host,
 * so the path the phone will take is exercised without the phone:
 *
 *   shell frame  -> ta1272_lcd_present -> mos_lcd_flush -> (mock SPI bus)
 *                -> a 240x320 GRAM     -> this file writes it out as a PPM
 *   key script   -> (mock matrix)      -> mos_kpd_scan  -> ta1272_key_poll
 *                -> mos_shell_handle
 *
 * The mock panel answers RDDID with a GC9305-like id and models CASET / RASET /
 * RAMWR into GRAM exactly as a DCS controller would at MADCTL 0x00 (top-left,
 * RGB). It proves the driver protocol and the OS integration are correct; it
 * proves NOTHING about the real panel's register layout or vendor init
 * sequence, which are still UNKNOWN (docs/hardware/TA1272_DRIVER_RESEARCH.md).
 *
 * The real board attaches no bus backend, so on the phone LCD and KEYPAD stay
 * INITIALIZATION_FAILED / NO_CHANNEL. Here we attach mocks and then run the
 * ordinary board bring-up (mos_hw_init), so both devices reach AVAILABLE and
 * the capability layer reports a working display and keypad.
 *
 *   usage: driver_sim --image games.img [--keys down,ok,...] --ppm out.ppm
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mos_board.h"
#include "mos_cap.h"
#include "mos_fb.h"
#include "mos_hw.h"
#include "mos_image.h"
#include "mos_kpd.h"
#include "mos_platform.h"
#include "mos_shell.h"
#include "mos_ta1272.h"

#define PANEL_W 240
#define PANEL_H 320

/* -------------------------------------------------------- host platform -- */

static u32 g_millis;
static void sim_uart(const char *data, unsigned len) { fwrite(data, 1, len, stderr); }
static void sim_present(const u16 *p, int w, int h) { (void)p; (void)w; (void)h; }
static int sim_key(void) { return MOS_KEY_NONE; }
static u32 sim_millis(void) { return g_millis; }
static void sim_halt(void) {}
static int sim_sread(u8 *d, int c) { (void)d; (void)c; return 0; }
static int sim_swrite(const u8 *s, int n) { (void)s; (void)n; return 0; }
static const mos_platform sim_platform = {sim_uart,  sim_present, sim_key,   sim_millis,
                                          sim_halt,  sim_sread,   sim_swrite, MOS_NULL,
                                          MOS_NULL, MOS_NULL};
const mos_platform *mos_plat = &sim_platform;

/* ----------------------------------------------------- mock GC9305 panel -- */

typedef struct {
    u16 gram[PANEL_W * PANEL_H];
    /* Address window from CASET/RASET and the write cursor for RAMWR. */
    int xs, xe, ys, ye;
    int cx, cy;
    u8 cmd;          /* command whose parameters are arriving */
    u8 params[4];
    int nparams;
    int writing;     /* inside a RAMWR stream */
    u8 hi;           /* first byte of a pixel seen, waiting for the low byte */
    int have_hi;
    int asleep;
    u32 ramwr_pixels;
    u32 commands;
} mock_panel;

static mock_panel g_panel;

static int panel_reset(void *ctx)
{
    mock_panel *p = ctx;
    memset(p->gram, 0, sizeof(p->gram));
    p->asleep = 1;
    p->writing = 0;
    p->have_hi = 0;
    return 0;
}

static void begin_window(mock_panel *p)
{
    p->cx = p->xs;
    p->cy = p->ys;
    p->have_hi = 0;
}

static int panel_cmd(void *ctx, u8 command)
{
    mock_panel *p = ctx;
    p->commands++;
    p->cmd = command;
    p->nparams = 0;
    p->writing = (command == MOS_DCS_RAMWR);
    switch (command) {
    case MOS_DCS_SLPOUT: p->asleep = 0; break;
    case MOS_DCS_SLPIN:  p->asleep = 1; break;
    case MOS_DCS_RAMWR:  begin_window(p); break;
    default: break;
    }
    return 0;
}

static int panel_data(void *ctx, const u8 *bytes, u32 len)
{
    mock_panel *p = ctx;
    if (p->writing) {
        for (u32 i = 0; i < len; i++) {
            if (!p->have_hi) {
                p->hi = bytes[i];
                p->have_hi = 1;
                continue;
            }
            const u16 px = (u16)((p->hi << 8) | bytes[i]); /* big-endian on the wire */
            p->have_hi = 0;
            if (p->cx >= 0 && p->cx < PANEL_W && p->cy >= 0 && p->cy < PANEL_H) {
                p->gram[p->cy * PANEL_W + p->cx] = px;
            }
            p->ramwr_pixels++;
            if (++p->cx > p->xe) {        /* wrap at the right edge of the window */
                p->cx = p->xs;
                p->cy++;
            }
        }
        return 0;
    }
    /* Window registers: 2 big-endian 16-bit values each. */
    for (u32 i = 0; i < len && p->nparams < 4; i++) {
        p->params[p->nparams++] = bytes[i];
    }
    if (p->nparams == 4) {
        const int a = (p->params[0] << 8) | p->params[1];
        const int b = (p->params[2] << 8) | p->params[3];
        if (p->cmd == MOS_DCS_CASET) {
            p->xs = a;
            p->xe = b;
        } else if (p->cmd == MOS_DCS_RASET) {
            p->ys = a;
            p->ye = b;
        }
    }
    return 0;
}

static int panel_read(void *ctx, u8 command, u8 *out, u32 len)
{
    (void)ctx;
    if (command == MOS_DCS_RDDID && len >= 4) {
        out[0] = 0x00;   /* dummy clock */
        out[1] = 0x00;   /* GC9305 reports 0x00 93 05 on the real part */
        out[2] = 0x93;
        out[3] = 0x05;
        return 0;
    }
    return -1;
}

static void panel_delay(void *ctx, u32 ms)
{
    (void)ctx;
    (void)ms; /* no real waiting on the host */
}

static const mos_lcd_bus k_panel_bus = {
    panel_cmd, panel_data, panel_read, panel_reset, panel_delay, &g_panel,
};

/* ------------------------------------------------------ mock key matrix -- */

/* The backend reports the matrix state; this holds which cell is down now. */
static int g_press_row = -1;
static int g_press_col = -1;

static int matrix_read(void *ctx, u8 *rows, int count)
{
    (void)ctx;
    for (int r = 0; r < count; r++) {
        rows[r] = 0;
    }
    if (g_press_row >= 0 && g_press_row < count) {
        rows[g_press_row] = (u8)(1u << g_press_col);
    }
    return 0;
}

static const mos_kpd_backend k_matrix = {matrix_read, NULL};

/* Find the matrix cell whose keymap code maps to this OS key. */
static int cell_for_key(int key, int *row, int *col)
{
    const mos_kpd_layout *L = ta1272_kpd_layout();
    for (int r = 0; r < L->rows; r++) {
        for (int c = 0; c < L->cols; c++) {
            const u16 code = L->codes[r * L->stride + c];
            if (code != MOS_KPD_NO_KEY && mos_kpd_unisoc_to_mos(code) == key) {
                *row = r;
                *col = c;
                return 1;
            }
        }
    }
    return 0;
}

/* Press and release one key through the matrix, letting the debouncer settle,
 * and return the OS key the driver reports (or MOS_KEY_NONE). */
static int tap_through_matrix(u32 *now)
{
    int got = MOS_KEY_NONE;
    /* Hold for enough scans to pass the debounce, then release. */
    for (int i = 0; i < TA1272_KPD_DEBOUNCE + 1; i++) {
        const int k = ta1272_key_poll(*now);
        if (k != MOS_KEY_NONE) {
            got = k;
        }
        *now += 10;
    }
    g_press_row = -1;
    g_press_col = -1;
    for (int i = 0; i < TA1272_KPD_DEBOUNCE + 1; i++) {
        ta1272_key_poll(*now);
        *now += 10;
    }
    return got;
}

static int key_from_name(const char *name)
{
    if (strcmp(name, "up") == 0) return MOS_KEY_UP;
    if (strcmp(name, "down") == 0) return MOS_KEY_DOWN;
    if (strcmp(name, "left") == 0) return MOS_KEY_LEFT;
    if (strcmp(name, "right") == 0) return MOS_KEY_RIGHT;
    if (strcmp(name, "ok") == 0) return MOS_KEY_OK;
    if (strcmp(name, "softleft") == 0) return MOS_KEY_SOFT_LEFT;
    if (strcmp(name, "softright") == 0) return MOS_KEY_SOFT_RIGHT;
    if (strcmp(name, "star") == 0) return MOS_KEY_STAR;
    if (strcmp(name, "hash") == 0) return MOS_KEY_HASH;
    if (name[0] >= '0' && name[0] <= '9' && name[1] == '\0') {
        return MOS_KEY_0 + (name[0] - '0');
    }
    return MOS_KEY_NONE; /* BACK has no matrix cell: the keymap has no code for it */
}

/* ------------------------------------------------------------- plumbing -- */

static u8 *read_file(const char *path, long *len)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "driver_sim: cannot open %s\n", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    *len = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *buf = malloc((size_t)*len);
    if (buf != NULL && fread(buf, 1, (size_t)*len, f) != (size_t)*len) {
        free(buf);
        buf = NULL;
    }
    fclose(f);
    return buf;
}

static int write_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        return 0;
    }
    fprintf(f, "P6\n%d %d\n255\n", PANEL_W, PANEL_H);
    for (int i = 0; i < PANEL_W * PANEL_H; i++) {
        const u16 c = g_panel.gram[i];
        fputc((int)((unsigned)((c >> 11) & 0x1F) * 255 / 31), f);
        fputc((int)((unsigned)((c >> 5) & 0x3F) * 255 / 63), f);
        fputc((int)((unsigned)(c & 0x1F) * 255 / 31), f);
    }
    fclose(f);
    return 1;
}

int main(int argc, char **argv)
{
    const char *image_path = NULL;
    const char *ppm_path = NULL;
    const char *keys = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--image") == 0 && i + 1 < argc) {
            image_path = argv[++i];
        } else if (strcmp(argv[i], "--ppm") == 0 && i + 1 < argc) {
            ppm_path = argv[++i];
        } else if (strcmp(argv[i], "--keys") == 0 && i + 1 < argc) {
            keys = argv[++i];
        } else {
            fprintf(stderr, "driver_sim: unknown argument %s\n", argv[i]);
            return 2;
        }
    }

    /* Attach the mock backends, then run the ordinary board bring-up. The
     * platform note gives the HW layer a panel_present hook, which it requires
     * before it will let a display reach AVAILABLE (can_reach in mos_hw.c). */
    panel_reset(&g_panel);
    ta1272_attach_lcd_bus(&k_panel_bus);
    ta1272_attach_kpd_backend(&k_matrix);
    mos_hw_note_platform(&sim_platform);

    const int hw_rc = mos_hw_init(&mos_board_ta1272);
    printf("mos_hw_init rc=%d\n", hw_rc);
    printf("LCD    : %s (id 0x%06x)\n", mos_hw_state_short(mos_hw_get_status(MOS_DEV_LCD)),
           (unsigned)ta1272_lcd()->id);
    printf("KEYPAD : %s\n", mos_hw_state_short(mos_hw_get_status(MOS_DEV_KEYPAD)));
    printf("cap DISPLAY=%s KEYPAD=%s\n", mos_hw_state_short(mos_cap_get(MOS_CAP_DISPLAY)),
           mos_hw_state_short(mos_cap_get(MOS_CAP_KEYPAD)));

    if (mos_hw_get_status(MOS_DEV_LCD) != MOS_HW_AVAILABLE ||
        mos_hw_get_status(MOS_DEV_KEYPAD) != MOS_HW_AVAILABLE) {
        fprintf(stderr, "driver_sim: a mock device did not reach AVAILABLE\n");
        return 1;
    }

    static u16 pixels[PANEL_W * PANEL_H];
    mos_fb fb;
    mos_fb_attach(&fb, pixels, PANEL_W, PANEL_H);

    mos_image img;
    u8 *raw = NULL;
    long size = 0;
    mos_shell sh;
    mos_shell_init(&sh);
    if (image_path != NULL) {
        raw = read_file(image_path, &size);
        if (raw != NULL && mos_image_parse(&img, raw, (u32)size)) {
            mos_shell_set_games(&sh, &img);
        }
    }
    mos_shell_set_time(&sh, 2026, 12, 18, 6, 42, 0);

    /* Drive the scripted keys through the real matrix + keypad driver. */
    u32 now = 0;
    int taps = 0;
    if (keys != NULL) {
        char buf[256];
        snprintf(buf, sizeof(buf), "%s", keys);
        for (char *tok = strtok(buf, ","); tok != NULL; tok = strtok(NULL, ",")) {
            const int key = key_from_name(tok);
            int r, c;
            if (key != MOS_KEY_NONE && cell_for_key(key, &r, &c)) {
                g_press_row = r;
                g_press_col = c;
                const int got = tap_through_matrix(&now);
                mos_shell_handle(&sh, got);
                taps++;
            } else {
                /* Keys with no matrix cell (e.g. BACK) still drive the shell,
                 * so a script can navigate; they just do not exercise the
                 * matrix path. */
                mos_shell_handle(&sh, key);
            }
        }
    }

    /* Draw the shell and present it through the real LCD driver into GRAM. */
    mos_shell_draw(&sh, &fb);
    const int present_rc = ta1272_lcd_present(&fb);
    printf("taps via matrix=%d, present rc=%d, RAMWR pixels=%u, frames=%u\n", taps, present_rc,
           (unsigned)g_panel.ramwr_pixels, (unsigned)ta1272_lcd()->frames);

    /* Verify GRAM equals the framebuffer: the driver path is lossless. */
    int mism = 0;
    for (int i = 0; i < PANEL_W * PANEL_H; i++) {
        if (g_panel.gram[i] != pixels[i]) {
            mism++;
        }
    }
    printf("GRAM vs framebuffer mismatches=%d (0 = exact)\n", mism);

    if (ppm_path != NULL && write_ppm(ppm_path)) {
        printf("wrote %s (what the panel GRAM holds)\n", ppm_path);
    }
    free(raw);
    return mism == 0 ? 0 : 1;
}
