/* Francis's OS - MRE string formatting and language imports.
 *
 * vmstdlib.h (MRE SDK, read as reference):
 *   int vm_sprintf(char *buf, const char *fmt, ...);
 *   int vm_vsprintf(char *buf, const char *fmt, va_list args);
 * vmmullang.h:
 *   VMINT vm_mul_lang_set_lang(VMINT lang_id);   1 = done, 0 = refused
 *   VMINT vm_mul_lang_get_lang(void);            default VM_LANG_ENG (1)
 *
 * Arguments come from the guest. For vm_sprintf they follow fmt in the AAPCS
 * order (r2, r3, then the stack); a 64-bit value (long long, or a double,
 * which is soft-float on these phones) takes an even slot. For vm_vsprintf
 * the third argument is the va_list, which on ARM AAPCS is one pointer to the
 * argument words in memory; 64-bit values are 8-byte aligned there.
 *
 * Integer only: the phone payload is soft-float with no FP library, so %f is
 * printed from the IEEE-754 bits with 64-bit integer arithmetic (exact for
 * |x| < 2^63, otherwise "inf"/"nan" or a saturated value is printed).
 * %e and %g are printed like %f. Output is capped at MRE_FMT_MAX characters;
 * the guest buffer has no size argument, so the write goes through the
 * region table and stops at the end of the region it starts in.
 */
#include "mre_internal.h"

#define MRE_FMT_MAX 1024

typedef struct {
    mre_runtime *rt;
    int reg;      /* next mre_arg index (vm_sprintf) */
    u32 ap;       /* next argument address (vm_vsprintf) */
    int use_ap;
} argsrc;

static u32 next32(argsrc *a)
{
    u32 v = 0;
    if (a->use_ap) {
        mcr_arm_read_u32(&a->rt->cpu, a->ap, &v);
        a->ap += 4u;
        return v;
    }
    return mre_arg(a->rt, a->reg++);
}

static u64 next64(argsrc *a)
{
    u32 lo, hi;
    if (a->use_ap) {
        a->ap = (a->ap + 7u) & ~7u;
    } else if (a->reg & 1) {
        a->reg++;
    }
    lo = next32(a);
    hi = next32(a);
    return ((u64)hi << 32) | lo;
}

typedef struct {
    char *buf;
    int n;
} sink;

static void put(sink *s, char c)
{
    if (s->n < MRE_FMT_MAX) {
        s->buf[s->n] = c;
    }
    s->n++;
}

static void pad(sink *s, char c, int count)
{
    while (count-- > 0) {
        put(s, c);
    }
}

/* digits of v in base (8, 10 or 16), most significant first; returns the
 * length. Long division on 16-bit chunks with 32-bit arithmetic only: the
 * ARM build has no 64-bit divide helper. */
static int utoa64(u64 v, u32 base, int upper, char *out)
{
    char tmp[24];
    int n = 0, i;
    const char *dig = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    do {
        u32 part[4] = {(u32)(v >> 48) & 0xFFFFu, (u32)(v >> 32) & 0xFFFFu,
                       (u32)(v >> 16) & 0xFFFFu, (u32)v & 0xFFFFu};
        u32 rem = 0;
        for (i = 0; i < 4; i++) {
            const u32 t = (rem << 16) | part[i]; /* rem < base <= 16: fits */
            part[i] = t / base;
            rem = t % base;
        }
        tmp[n++] = dig[rem];
        v = ((u64)part[0] << 48) | ((u64)part[1] << 32) | ((u64)part[2] << 16) | part[3];
    } while (v != 0 && n < 24);
    for (i = 0; i < n; i++) {
        out[i] = tmp[n - 1 - i];
    }
    return n;
}

typedef struct {
    int left, zero, plus, space, alt;
    int width;    /* -1 none */
    int prec;     /* -1 none */
} spec;

