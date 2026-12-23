/* Francis's OS - headless MRE runner (host tool, any OS with a C library).
 *
 * Runs one .vxp in the MRE runtime with a virtual clock, presses keys on a
 * schedule, and writes screenshots, so a game can be checked without a window
 * (the Linux/macOS counterpart of the Windows debug driver mredbg3).
 *
 *   build/mrerun game.vxp [--ms 10000] [--keys 3000:ok,4500:down,...]
 *                         [--shots 1000,4000,9000] [--out dir] [--quiet]
 *                         [--wav out.wav]   what the game plays, 16 kHz mono
 *
 * Keys: up down left right ok sl sr back 0-9 star hash. Each key is held
 * 150 ms (down, then up), like a thumb on a keypad.
 * Screens go to <out>/shot_<ms>.ppm (binary PPM, 240x320).
 * The exit code is 0 when the app ran to the end without a fault.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mos_audio.h"
#include "mos_platform.h"
#include "mre_runtime.h"
#include "mre_internal.h"

static void host_uart(const char *d, unsigned n) { fwrite(d, 1, n, stderr); }
static u32 host_millis(void) { return 0; }
static void host_halt(void) {}
static int host_key(void) { return MOS_KEY_NONE; }
static const mos_platform g_plat = {host_uart, MOS_NULL, host_key, host_millis,
                                    host_halt, MOS_NULL, MOS_NULL, MOS_NULL,
                                    MOS_NULL, MOS_NULL};
const mos_platform *mos_plat = &g_plat;

static u8 g_backing[8u * 1024u * 1024u];
static mre_runtime g_rt;

/* The last calls before a stop, to see what the app was doing. */
#define RING 16
static struct { char name[MRE_NAME_MAX]; u32 r0, r1, r2, r3, ret; } g_ring[RING];
static u32 g_ring_n;
static int g_trace_all;
static u32 g_hold_ms = 150;   /* --hold N: how long each key stays down */
static u32 g_watch[8];
static int g_watch_n;
static const char *g_seq;

static void on_insn(mcr_arm *cpu, u32 pc, u32 insn, void *user)
{
    int i;
    (void)user;
    (void)insn;
    for (i = 0; i < g_watch_n; i++) {
        if (pc == g_watch[i]) {
            printf("  hit 0x%08x r0=%08x r1=%08x r2=%08x r3=%08x lr=%08x sp=%08x\n", (unsigned)pc,
                   (unsigned)cpu->r[0], (unsigned)cpu->r[1], (unsigned)cpu->r[2],
                   (unsigned)cpu->r[3], (unsigned)cpu->r[14], (unsigned)cpu->r[13]);
        }
    }
}

static void on_call(void *user, const char *name, u32 r0, u32 r1, u32 r2, u32 r3, u32 ret)
{
    const u32 i = g_ring_n++ % RING;
    u32 k = 0;
    (void)user;
    while (name[k] != '\0' && k + 1u < MRE_NAME_MAX) {
        g_ring[i].name[k] = name[k];
        k++;
    }
    g_ring[i].name[k] = '\0';
    g_ring[i].r0 = r0; g_ring[i].r1 = r1; g_ring[i].r2 = r2; g_ring[i].r3 = r3;
    g_ring[i].ret = ret;
    if (g_trace_all) {
        char text[160];
        text[0] = '\0';
        if ((strcmp(name, "vm_load_resource") == 0 || strcmp(name, "vm_app_log") == 0) && r0 != 0) {
            mcr_arm_read_cstr(&g_rt.cpu, r0, text, sizeof(text));
        }
        printf("  call %-36s %08x %08x %08x %08x -> %08x %s\n", name, (unsigned)r0,
               (unsigned)r1, (unsigned)r2, (unsigned)r3, (unsigned)ret, text);
    }
}

static void dump_ring(void)
{
    u32 n = g_ring_n < RING ? g_ring_n : RING;
    u32 k;
    printf("last %u call(s):\n", (unsigned)n);
    for (k = 0; k < n; k++) {
        const u32 i = (g_ring_n - n + k) % RING;
        printf("  %-36s %08x %08x %08x %08x -> %08x\n", g_ring[i].name, (unsigned)g_ring[i].r0,
               (unsigned)g_ring[i].r1, (unsigned)g_ring[i].r2, (unsigned)g_ring[i].r3,
               (unsigned)g_ring[i].ret);
    }
}

#define MAX_KEYS 64
static struct { u32 ms; int key; } g_keys[MAX_KEYS];
static int g_key_count;
#define MAX_SHOTS 64
static u32 g_shots[MAX_SHOTS];
static int g_shot_count;

