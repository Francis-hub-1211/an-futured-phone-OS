#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <direct.h>
#include <windows.h>

#include "flint.h"
#include "flint_system_api.h"
#include "host_board.h"
#include "host_ui.h"
#include "j2me_jar.h"

/* Boot for the PC J2ME player:
 *   j2merun <game.jar> [--scale N]
 *
 * java.base.jar, flint.io.jar, flint.net.jar, flint.drawing.jar and midp.jar sit next to
 * the executable. The game jar is repacked once into cache/<name>.jar (stored, the only
 * layout Flint's class loader reads) and j2me/GameBoot starts the MIDlet from its
 * manifest, exactly as the phone firmware does. */

extern void flint_host_set_class_path(const char *const *path);
extern void flint_host_open_log(const char *path);

#define PANEL_W 240
#define PANEL_H 320

static char g_dir[MAX_PATH];
static char g_cache[MAX_PATH];
static char g_game[MAX_PATH];
static const char *g_class_path[8];

static void exe_dir(void)
{
    GetModuleFileNameA(NULL, g_dir, sizeof(g_dir));
    char *slash = strrchr(g_dir, '\\');
    if (slash != NULL) *slash = 0;
}

static void join(char *out, size_t cap, const char *dir, const char *name)
{
    snprintf(out, cap, "%s\\%s", dir, name);
}

static const char *base_name(const char *path)
{
    const char *b = path;
    for (const char *p = path; *p != 0; p++) {
        if (*p == '/' || *p == '\\') b = p + 1;
    }
    return b;
}

int main(int argc, char **argv)
{
    setvbuf(stderr, NULL, _IONBF, 0);
    setvbuf(stdout, NULL, _IONBF, 0);
    const char *jar = NULL;
    int scale = 2;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--scale") == 0 && i + 1 < argc) {
            scale = atoi(argv[++i]);
            if (scale < 1) scale = 1;
        } else if (argv[i][0] != '-') {
            jar = argv[i];
        }
    }
    if (jar == NULL) {
        fprintf(stderr, "usage: j2merun <game.jar> [--scale N]\n");
        return 2;
    }

    exe_dir();
    _chdir(g_dir);

    char tmp[MAX_PATH];
    join(tmp, sizeof(tmp), g_dir, "j2me.log");
    flint_host_open_log(tmp);

    static const char *libs[] = { "java.base.jar", "flint.io.jar", "flint.net.jar", "flint.drawing.jar", "midp.jar" };
    static char lib_paths[8][MAX_PATH];
    int n = 0;
    for (unsigned i = 0; i < sizeof(libs) / sizeof(libs[0]); i++) {
        join(lib_paths[n], sizeof(lib_paths[n]), g_dir, libs[i]);
        g_class_path[n] = lib_paths[n];
        n++;
    }
    g_class_path[n] = NULL;
    flint_host_set_class_path(g_class_path);

    snprintf(g_game, sizeof(g_game), "%s", jar);

    /* Repack the game into a stored jar: Flint loads bytecode by seeking into the file
     * and only understands entries that are not deflated. */
    _mkdir("cache");
    snprintf(g_cache, sizeof(g_cache), "cache\\%s", base_name(jar));
    char err[256] = { 0 };
    if (j2me_jar_repack(jar, g_cache, err, (int)sizeof(err))) {
        fprintf(stderr, "[j2me] using cached %s\n", g_cache);
    } else {
        fprintf(stderr, "[j2me] cannot unpack %s: %s\n", jar, err);
        return 3;
    }

    if (!host_ui_init(PANEL_W, PANEL_H, scale)) {
        fprintf(stderr, "[j2me] cannot open the 240x320 window\n");
        return 4;
    }
    host_ui_set_title(base_name(jar));
    host_board_set_game(g_game, g_cache);

    j2me_res_set_jar(g_cache);

    Flint flint;
    flint.setCwd(".");
    if (!flint.setProgram(g_cache)) {
        fprintf(stderr, "[j2me] cannot open %s\n", g_cache);
        return 5;
    }
    flint.setMainClass("j2me/GameBoot");
    fprintf(stderr, "[j2me] starting %s\n", base_name(jar));

    bool ok = flint.start();
    if (!ok) fprintf(stderr, "[j2me] VM did not start (missing MIDlet-1 in the manifest?)\n");

    while (!host_board_exit_requested() && flint.isRunning()) {
        Sleep(50);
    }
    fprintf(stderr, "[j2me] stopped\n");
    host_ui_shutdown();
    return ok ? 0 : 6;
}