static void emit_num(sink *s, const spec *sp, int neg, const char *digits, int nd,
                     const char *prefix)
{
    int zeros = 0, plen = 0, len, sign = neg || sp->plus || sp->space;
    while (prefix != MOS_NULL && prefix[plen] != '\0') {
        plen++;
    }
    if (sp->prec >= 0 && sp->prec > nd) {
        zeros = sp->prec - nd;
    }
    if (sp->prec == 0 && nd == 1 && digits[0] == '0') {
        nd = 0; /* "%.0d" of 0 prints nothing */
    }
    len = sign + plen + zeros + nd;
    if (!sp->left && !(sp->zero && sp->prec < 0)) {
        pad(s, ' ', sp->width - len);
    }
    if (sign) {
        put(s, neg ? '-' : (sp->plus ? '+' : ' '));
    }
    for (int i = 0; i < plen; i++) {
        put(s, prefix[i]);
    }
    if (!sp->left && sp->zero && sp->prec < 0) {
        pad(s, '0', sp->width - len);
    }
    pad(s, '0', zeros);
    for (int i = 0; i < nd; i++) {
        put(s, digits[i]);
    }
    if (sp->left) {
        pad(s, ' ', sp->width - len);
    }
}

static void emit_str(sink *s, const spec *sp, const char *str, int len)
{
    if (sp->prec >= 0 && sp->prec < len) {
        len = sp->prec;
    }
    if (!sp->left) {
        pad(s, ' ', sp->width - len);
    }
    for (int i = 0; i < len; i++) {
        put(s, str[i]);
    }
    if (sp->left) {
        pad(s, ' ', sp->width - len);
    }
}

/* %f from the double's bits, integer only. */
static void emit_double(sink *s, const spec *sp, u64 bits)
{
    const int neg = (int)(bits >> 63);
    const int exp = (int)((bits >> 52) & 0x7FF);
    u64 mant = bits & 0xFFFFFFFFFFFFFull;
    int prec = sp->prec < 0 ? 6 : (sp->prec > 9 ? 9 : sp->prec);
    char out[48];
    int n = 0;
    u64 ip, frac_num;
    int frac_shift;

    if (exp == 0x7FF) {
        emit_str(s, sp, mant ? "nan" : (neg ? "-inf" : "inf"), mant ? 3 : (neg ? 4 : 3));
        return;
    }
    if (exp == 0 && mant == 0) {
        ip = 0;
        frac_num = 0;
        frac_shift = 0;
    } else {
        int e2;
        if (exp != 0) {
            mant |= 1ull << 52;
        }
        e2 = (exp == 0 ? 1 : exp) - 1075; /* value = mant * 2^e2 */
        if (e2 >= 0) {
            ip = e2 >= 11 ? 0x7FFFFFFFFFFFFFFFull : mant << e2; /* saturate past 2^63 */
            frac_num = 0;
            frac_shift = 0;
        } else {
            const int sh = -e2; /* value = mant / 2^sh, sh >= 1 */
            ip = sh >= 64 ? 0 : mant >> sh;
            if (sh <= 60) {
                frac_shift = sh;
                frac_num = mant & ((1ull << sh) - 1u);
            } else {
                /* keep 60 fraction bits: drop the bits below 2^-60, far under
                 * the 9 decimals we print */
                frac_shift = 60;
                frac_num = sh - 60 >= 64 ? 0 : mant >> (sh - 60);
            }
        }
    }
    /* fraction digits: multiply by 10 one digit at a time; keep the top bits
     * small enough that *10 does not overflow (frac_shift <= 60) */
    {
        char fd[10];
        int k;
        u64 f = frac_num;
        for (k = 0; k < prec; k++) {
            f *= 10u;
            fd[k] = (char)('0' + (frac_shift ? (int)(f >> frac_shift) : 0));
            if (frac_shift) {
                f &= (1ull << frac_shift) - 1u;
            }
        }
        /* round half up on the next digit */
        if (frac_shift && ((f * 10u) >> frac_shift) >= 5u) {
            for (k = prec - 1; k >= 0; k--) {
                if (fd[k] == '9') {
                    fd[k] = '0';
                } else {
                    fd[k]++;
                    break;
                }
            }
            if (k < 0) {
                ip++;
            }
        }
        n = utoa64(ip, 10, 0, out);
        if (prec > 0 || sp->alt) {
            out[n++] = '.';
        }
        for (k = 0; k < prec; k++) {
            out[n++] = fd[k];
        }
    }
    {
        spec num = *sp;
        num.prec = -1;
        emit_num(s, &num, neg && (ip != 0 || frac_num != 0), out, n, MOS_NULL);
    }
}

