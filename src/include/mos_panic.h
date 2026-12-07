#ifndef MOS_PANIC_H
#define MOS_PANIC_H

#include "mos_platform.h"

/* Logs the message and halts the payload. Used only for unrecoverable states. */
void mos_panic_halt(void);
void mos_log(const char *fmt, ...);

#define MOS_PANIC(msg)                 \
    do {                               \
        mos_log("PANIC: " msg "\n");   \
        mos_panic_halt();              \
    } while (0)

#endif /* MOS_PANIC_H */
