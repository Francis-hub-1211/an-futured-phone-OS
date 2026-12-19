/* MasstelOS host runner.
 *
 * Runs the exact launcher/JVM code on your PC so the UI, the image format and
 * the interpreter can be exercised (and screenshotted) without a phone. This is
 * the only file in the tree that uses a hosted C library.
 *
 *   moshost --image build/games.img --ppm frame.ppm
 *   moshost --image build/games.img --keys down,down,ok --ppm frame.ppm
 *   moshost --class build/game.class --ppm frame.ppm
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "mos_fb.h"
#include "mos_game.h"
#include "mos_image.h"
#include "mos_shell.h"
#include "mos_platform.h"

#define PANEL_W 240
#define PANEL_H 320

static u16 g_pixels[PANEL_W * PANEL_H];
static mos_fb g_fb;
static int g_exit;

static void host_uart_write(const char *data, unsigned len)
{
    fwrite(data, 1, len, stderr);
}

static void host_panel_present(const u16 *pixels, int width, int height)
{
    (void)pixels;
    (void)width;
    (void)height;
}

/* --keys drives a game headlessly: keys are handed out one per poll, then the
 * queue is empty and the game just sees MOS_KEY_NONE. */
#define HOST_KEY_QUEUE 64
static int g_keys[HOST_KEY_QUEUE];
static int g_key_count;
static int g_key_pos;

static int host_key_poll(void)
{
    if (g_key_pos >= g_key_count) {
        return MOS_KEY_NONE;
    }
    return g_keys[g_key_pos++];
}

static u32 host_millis(void)
{
    static int started;
    static clock_t t0;
    if (!started) {
        t0 = clock();
        started = 1;
    }
    return (u32)((clock() - t0) * 1000 / CLOCKS_PER_SEC);
}

static void host_halt(void)
{
    g_exit = 1;
}

/* Settings store for the host runner: a plain file next to the output, so a
 * scripted run can show that values survive a restart. MOS_SETTINGS_FILE
 * overrides the path (used by the tests); --no-store turns it off. */
#define HOST_SETTINGS_DEFAULT "build/settings.bin"
static const char *g_settings_path = HOST_SETTINGS_DEFAULT;

static int host_settings_read(u8 *dst, int cap)
{
    if (g_settings_path == NULL) {
        return 0;
    }
    FILE *f = fopen(g_settings_path, "rb");
    if (f == NULL) {
        return 0;
    }
    const size_t got = fread(dst, 1, (size_t)cap, f);
    fclose(f);
    return (int)got;
}

static int host_settings_write(const u8 *src, int len)
{
    if (g_settings_path == NULL) {
        return 0;
    }
    FILE *f = fopen(g_settings_path, "wb");
    if (f == NULL) {
        fprintf(stderr, "moshost: cannot write %s\n", g_settings_path);
        return 0;
    }
    const int ok = fwrite(src, 1, (size_t)len, f) == (size_t)len;
    fclose(f);
    return ok ? len : 0;
}

static const mos_platform g_platform = {host_uart_write,
                                        host_panel_present,
                                        host_key_poll,
                                        host_millis,
                                        host_halt,
                                        host_settings_read,
                                        host_settings_write,
                                        MOS_NULL,   /* no torch */
                                        MOS_NULL,   /* no vibrator */
                                        MOS_NULL};  /* time from the host */
const mos_platform *mos_plat = &g_platform;

static int write_ppm(const char *path, const mos_fb *fb)
{
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        fprintf(stderr, "moshost: cannot write %s\n", path);
        return 0;
    }
    fprintf(f, "P6\n%d %d\n255\n", fb->width, fb->height);
    for (int i = 0; i < fb->width * fb->height; i++) {
        const u16 c = fb->pixels[i];
        const unsigned r = (unsigned)((c >> 11) & 0x1F) * 255 / 31;
        const unsigned g = (unsigned)((c >> 5) & 0x3F) * 255 / 63;
        const unsigned b = (unsigned)(c & 0x1F) * 255 / 31;
        fputc((int)r, f);
        fputc((int)g, f);
        fputc((int)b, f);
    }
    fclose(f);
    return 1;
}

static u8 *read_file(const char *path, long *out_size)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "moshost: cannot open %s\n", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *buf = malloc((size_t)size);
    if (buf == NULL || fread(buf, 1, (size_t)size, f) != (size_t)size) {
        fprintf(stderr, "moshost: cannot read %s\n", path);
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *out_size = size;
    return buf;
}