/* Formats guest fmt into out (host chars); returns the full length. */
static int format(mre_runtime *rt, u32 fmt_addr, argsrc *a, char *out)
{
    sink s;
    u32 p = fmt_addr;
    s.buf = out;
    s.n = 0;
    for (;;) {
        const u8 *c = mcr_arm_region_of(&rt->cpu, p, 1);
        if (c == MOS_NULL || *c == 0) {
            break;
        }
        p++;
        if (*c != '%') {
            put(&s, (char)*c);
            continue;
        }
        spec sp = {0, 0, 0, 0, 0, -1, -1};
        int lng = 0; /* 1 = l, 2 = ll, -1 = h, -2 = hh */
        const u8 *q;
        for (;;) {
            q = mcr_arm_region_of(&rt->cpu, p, 1);
            if (q == MOS_NULL) {
                return s.n;
            }
            if (*q == '-') sp.left = 1;
            else if (*q == '0') sp.zero = 1;
            else if (*q == '+') sp.plus = 1;
            else if (*q == ' ') sp.space = 1;
            else if (*q == '#') sp.alt = 1;
            else break;
            p++;
        }
        if (*q == '*') {
            int w = (int)next32(a);
            if (w < 0) {
                sp.left = 1;
                w = -w;
            }
            sp.width = w;
            p++;
        } else {
            while ((q = mcr_arm_region_of(&rt->cpu, p, 1)) != MOS_NULL && *q >= '0' && *q <= '9') {
                sp.width = (sp.width < 0 ? 0 : sp.width) * 10 + (*q - '0');
                p++;
            }
        }
        q = mcr_arm_region_of(&rt->cpu, p, 1);
        if (q != MOS_NULL && *q == '.') {
            p++;
            sp.prec = 0;
            q = mcr_arm_region_of(&rt->cpu, p, 1);
            if (q != MOS_NULL && *q == '*') {
                sp.prec = (int)next32(a);
                p++;
            } else {
                while ((q = mcr_arm_region_of(&rt->cpu, p, 1)) != MOS_NULL && *q >= '0' &&
                       *q <= '9') {
                    sp.prec = sp.prec * 10 + (*q - '0');
                    p++;
                }
            }
        }
        if (sp.width > MRE_FMT_MAX) sp.width = MRE_FMT_MAX;
        if (sp.prec > MRE_FMT_MAX) sp.prec = MRE_FMT_MAX;
        for (;;) {
            q = mcr_arm_region_of(&rt->cpu, p, 1);
            if (q == MOS_NULL) {
                return s.n;
            }
            if (*q == 'l') lng = lng >= 1 ? 2 : 1;
            else if (*q == 'h') lng = lng <= -1 ? -2 : -1;
            else if (*q == 'z' || *q == 'j' || *q == 't' || *q == 'L') { /* word or 64 */
                if (*q == 'j' || *q == 'L') lng = 2;
            } else break;
            p++;
        }
        p++;
        {
            char digits[48];
            int nd;
            switch (*q) {
            case 'd':
            case 'i': {
                s64 v = lng == 2 ? (s64)next64(a) : (s64)(s32)next32(a);
                if (lng == -1) v = (s16)v;
                if (lng == -2) v = (s8)v;
                nd = utoa64(v < 0 ? (u64)0 - (u64)v : (u64)v, 10, 0, digits);
                emit_num(&s, &sp, v < 0, digits, nd, MOS_NULL);
                break;
            }
            case 'u':
            case 'x':
            case 'X':
            case 'o': {
                u64 v = lng == 2 ? next64(a) : (u64)next32(a);
                const u32 base = *q == 'o' ? 8u : (*q == 'u' ? 10u : 16u);
                if (lng == -1) v &= 0xFFFFu;
                if (lng == -2) v &= 0xFFu;
                sp.plus = sp.space = 0;
                nd = utoa64(v, base, *q == 'X', digits);
                emit_num(&s, &sp, 0, digits, nd,
                         (sp.alt && v != 0) ? (*q == 'x' ? "0x" : (*q == 'X' ? "0X" : (*q == 'o' ? "0" : MOS_NULL))) : MOS_NULL);
                break;
            }
            case 'p': {
                const u32 v = next32(a);
                spec pp = sp;
                nd = utoa64(v, 16, 0, digits);
                pp.plus = pp.space = 0;
                emit_num(&s, &pp, 0, digits, nd, "0x");
                break;
            }
            case 'c': {
                const char ch = (char)next32(a);
                emit_str(&s, &sp, &ch, 1);
                break;
            }
            case 's': {
                const u32 addr = next32(a);
                char str[MRE_FMT_MAX];
                int len = 0;
                if (addr == 0) {
                    emit_str(&s, &sp, "(null)", 6);
                    break;
                }
                while (len < MRE_FMT_MAX && (sp.prec < 0 || len < sp.prec)) {
                    const u8 *b = mcr_arm_region_of(&rt->cpu, addr + (u32)len, 1);
                    if (b == MOS_NULL || *b == 0) {
                        break;
                    }
                    str[len++] = (char)*b;
                }
                emit_str(&s, &sp, str, len);
                break;
            }
            case 'f':
            case 'F':
            case 'e':
            case 'E':
            case 'g':
            case 'G':
                emit_double(&s, &sp, next64(a));
                break;
            case '%':
                put(&s, '%');
                break;
            case 'n':
                next32(a); /* writing back the count is not supported */
                break;
            default:
                put(&s, '%');
                put(&s, (char)*q);
                break;
            }
        }
    }
    return s.n;
}

