/* MasstelOS - game runner: class blob in, draw calls out.
 *
 * Entry-point convention for this payload (not a MIDlet yet):
 *   static int run()   in the class, or if absent, static void main()
 * The return value is shown in the log; the roadmap replaces this with MIDP's
 * startApp()/pauseApp()/destroyApp() lifecycle once the class library exists.
 */
#ifndef MOS_GAME_H
#define MOS_GAME_H

#include "mos_fb.h"
#include "mos_types.h"

enum {
    MOS_GAME_OK = 0,
    MOS_GAME_ERR_CLASS,     /* class file rejected */
    MOS_GAME_ERR_ENTRY,     /* no run() or main() */
    MOS_GAME_ERR_VM,        /* interpreter fault, see mos_game_last_error() */
    MOS_GAME_ERR_EXIT       /* game asked to exit */
};

/* Runs `blob` (a class file) drawing into `fb` (may be NULL for headless).
 * `err` receives a human-readable message. Returns one of MOS_GAME_*. */
int mos_game_run_blob(const u8 *blob, u32 size, mos_fb *fb, char *err, size_t err_cap);

/* Error text of the last VM fault (never NULL). */
const char *mos_game_last_vm_error(void);

#endif /* MOS_GAME_H */
