#include <stdarg.h>

#include "mos_platform.h"
#include "mos_panic.h"
#include "mos_printf.h"
#include "mos_string.h"

void mos_log_write(const char *text, unsigned len)
{
    if (mos_plat != MOS_NULL && mos_plat->uart_write != MOS_NULL && len > 0) {
        mos_plat->uart_write(text, len);
    }
}

void mos_log(const char *fmt, ...)
{
    char line[160];
    va_list args;
    va_start(args, fmt);
    mos_vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    mos_log_write(line, (unsigned)mos_strlen(line));
}

void mos_panic_halt(void)
{
    if (mos_plat != MOS_NULL && mos_plat->halt != MOS_NULL) {
        mos_plat->halt();
    }
    for (;;) {
        /* Stay put: there is no OS to return to while running as a payload. */
    }
}