static int key_by_name(const char *s)
{
    static const struct { const char *n; int k; } map[] = {
        {"up", MOS_KEY_UP}, {"down", MOS_KEY_DOWN}, {"left", MOS_KEY_LEFT},
        {"right", MOS_KEY_RIGHT}, {"ok", MOS_KEY_OK}, {"sl", MOS_KEY_SOFT_LEFT},
        {"sr", MOS_KEY_SOFT_RIGHT}, {"back", MOS_KEY_BACK}, {"star", MOS_KEY_STAR},
        {"hash", MOS_KEY_HASH}};
    size_t i;
    if (s[0] >= '0' && s[0] <= '9' && s[1] == '\0') {
        return MOS_KEY_0 + (s[0] - '0');
    }
    for (i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (strcmp(map[i].n, s) == 0) {
            return map[i].k;
        }
    }
    return 0;
}

static void parse_keys(char *list)
{
    char *tok = strtok(list, ",");
    while (tok != NULL && g_key_count < MAX_KEYS) {
        char *colon = strchr(tok, ':');
        if (colon != NULL) {
            *colon = '\0';
            g_keys[g_key_count].ms = (u32)strtoul(tok, NULL, 10);
            g_keys[g_key_count].key = key_by_name(colon + 1);
            if (g_keys[g_key_count].key != 0) {
                g_key_count++;
            } else {
                fprintf(stderr, "mrerun: unknown key '%s'\n", colon + 1);
            }
        }
        tok = strtok(NULL, ",");
    }
}

static void parse_shots(char *list)
{
    char *tok = strtok(list, ",");
    while (tok != NULL && g_shot_count < MAX_SHOTS) {
        g_shots[g_shot_count++] = (u32)strtoul(tok, NULL, 10);
        tok = strtok(NULL, ",");
    }
}

