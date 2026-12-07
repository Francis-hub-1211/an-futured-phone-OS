/* MasstelOS - run a J2ME game inside the OS process.
 *
 * The Flint VM + MIDP shim are linked into the emulator, so a game runs on the
 * OS's own thread and draws into the OS framebuffer: no player process, no
 * second window. The platform supplies four callbacks; the J2ME layer owns the
 * class path, the jar repack and the MIDlet boot.
 */
#ifndef MOS_J2ME_H
#define MOS_J2ME_H

#include "mos_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    /* A finished frame, RGB565 with the OS byte order (240x320). */
    void (*frame)(const u16 *pixels, int width, int height);
    /* Next MOS_KEY_* press from the OS keypad, or MOS_KEY_NONE. */
    int (*key)(void);
    /* Keep the OS window alive while a game is running (message pump). */
    void (*pump)(void);
    /* Console/log bytes from the game and the VM. */
    void (*log)(const char *text, unsigned len);
} mos_j2me_host;

/* Runs jar_path in this process. jar_dir holds the class-library jars, cache_dir
 * receives the repacked (stored) jar, log_path is the J2ME console log.
 * Returns 0 when the game ran and ended, a negative value on a setup failure. */
int mos_j2me_run(const char *jar_path, const char *jar_dir, const char *cache_dir,
                 const char *log_path, const mos_j2me_host *host);

#ifdef __cplusplus
}
#endif

#endif /* MOS_J2ME_H */
