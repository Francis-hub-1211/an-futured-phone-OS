/* Francis's OS - power key events and log-ring lines (see mos_pwrkey.h). */
#include "mos_pwrkey.h"
#include "mos_platform.h"

void mos_pwrkey_init(mos_pwrkey *k)
{
    k->down = 0;
    k->long_sent = 0;
    k->since = 0;
}

int mos_pwrkey_feed(mos_pwrkey *k, int pressed, u32 now_ms)
{
    if (pressed && !k->down) {
        k->down = 1;
        k->long_sent = 0;
        k->since = now_ms;
        return MOS_KEY_NONE;
    }
    if (pressed) {
        if (!k->long_sent && now_ms - k->since >= MOS_PWRKEY_LONG_MS) {
            k->long_sent = 1;
            return MOS_KEY_POWER_LONG;
        }
        return MOS_KEY_NONE;
    }
    if (k->down) {
        k->down = 0;
        return k->long_sent ? MOS_KEY_NONE : MOS_KEY_POWER;
    }
    return MOS_KEY_NONE;
}

int mos_log_ring_lines(const char *ring, u32 size, u32 len, int index, char *out, int cap)
{
    if (out != MOS_NULL && cap > 0) {
        out[0] = '\0';
    }
    if (ring == MOS_NULL || size == 0) {
        return 0;
    }
    u32 start = len > size ? len - size : 0;
    if (len > size) {
        /* skip the partial line the wrap cut */
        while (start < len && ring[start % size] != '\n') {
            start++;
        }
        start++;
    }
    int line = 0;
    int pos = 0;
    int open = 0;
    for (u32 i = start; i < len; i++) {
        const char c = ring[i % size];
        if (c == '\n') {
            if (line == index && out != MOS_NULL && cap > 0) {
                out[pos < cap ? pos : cap - 1] = '\0';
            }
            line++;
            pos = 0;
            open = 0;
            continue;
        }
        open = 1;
        if (line == index && out != MOS_NULL && pos < cap - 1) {
            out[pos] = c;
            out[pos + 1] = '\0';
        }
        pos++;
    }
    return line + open;
}
