/* MasstelOS - small printf implementation.
 *
 * Supported conversions: %s %c %d %i %u %x %X %p %% with optional zero/space
 * padding and a decimal width (e.g. "%03d", "%02x"). No floats, no length
 * modifiers other than a leading 'l' which is accepted and ignored.
 */
#ifndef MOS_PRINTF_H
#define MOS_PRINTF_H

#include <stdarg.h>

#include "mos_types.h"

/* Returns the number of characters that would have been written, excluding the
 * terminating NUL, like C99 snprintf. */
int mos_vsnprintf(char *dst, size_t cap, const char *fmt, va_list args);
int mos_snprintf(char *dst, size_t cap, const char *fmt, ...);

#endif /* MOS_PRINTF_H */
