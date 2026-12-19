/* Francis's OS - power (red) key: a level from the platform turned into key
 * events, and a helper that reads lines back out of a log ring.
 *
 * A short press (released before MOS_PWRKEY_LONG_MS) gives MOS_KEY_POWER on
 * release; holding it gives MOS_KEY_POWER_LONG once, when the time is
 * reached, and nothing on the release that follows. */
#ifndef MOS_PWRKEY_H
#define MOS_PWRKEY_H

#include "mos_types.h"

#define MOS_PWRKEY_LONG_MS 1500u

typedef struct {
    int down;
    int long_sent;
    u32 since;
} mos_pwrkey;

void mos_pwrkey_init(mos_pwrkey *k);
/* Feed the current level (1 = pressed) with a millisecond clock. Returns
 * MOS_KEY_POWER, MOS_KEY_POWER_LONG or MOS_KEY_NONE. */
int mos_pwrkey_feed(mos_pwrkey *k, int pressed, u32 now_ms);

/* Lines of a byte ring that holds the last `size` bytes of a log `len` bytes
 * long (ring[i % size] = byte i). A line cut by the wrap is dropped. Returns
 * the number of complete-or-trailing lines; when out is not NULL, copies
 * line `index` (0 = oldest) without its newline, NUL-terminated. */
int mos_log_ring_lines(const char *ring, u32 size, u32 len, int index, char *out, int cap);

#endif /* MOS_PWRKEY_H */
