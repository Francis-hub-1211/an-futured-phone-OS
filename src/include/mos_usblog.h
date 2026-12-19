/* Francis's OS - the log ring, sent to the PC over USB without ever waiting.
 *
 * The ARM payload keeps its log in a ring (g_log_ring/g_log_len). This module
 * copies what is new into a fixed transmit buffer and hands it to a port (the
 * UMS9117 USB bulk-IN endpoint on the phone, a fake in the tests). It never
 * blocks: with no PC reading, the first transfer simply stays in flight and
 * the OS goes on; when a PC opens the port it completes and the rest follows.
 * When the ring has wrapped past what was sent, the lost bytes are counted and
 * a "[... N byte mất]" note is sent in their place.
 */
#ifndef MOS_USBLOG_H
#define MOS_USBLOG_H

#include "mos_types.h"

#define MOS_USBLOG_TX 512   /* one high-speed bulk packet */

typedef struct mos_usblog_port {
    /* Starts sending buf[0..len). 0 on success. The buffer stays untouched
     * until busy() reports the transfer done. */
    int (*start)(void *ctx, const u8 *buf, u32 len);
    /* 1 while the last transfer is still in flight; 0 when it finished (the
     * port acknowledges it) or none was started. */
    int (*busy)(void *ctx);
    void *ctx;
} mos_usblog_port;

typedef struct {
    u32 sent;       /* log bytes (ring positions) handed over and finished */
    u32 inflight;   /* log bytes in the transfer now in flight, 0 for none */
    u32 dropped;    /* bytes overwritten in the ring before they were sent */
    u32 transfers;  /* finished transfers */
    u32 errors;     /* start() refusals */
    int note;       /* the transfer in flight is a "lost bytes" note */
    u8 tx[MOS_USBLOG_TX];
} mos_usblog;

/* Starts from the beginning of the log (whatever the ring still holds). */
void mos_usblog_init(mos_usblog *u);
/* Call often (each pass of the main loop). ring/size/len describe the log
 * ring: byte i of the log is ring[i % size], len bytes written so far.
 * Returns 1 when a new transfer was started. */
int mos_usblog_poll(mos_usblog *u, const mos_usblog_port *port, const char *ring, u32 size,
                    u32 len);

#endif /* MOS_USBLOG_H */
