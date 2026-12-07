#include "mos_printf.h"

#include <stdarg.h>

#include "mos_string.h"

typedef struct {
    char *dst;
    size_t cap;
    size_t len;
} out_t;

static void out_char(out_t *o, char c)
{
    if (o->len + 1 < o->cap) {
        o->dst[o->len] = c;
    }
    o->len++;
}

static void out_pad(out_t *o, char pad, int width, int used)
{
    for (int i = used; i < width; i++) {
        out_char(o, pad);
    }
}

static void out_uint(out_t *o, u32 value, unsigned base, int upper, int width, char pad)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char tmp[33];
    int n = 0;
    char prefix = 0;

    if (width < 0) {
        width = 0;
    }
    do {
        tmp[n++] = digits[value % base];
        value /= base;
    } while (value != 0u);
    if (pad == '0' && width > n) {
        int zeros = width - n;
        while (zeros-- > 0) {
            out_char(o, '0');
        }
        width = 0;
    }
    (void)prefix;
    out_pad(o, pad, width, n);
    while (n > 0) {
        out_char(o, tmp[--n]);
    }
}

int mos_vsnprintf(char *dst, size_t cap, const char *fmt, va_list args)
{
    out_t o;
    o.dst = dst;
    o.cap = cap;
    o.len = 0;

    if (dst == MOS_NULL || cap == 0) {
        return 0;
    }

    for (const char *p = fmt; *p != '\0'; p++) {
        if (*p != '%') {
            out_char(&o, *p);
            continue;
        }
        p++;
        char pad = ' ';
        int width = 0;
        if (*p == '0') {
            pad = '0';
            p++;
        }
        while (*p >= '0' && *p <= '9') {
            width = width * 10 + (*p - '0');
            p++;
        }
        if (*p == 'l' || *p == 'z') {
            p++;
        }
        switch (*p) {
        case '\0':
            out_char(&o, '%');
            p--;
            break;
        case '%':
            out_char(&o, '%');
            break;
        case 'c':
            out_char(&o, (char)va_arg(args, int));
            break;
        case 's': {
            const char *s = va_arg(args, const char *);
            if (s == MOS_NULL) {
                s = "(null)";
            }
            int used = (int)mos_strlen(s);
            out_pad(&o, ' ', width, used);
            while (*s != '\0') {
                out_char(&o, *s++);
            }
            break;
        }
        case 'd':
        case 'i': {
            s32 value = va_arg(args, s32);
            if (value < 0) {
                out_char(&o, '-');
                if (width > 0) {
                    width--;
                }
                out_uint(&o, (u32)(-(s64)value), 10, 0, width, pad);
            } else {
                out_uint(&o, (u32)value, 10, 0, width, pad);
            }
            break;
        }
        case 'u':
            out_uint(&o, va_arg(args, u32), 10, 0, width, pad);
            break;
        case 'x':
            out_uint(&o, va_arg(args, u32), 16, 0, width, pad);
            break;
        case 'X':
            out_uint(&o, va_arg(args, u32), 16, 1, width, pad);
            break;
        case 'p':
            out_char(&o, '0');
            out_char(&o, 'x');
            out_uint(&o, (u32)(uintptr_t)va_arg(args, void *), 16, 0, 8, '0');
            break;
        default:
            out_char(&o, '%');
            out_char(&o, *p);
            break;
        }
    }

    if (o.len < o.cap) {
        o.dst[o.len] = '\0';
    } else {
        o.dst[o.cap - 1] = '\0';
    }
    return (int)o.len;
}

int mos_snprintf(char *dst, size_t cap, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    const int n = mos_vsnprintf(dst, cap, fmt, args);
    va_end(args);
    return n;
}
