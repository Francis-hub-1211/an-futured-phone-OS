/* Francis's OS - FAT driver test runner (host only; libc allowed here).
 *
 * Runs the operations of a script on a card image through the mos_sd layer,
 * the way the File manager uses the card, then saves the image so that
 * tools/fatcheck.py (independent code) can judge it. tests/fat/run.py makes
 * the images with tools/mkfatimg.py, writes the scripts and checks results.
 *
 *   fattest IMAGE OUT SCRIPT [--fail-after N] [--lie N] [--read-only]
 *
 * Script lines:
 *   write NAME DATAFILE      expect success
 *   write! NAME DATAFILE     expect failure (card full, bad name...)
 *   check NAME DATAFILE      the file reads back exactly as DATAFILE
 *   chunks NAME DATAFILE N   same, read in N-byte pieces (sequential cursor)
 *   absent NAME
 *   remove NAME / remove! NAME
 *   rename FROM TO / rename! FROM TO
 *   count N                  files listed (names starting with '.' included)
 *   remount                  mount again from the image
 * --fail-after N: the device refuses every write after the first N, like a
 * power cut; failures are then expected and not reported.
 * --lie N: write number N (from 0) reaches the card but reports an error, as
 * when only the card's answer is lost; the later writes work again.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mos_fat.h"
#include "mos_platform.h"
#include "mos_sd.h"

/* The OS core links against a platform; this runner needs only the log. */
static void t_uart(const char *d, unsigned n) { fwrite(d, 1, n, stderr); }
static u32 t_millis(void) { return 0; }
static mos_platform t_plat;
const mos_platform *mos_plat = &t_plat;

static unsigned char *g_img;
static long g_size;
static long g_writes, g_fail_after = -1, g_lie = -1;

static int dev_read(void *ctx, u32 lba, u8 *buf)
{
    (void)ctx;
    if ((long)(lba + 1u) * 512 > g_size) {
        return -1;
    }
    memcpy(buf, g_img + (long)lba * 512, 512);
    return 0;
}

static int dev_write(void *ctx, u32 lba, const u8 *buf)
{
    (void)ctx;
    if ((long)(lba + 1u) * 512 > g_size) {
        return -1;
    }
    if (g_fail_after >= 0 && g_writes >= g_fail_after) {
        return -1;                      /* power is gone */
    }
    memcpy(g_img + (long)lba * 512, buf, 512);
    return g_writes++ == g_lie ? -1 : 0;
}

static unsigned char *load(const char *path, long *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "cannot open %s\n", path);
        exit(2);
    }
    fseek(f, 0, SEEK_END);
    *size = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *p = malloc(*size ? (size_t)*size : 1u);
    if (fread(p, 1, (size_t)*size, f) != (size_t)*size) {
        exit(2);
    }
    fclose(f);
    return p;
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "usage: fattest IMAGE OUT SCRIPT [--fail-after N] [--lie N] [--read-only]\n");
        return 2;
    }
    int read_only = 0;
    for (int i = 4; i < argc; i++) {
        if (!strcmp(argv[i], "--fail-after") && i + 1 < argc) {
            g_fail_after = atol(argv[++i]);
        } else if (!strcmp(argv[i], "--lie") && i + 1 < argc) {
            g_lie = atol(argv[++i]);
        } else if (!strcmp(argv[i], "--read-only")) {
            read_only = 1;
        }
    }
    const int lenient = g_fail_after >= 0 || g_lie >= 0;
    t_plat.uart_write = t_uart;
    t_plat.millis = t_millis;
    g_img = load(argv[1], &g_size);
    const mos_blockdev dev = {dev_read, read_only ? NULL : dev_write, NULL};
    static mos_fat fs;
    int rc = mos_fat_mount(&fs, &dev);
    if (rc != MOS_FAT_OK) {
        printf("mount failed %d\n", rc);
        return 1;
    }
    mos_fat_set_clock(&fs, 2026, 12, 19, 20, 30, 10);
    mos_sd_set_ops(mos_fat_sd_ops(&fs), &fs);
    printf("FAT%d, %d files\n", fs.type, mos_sd_count());

    FILE *sc = fopen(argv[3], "r");
    if (!sc) {
        return 2;
    }
    char line[512];
    int bad = 0, lineno = 0;
    while (fgets(line, sizeof(line), sc)) {
        lineno++;
        line[strcspn(line, "\r\n")] = 0;
        char *argvv[5] = {0};
        int n = 0;
        for (char *t = strtok(line, "\t"); t && n < 5; t = strtok(NULL, "\t")) {
            argvv[n++] = t;
        }
        if (n == 0) {
            continue;
        }
        const char *op = argvv[0];
        int ok;
        if (!strcmp(op, "write") || !strcmp(op, "write!")) {
            long sz;
            unsigned char *d = load(argvv[2], &sz);
            const int r = mos_sd_write(argvv[1], d, (u32)sz);
            free(d);
            ok = (r == 0) == (op[5] != '!');
        } else if (!strcmp(op, "check") || !strcmp(op, "chunks")) {
            long sz;
            unsigned char *d = load(argvv[2], &sz);
            u32 fsz = 0;
            ok = mos_sd_find(argvv[1], &fsz) && fsz == (u32)sz;
            const u32 step = !strcmp(op, "chunks") ? (u32)atol(argvv[3]) : (u32)sz + 1u;
            unsigned char *got = malloc((size_t)sz + 1u);
            u32 off = 0;
            while (ok && off < (u32)sz) {
                const int r = mos_sd_read(argvv[1], off, got + off, step);
                if (r <= 0) {
                    ok = 0;
                    break;
                }
                off += (u32)r;
            }
            ok = ok && off == (u32)sz && memcmp(got, d, (size_t)sz) == 0 &&
                 mos_sd_read(argvv[1], (u32)sz, got, 1) == 0;
            free(got);
            free(d);
        } else if (!strcmp(op, "absent")) {
            u32 fsz;
            ok = !mos_sd_find(argvv[1], &fsz) && mos_sd_read(argvv[1], 0, (u8 *)line, 1) == -1;
        } else if (!strcmp(op, "remove") || !strcmp(op, "remove!")) {
            ok = (mos_sd_remove(argvv[1]) == 0) == (op[6] != '!');
        } else if (!strcmp(op, "rename") || !strcmp(op, "rename!")) {
            ok = (mos_sd_rename(argvv[1], argvv[2]) == 0) == (op[6] != '!');
        } else if (!strcmp(op, "count")) {
            ok = mos_sd_count() == atoi(argvv[1]);
            if (!ok) {
                printf("  count is %d\n", mos_sd_count());
            }
        } else if (!strcmp(op, "remount")) {
            ok = mos_fat_mount(&fs, &dev) == MOS_FAT_OK;
            mos_fat_set_clock(&fs, 2026, 12, 19, 20, 30, 10);
        } else {
            printf("line %d: unknown op %s\n", lineno, op);
            return 2;
        }
        if (!ok && !lenient) {
            printf("FAIL line %d: %s %s\n", lineno, op, argvv[1] ? argvv[1] : "");
            bad++;
        }
    }
    fclose(sc);
    FILE *o = fopen(argv[2], "wb");
    fwrite(g_img, 1, (size_t)g_size, o);
    fclose(o);
    printf("%d failure(s), %ld sector writes\n", bad, g_writes);
    return bad ? 1 : 0;
}