static int key_from_name(const char *name)
{
    if (strcmp(name, "up") == 0) return MOS_KEY_UP;
    if (strcmp(name, "down") == 0) return MOS_KEY_DOWN;
    if (strcmp(name, "left") == 0) return MOS_KEY_LEFT;
    if (strcmp(name, "right") == 0) return MOS_KEY_RIGHT;
    if (strcmp(name, "ok") == 0) return MOS_KEY_OK;
    if (strcmp(name, "back") == 0) return MOS_KEY_BACK;
    if (strcmp(name, "softleft") == 0) return MOS_KEY_SOFT_LEFT;
    if (strcmp(name, "softright") == 0) return MOS_KEY_SOFT_RIGHT;
    if (strcmp(name, "star") == 0) return MOS_KEY_STAR;
    if (strcmp(name, "hash") == 0) return MOS_KEY_HASH;
    /* Digits, so a script can type into the calculator and converter. */
    if (name[0] >= '0' && name[0] <= '9' && name[1] == '\0') {
        return MOS_KEY_0 + (name[0] - '0');
    }
    return MOS_KEY_NONE;
}

/* --time YYYY-MM-DDTHH:MM:SS pins the clock, so screenshots are reproducible
 * and two builds can be compared pixel for pixel. */
static int g_fixed_time;
static int g_ft[6];

/* Local wall clock, so the home and clock screens show real time. */
static void apply_local_time(mos_shell *sh)
{
    if (g_fixed_time) {
        mos_shell_set_time(sh, g_ft[0], g_ft[1], g_ft[2], g_ft[3], g_ft[4], g_ft[5]);
        return;
    }
    const time_t now = time(NULL);
    const struct tm *lt = localtime(&now);
    if (lt != NULL) {
        mos_shell_set_time(sh, lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday, lt->tm_hour,
                           lt->tm_min, lt->tm_sec);
    }
}

int main(int argc, char **argv)
{
    const char *image_path = NULL;
    const char *class_path = NULL;
    const char *ppm_path = NULL;
    const char *keys = NULL;

    mos_fb_attach(&g_fb, g_pixels, PANEL_W, PANEL_H);

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--image") == 0 && i + 1 < argc) {
            image_path = argv[++i];
        } else if (strcmp(argv[i], "--class") == 0 && i + 1 < argc) {
            class_path = argv[++i];
        } else if (strcmp(argv[i], "--ppm") == 0 && i + 1 < argc) {
            ppm_path = argv[++i];
        } else if (strcmp(argv[i], "--keys") == 0 && i + 1 < argc) {
            keys = argv[++i];
        } else if (strcmp(argv[i], "--settings") == 0 && i + 1 < argc) {
            g_settings_path = argv[++i];
        } else if (strcmp(argv[i], "--no-store") == 0) {
            g_settings_path = NULL;
        } else if (strcmp(argv[i], "--time") == 0 && i + 1 < argc) {
            if (sscanf(argv[++i], "%d-%d-%dT%d:%d:%d", &g_ft[0], &g_ft[1], &g_ft[2], &g_ft[3],
                       &g_ft[4], &g_ft[5]) != 6) {
                fprintf(stderr, "moshost: --time wants YYYY-MM-DDTHH:MM:SS\n");
                return 2;
            }
            g_fixed_time = 1;
        } else {
            fprintf(stderr, "moshost: unknown argument %s\n", argv[i]);
            return 2;
        }
    }

    mos_ui_draw_splash(&g_fb, 100);

    if (class_path != NULL) {
        if (keys != NULL) {
            char buffer[512];
            snprintf(buffer, sizeof(buffer), "%s", keys);
            for (char *tok = strtok(buffer, ","); tok != NULL && g_key_count < HOST_KEY_QUEUE;
                 tok = strtok(NULL, ",")) {
                g_keys[g_key_count++] = key_from_name(tok);
            }
        }
        long size = 0;
        u8 *blob = read_file(class_path, &size);
        if (blob == NULL) {
            return 1;
        }
        char err[96];
        const int rc = mos_game_run_blob(blob, (u32)size, &g_fb, err, sizeof(err));
        printf("game rc=%d err=%s\n", rc, err);
        free(blob);
    } else {
        if (image_path != NULL) {
            long size = 0;
            u8 *raw = read_file(image_path, &size);
            if (raw == NULL) {
                return 1;
            }
            mos_image img;
            if (!mos_image_parse(&img, raw, (u32)size)) {
                fprintf(stderr, "moshost: not a valid MOSIMG01 image\n");
                free(raw);
                return 1;
            }
            mos_shell sh;
            mos_shell_init(&sh);
            mos_shell_set_games(&sh, &img);
            apply_local_time(&sh);
            if (keys != NULL) {
                char buffer[256];
                snprintf(buffer, sizeof(buffer), "%s", keys);
                for (char *tok = strtok(buffer, ","); tok != NULL; tok = strtok(NULL, ",")) {
                    mos_shell_handle(&sh, key_from_name(tok));
                }
            }
            mos_shell_draw(&sh, &g_fb);
            printf("image ok: %d games, screen %d, selected %d\n", sh.games.count, sh.screen,
                   mos_shell_selected_index(&sh));
            free(raw);
        } else {
            printf("usage: moshost [--image games.img] [--class game.class] [--keys up,ok] [--ppm out.ppm]\n");
        }
    }

    if (ppm_path != NULL) {
        if (!write_ppm(ppm_path, &g_fb)) {
            return 1;
        }
        printf("wrote %s\n", ppm_path);
    }
    return g_exit ? 3 : 0;
}
