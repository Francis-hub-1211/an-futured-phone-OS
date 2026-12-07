/* MasstelOS - platform boundary.
 *
 * Everything the UI/JVM needs from the machine goes through this struct, so the
 * exact same UI and interpreter code runs in host tests and on the phone. The
 * ARM build in src/platform/arm currently implements every hook as a safe stub
 * (see docs/BUILD_AND_FLASH.md): no register address in this tree is guessed
 * from a datasheet, because the UMS9117 peripherals still have to be
 * reverse-engineered from a firmware dump.
 */
#ifndef MOS_PLATFORM_H
#define MOS_PLATFORM_H

#include "mos_types.h"

enum {
    MOS_KEY_NONE = 0,
    MOS_KEY_UP,
    MOS_KEY_DOWN,
    MOS_KEY_LEFT,
    MOS_KEY_RIGHT,
    MOS_KEY_OK,
    MOS_KEY_SOFT_LEFT,
    MOS_KEY_SOFT_RIGHT,
    MOS_KEY_BACK,
    MOS_KEY_0,
    MOS_KEY_1,
    MOS_KEY_2,
    MOS_KEY_3,
    MOS_KEY_4,
    MOS_KEY_5,
    MOS_KEY_6,
    MOS_KEY_7,
    MOS_KEY_8,
    MOS_KEY_9,
    MOS_KEY_STAR,
    MOS_KEY_HASH
};

typedef struct {
    /* Debug/log byte sink. Must accept any length and may be a no-op. */
    void (*uart_write)(const char *data, unsigned len);
    /* Push a finished RGB565 frame to the panel. NULL = no panel driver yet. */
    void (*panel_present)(const u16 *pixels, int width, int height);
    /* Return the next key press, or MOS_KEY_NONE when the queue is empty. */
    int (*key_poll)(void);
    /* Monotonic milliseconds since payload start. */
    u32 (*millis)(void);
    /* Last-resort halt (bad image, unrecoverable VM error). */
    void (*halt)(void);
} mos_platform;

extern const mos_platform *mos_plat;

/* Convenience helpers used all over the tree. */
void mos_log(const char *fmt, ...);
void mos_log_write(const char *text, unsigned len);

#endif /* MOS_PLATFORM_H */
