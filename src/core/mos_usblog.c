/* Francis's OS - log ring to USB, never waiting (see mos_usblog.h). */
#include "mos_usblog.h"
#include "mos_printf.h"
#include "mos_string.h"

void mos_usblog_init(mos_usblog *u)
{
    mos_memset(u, 0, sizeof(*u));
}

int mos_usblog_poll(mos_usblog *u, const mos_usblog_port *port, const char *ring, u32 size,
                    u32 len)
{
    if (u == MOS_NULL || port == MOS_NULL || port->start == MOS_NULL || port->busy == MOS_NULL ||
        ring == MOS_NULL || size == 0) {
        return 0;
    }
    if (u->inflight != 0 || u->note) {
        if (port->busy(port->ctx)) {
            return 0;                   /* no PC reading yet, or still sending */
        }
        u->sent += u->inflight;         /* a note carries no log bytes */
        u->inflight = 0;
        u->note = 0;
        u->transfers++;
    }
    /* The ring keeps only the last `size` bytes: older unsent ones are gone. */
    if (len - u->sent > size) {
        const u32 lost = len - size - u->sent;
        u->dropped += lost;
        u->sent = len - size;
        const int n = mos_snprintf((char *)u->tx, sizeof(u->tx), "\n[... %u byte mất]\n",
                                   (unsigned)lost);
        if (port->start(port->ctx, u->tx, (u32)n) != 0) {
            u->errors++;
            return 0;
        }
        u->note = 1;
        return 1;
    }
    if (len == u->sent) {
        return 0;
    }
    u32 n = len - u->sent;
    if (n > sizeof(u->tx)) {
        n = sizeof(u->tx);
    }
    for (u32 i = 0; i < n; i++) {
        u->tx[i] = (u8)ring[(u->sent + i) % size];
    }
    if (port->start(port->ctx, u->tx, n) != 0) {
        u->errors++;
        return 0;
    }
    u->inflight = n;
    return 1;
}
