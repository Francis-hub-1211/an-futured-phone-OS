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

#include "mos_time.h"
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
    MOS_KEY_HASH,
    /* The power (red) key, from mos_pwrkey: a short press, and a hold. */
    MOS_KEY_POWER,
    MOS_KEY_POWER_LONG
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
    /* Optional persistence for the small settings blob (MOS_SET_BLOB_LEN
     * bytes, see mos_settings.h). Read returns the bytes read or 0; write
     * returns the bytes written. Leave both NULL when the platform has no
     * flash/key-value store: settings then live in RAM for the session and
     * Settings > System says so instead of pretending to save. This is a
     * store hook, not a filesystem: it is called once when the user leaves the
     * Settings app, never per key press. */
    int (*settings_read)(u8 *dst, int cap);
    int (*settings_write)(const u8 *src, int len);
    /* Optional torch LED: on/off at level 0..15. Returns 0 when the hardware
     * took it, -1 otherwise. NULL = no torch driver (the app says so). */
    int (*torch_set)(int on, int level);
    /* Optional vibration motor on/off. 0 when taken, -1 otherwise. The
     * caller keeps each run short (the alarm pulses it). */
    int (*vibrate_set)(int on);
    /* Optional clock setting (local time, seconds included). 0 when the
     * platform stored it. NULL = the time comes from elsewhere and cannot be
     * set here (the Clock app then hides "Đặt giờ"). */
    int (*time_set)(const mos_datetime *t);
} mos_platform;

extern const mos_platform *mos_plat;

/* Convenience helpers used all over the tree. */
void mos_log(const char *fmt, ...);
void mos_log_write(const char *text, unsigned len);

#endif /* MOS_PLATFORM_H */