static void write_ppm(const char *dir, u32 ms)
{
    char path[512];
    const u16 *px = mre_runtime_screen(&g_rt);
    FILE *f;
    int i;
    snprintf(path, sizeof(path), "%s/shot_%05u.ppm", dir, (unsigned)ms);
    f = fopen(path, "wb");
    if (f == NULL || px == MOS_NULL) {
        if (f != NULL) {
            fclose(f);
        }
        return;
    }
    fprintf(f, "P6\n240 320\n255\n");
    for (i = 0; i < 240 * 320; i++) {
        const u16 c = px[i];
        const unsigned char rgb[3] = {(unsigned char)(((c >> 11) & 31) * 255 / 31),
                                      (unsigned char)(((c >> 5) & 63) * 255 / 63),
                                      (unsigned char)((c & 31) * 255 / 31)};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static int import_answered(const char *name)
{
    u32 i;
    const u32 n = (u32)mre_api_registry_count();
    if (strncmp(name, "vm_reg_", 7) == 0) {
        return 1;
    }
    for (i = 0; i < n; i++) {
        const mre_api_desc *d = mre_api_registry_at((u16)i);
        if (d != MOS_NULL && strcmp(d->name, name) == 0) {
            return d->implemented != 0;
        }
    }
    return 0;
}

/* Sound: rendered with the virtual clock whether or not it is kept, so music
 * ends and its callbacks come as on a device with a speaker. */
static FILE *g_wav;
static u32 g_wav_bytes;
static int g_wav_peak;

static void put32(u8 *p, u32 v)
{
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}

static void wav_header(void)
{
    u8 h[44] = "RIFF....WAVEfmt \20\0\0\0\1\0\1\0........\2\0\20\0data";
    put32(h + 4, 36u + g_wav_bytes);
    put32(h + 24, MOS_AUDIO_RATE);
    put32(h + 28, MOS_AUDIO_RATE * 2u);
    put32(h + 40, g_wav_bytes);
    fseek(g_wav, 0, SEEK_SET);
    fwrite(h, 1, sizeof(h), g_wav);
}

static void render_ms(int ms)
{
    s16 pcm[MOS_AUDIO_RATE / 100];
    const int n = MOS_AUDIO_RATE / 1000 * ms;
    int i;
    mos_audio_render(pcm, n);
    for (i = 0; i < n; i++) {
        const int a = pcm[i] < 0 ? -pcm[i] : pcm[i];
        g_wav_peak = a > g_wav_peak ? a : g_wav_peak;
    }
    if (g_wav != NULL) {
        g_wav_bytes += 2u * (u32)fwrite(pcm, 2, (size_t)n, g_wav);
    }
}

static void report(const char *phase, mcr_status st)
{
    printf("%s: %s (%d) reason=\"%s\" pc=0x%08x op=0x%08x addr=0x%08x lr=0x%08x%s\n",
           phase, st == MCR_OK ? "ok" : "STOP", (int)st, mre_runtime_reason(&g_rt),
           (unsigned)g_rt.cpu.stop_pc, (unsigned)g_rt.cpu.last_opcode,
           (unsigned)g_rt.cpu.stop_addr, (unsigned)g_rt.cpu.r[14],
           (g_rt.cpu.cpsr & MCR_ARM_CPSR_T) ? " thumb" : "");
    if (st != MCR_OK) {
        int r;
        printf("regs:");
        for (r = 0; r < 16; r++) {
            printf(" r%d=%08x", r, (unsigned)g_rt.cpu.r[r]);
        }
        printf("\n");
        dump_ring();
    }
}

int main(int argc, char **argv)
{
    const char *path = NULL;
    const char *out = ".";
    u32 end_ms = 10000;
    int quiet = 0;
    FILE *f;
    long size;
    u8 *file;
    mcr_status st;
    u32 now;
    int next_key = 0;
    int next_shot = 0;
    int pending_up = -1;
    u32 up_at = 0;
    int fault = 0;
    int i;
    const u32 budget = 2000000u;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--ms") == 0 && i + 1 < argc) {
            end_ms = (u32)strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--keys") == 0 && i + 1 < argc) {
            parse_keys(argv[++i]);
        } else if (strcmp(argv[i], "--shots") == 0 && i + 1 < argc) {
            parse_shots(argv[++i]);
        } else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
            out = argv[++i];
        } else if (strcmp(argv[i], "--wav") == 0 && i + 1 < argc) {
            g_wav = fopen(argv[++i], "wb");
            if (g_wav == NULL) {
                fprintf(stderr, "mrerun: cannot write %s\n", argv[i]);
                return 2;
            }
            wav_header();
        } else if (strcmp(argv[i], "--quiet") == 0) {
            quiet = 1;
        } else if (strcmp(argv[i], "--seq") == 0 && i + 1 < argc) {
            g_seq = argv[++i];
        } else if (strcmp(argv[i], "--hold") == 0 && i + 1 < argc) {
            g_hold_ms = (u32)strtoul(argv[++i], NULL, 0);
        } else if (strcmp(argv[i], "--trace") == 0) {
            g_trace_all = 1;
        } else if (strcmp(argv[i], "--watch") == 0 && i + 1 < argc && g_watch_n < 8) {
            g_watch[g_watch_n++] = (u32)strtoul(argv[++i], NULL, 0);
        } else if (path == NULL) {
            path = argv[i];
        } else {
            fprintf(stderr, "mrerun: unexpected argument %s\n", argv[i]);
            return 2;
        }
    }
    if (path == NULL) {
        fprintf(stderr, "usage: mrerun game.vxp [--ms N] [--keys ms:key,...] "
                        "[--shots ms,...] [--out dir] [--quiet] [--hold ms] [--trace]\n");
        return 2;
    }
    f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "mrerun: cannot open %s\n", path);
        return 2;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    file = malloc((size_t)size);
    if (file == NULL || fread(file, 1, (size_t)size, f) != (size_t)size) {
        fprintf(stderr, "mrerun: cannot read %s\n", path);
        return 2;
    }
    fclose(f);
    (void)quiet;

    mos_audio_init();
    mos_audio_set_level(MOS_AUDIO_LEVEL_MAX);
    mos_audio_set_output(1);
    st = mre_runtime_init(&g_rt);
    mre_runtime_set_log(&g_rt, on_call, MOS_NULL);
    if (st == MCR_OK) {
        st = mre_runtime_open(&g_rt, file, (u32)size, g_backing, (u32)sizeof(g_backing));
    }
    if (st != MCR_OK) {
        report("open", st);
        return 1;
    }
    if (g_watch_n > 0) {
        g_rt.cpu.trace = on_insn;
    }
    {
        const mcr_container *c = mre_runtime_container(&g_rt);
        printf("app: \"%s\" by \"%s\", ro %u rw %u zi %u, %u resource(s)\n",
               c->name, c->developer, (unsigned)c->ro_out, (unsigned)c->rw_out,
               (unsigned)c->zi_size, (unsigned)c->res_count);
    }
    /* fixed wall clock so runs repeat exactly */
    mre_runtime_set_time(&g_rt, 2026, 12, 16, 12, 0, 0);
    st = mre_runtime_run(&g_rt, 4000000u);
    report("entry", st);
    if (st == MCR_OK) {
        if (g_seq != NULL) {
            /* experiment: system events in a given order, e.g. "4,1,2" */
            const char *p = g_seq;
            while (*p != '\0' && st == MCR_OK) {
                st = mre_runtime_deliver(&g_rt, (u32)strtoul(p, NULL, 10), 0, budget);
                while (*p != '\0' && *p != ',') p++;
                if (*p == ',') p++;
            }
        } else {
            st = mre_runtime_start(&g_rt, budget);
        }
        report("start", st);
    }
    if (st != MCR_OK) {
        fault = 1;
    }
    for (now = 0; !fault && !mre_runtime_exit_requested(&g_rt) && now <= end_ms; now += 10) {
        while (pending_up >= 0 && now >= up_at) {
            st = mre_runtime_key(&g_rt, MRE_KEY_UP, mre_key_from_mos(pending_up), budget);
            pending_up = -1;
            if (st != MCR_OK) {
                report("key_up", st);
                fault = 1;
            }
        }
        if (!fault && next_key < g_key_count && now >= g_keys[next_key].ms) {
            const int k = g_keys[next_key++].key;
            st = mre_runtime_key(&g_rt, MRE_KEY_DOWN, mre_key_from_mos(k), budget);
            pending_up = k;
            up_at = now + g_hold_ms;
            if (st != MCR_OK) {
                report("key_down", st);
                fault = 1;
            }
        }
        if (!fault) {
            st = mre_runtime_tick(&g_rt, now, budget);
            if (st != MCR_OK) {
                printf("at %u ms: ", (unsigned)now);
                report("tick", st);
                fault = 1;
            }
        }
        render_ms(10);
        while (next_shot < g_shot_count && now >= g_shots[next_shot]) {
            write_ppm(out, g_shots[next_shot++]);
        }
    }
    write_ppm(out, fault ? 99999u : end_ms);
    printf("end: %u ms, timers %u fired %u, api calls %u, unanswered %u, flushes %u, "
           "images %u (refused %u), heap %u KiB peak %u KiB, state %s%s\n",
           (unsigned)(now > end_ms ? end_ms : now), (unsigned)g_rt.timer.created,
           (unsigned)g_rt.timer.fired, (unsigned)g_rt.api.calls,
           (unsigned)g_rt.api.unanswered, (unsigned)g_rt.gfx.flushes,
           (unsigned)g_rt.gfx.images, (unsigned)g_rt.gfx.images_refused,
           (unsigned)(g_rt.mem.in_use / 1024u), (unsigned)(g_rt.mem.peak / 1024u),
           mre_runtime_reason(&g_rt), mre_runtime_exit_requested(&g_rt) ? " (exit)" : "");
    printf("sound: peak %d\n", g_wav_peak);
    if (g_wav != NULL) {
        wav_header();
        fclose(g_wav);
    }
    if (g_rt.cpu.null_reads != 0) {
        printf("null page: %u load(s) below 0x%x read as 0; first [0x%x] at pc 0x%08x\n",
               (unsigned)g_rt.cpu.null_reads, (unsigned)g_rt.cpu.null_page_size,
               (unsigned)g_rt.cpu.null_first_addr, (unsigned)g_rt.cpu.null_first_pc);
    }
    {
        u32 k, files = 0, canv = 0, lay = 0;
        for (k = 0; k < MRE_FS_FILES; k++) files += g_rt.fs.files[k].used;
        canv = g_rt.gfx.canvas_count;
        for (k = 0; k < MRE_MAX_LAYERS; k++) lay += g_rt.gfx.layer[k].used;
        printf("tables: imports %u/%u, heap blocks %u/%u, canvases %u (no limit), layers %u/%u, "
               "files %u/%u, resources %u (names %u B), image %u KiB (ro+rw+zi), "
               "window %u KiB, heap %u KiB\n",
               (unsigned)g_rt.api.count, (unsigned)MRE_MAX_IMPORTS, (unsigned)g_rt.mem.count,
               (unsigned)MRE_MEM_BLOCKS, (unsigned)canv,
               (unsigned)lay, (unsigned)MRE_MAX_LAYERS, (unsigned)files, (unsigned)MRE_FS_FILES,
               (unsigned)g_rt.container.res_count, (unsigned)g_rt.container.names_used,
               (unsigned)((g_rt.ro_size + g_rt.rw_size + g_rt.zi_size) / 1024u),
               (unsigned)(g_rt.image_window / 1024u), (unsigned)(g_rt.heap_size / 1024u));
    }
    printf("missing:");
    for (i = 0; i < (int)g_rt.api.count; i++) {
        if (!import_answered(g_rt.api.imports[i].name)) {
            printf(" %s(%u)", g_rt.api.imports[i].name, (unsigned)g_rt.api.imports[i].calls);
        }
    }
    printf("\n");
    free(file);
    return fault ? 1 : 0;
}
