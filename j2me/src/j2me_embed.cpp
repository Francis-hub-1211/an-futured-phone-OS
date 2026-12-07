#include <windows.h>

#include <stdio.h>
#include <string.h>

#include "flint.h"
#include "host_board.h"
#include "j2me_jar.h"
#include "mos_j2me.h"

/* In-OS J2ME boot. Same steps as j2me_host_main.cpp, but no window and no
 * process of its own: the game runs on the caller's thread and presents through
 * the OS framebuffer callbacks (os_ui.cpp). */

extern void flint_host_set_class_path(const char *const *path);
extern void flint_host_open_log(const char *path);
extern "C" void j2me_os_bind(const mos_j2me_host *host);

static void log_text(const mos_j2me_host *host, const char *text)
{
    if (host != NULL && host->log != NULL && text != NULL) {
        host->log(text, (unsigned)strlen(text));
    }
}

static const char *base_name(const char *path)
{
    const char *base = path;
    for (const char *p = path; *p != '\0'; p++) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    return base;
}

static void join(char *out, size_t cap, const char *dir, const char *name)
{
    snprintf(out, cap, "%s\\%s", dir, name);
}

int mos_j2me_run(const char *jar_path, const char *jar_dir, const char *cache_dir,
                 const char *log_path, const mos_j2me_host *host)
{
    if (jar_path == NULL || jar_dir == NULL || host == NULL) return -1;

    j2me_os_bind(host);
    host_board_clear_exit();
    if (log_path != NULL) flint_host_open_log(log_path);

    static const char *libs[] = {"java.base.jar", "flint.io.jar", "flint.net.jar",
                                 "flint.drawing.jar", "midp.jar"};
    static char lib_paths[8][MAX_PATH];
    static const char *class_path[8];
    int n = 0;
    for (unsigned i = 0; i < sizeof(libs) / sizeof(libs[0]); i++) {
        join(lib_paths[n], sizeof(lib_paths[n]), jar_dir, libs[i]);
        class_path[n] = lib_paths[n];
        n++;
    }
    class_path[n] = NULL;
    flint_host_set_class_path(class_path);

    /* Flint seeks into the jar, so it only reads stored (not deflated) entries:
     * repack into the OS cache directory first. */
    char cache[MAX_PATH];
    if (cache_dir != NULL) {
        CreateDirectoryA(cache_dir, NULL);
        join(cache, sizeof(cache), cache_dir, base_name(jar_path));
    } else {
        snprintf(cache, sizeof(cache), "%s", jar_path);
    }

    char err[256] = {0};
    if (!j2me_jar_repack(jar_path, cache, err, (int)sizeof(err))) {
        char msg[512];
        snprintf(msg, sizeof(msg), "[j2me] cannot unpack %s: %s\n", jar_path, err);
        log_text(host, msg);
        return -2;
    }

    host_board_set_game(jar_path, cache);
    j2me_res_set_jar(cache);

    Flint flint;
    flint.setCwd(".");
    if (!flint.setProgram(cache)) {
        log_text(host, "[j2me] cannot open the repacked jar\n");
        return -3;
    }
    flint.setMainClass("j2me/GameBoot");

    char msg[MAX_PATH + 64];
    snprintf(msg, sizeof(msg), "[j2me] starting %s\n", base_name(jar_path));
    log_text(host, msg);

    /* start() runs the MIDlet's main thread; it returns when the game exits
     * (Sys.exitToMenu) and the VM has no executions left. */
    if (!flint.start()) {
        log_text(host, "[j2me] VM did not start (missing MIDlet-1?)\n");
        return -4;
    }
    while (flint.isRunning()) {
        if (host->pump != NULL) host->pump();
        Sleep(10);
    }
    log_text(host, "[j2me] stopped\n");
    return 0;
}