/* Writes the string and its NUL into guest memory; stops at the end of the
 * region the buffer starts in, like a write past the end of a real buffer
 * would at worst reach (but never other regions). Returns the length. */
static u32 store(mre_runtime *rt, u32 dst, const char *out, int n)
{
    int len = n > MRE_FMT_MAX - 1 ? MRE_FMT_MAX - 1 : n;
    int i;
    for (i = 0; i < len; i++) {
        if (!mcr_arm_write_bytes(&rt->cpu, dst + (u32)i, &out[i], 1)) {
            return (u32)i;
        }
    }
    {
        const char z = 0;
        mcr_arm_write_bytes(&rt->cpu, dst + (u32)len, &z, 1);
    }
    return (u32)len;
}

u32 mre_h_sprintf(mre_runtime *rt, const u32 *a)
{
    char out[MRE_FMT_MAX];
    argsrc src;
    src.rt = rt;
    src.reg = 2;
    src.ap = 0;
    src.use_ap = 0;
    if (a[0] == 0 || a[1] == 0) {
        return 0;
    }
    return store(rt, a[0], out, format(rt, a[1], &src, out));
}

u32 mre_h_vsprintf(mre_runtime *rt, const u32 *a)
{
    char out[MRE_FMT_MAX];
    argsrc src;
    src.rt = rt;
    src.reg = 0;
    src.ap = a[2];
    src.use_ap = 1;
    if (a[0] == 0 || a[1] == 0) {
        return 0;
    }
    return store(rt, a[0], out, format(rt, a[1], &src, out));
}

u32 mre_h_lang_set(mre_runtime *rt, const u32 *a)
{
    if (a[0] < 1u || a[0] > 3u) {
        return 0; /* VM_LANG_ENG..VM_LANG_CHT only */
    }
    rt->lang = a[0];
    return 1;
}

u32 mre_h_lang_get(mre_runtime *rt, const u32 *a)
{
    (void)a;
    return rt->lang;
}
