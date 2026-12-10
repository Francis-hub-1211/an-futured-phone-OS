/* MasstelOS - MCR DEFLATE/zlib decoder. See mcr_inflate.h for the contract. */
#include "mcr_inflate.h"

#define MAXBITS   15
#define MAXLCODES 286
#define MAXDCODES 30
#define MAXCODES  (MAXLCODES + MAXDCODES)
#define FIXLCODES 288

typedef struct {
    u16 count[MAXBITS + 1];
    u16 symbol[FIXLCODES];
} huff;

typedef struct {
    const u8 *in;
    u32 in_len;
    u32 in_pos;
    u32 bitbuf;
    u32 bitcnt;
    u8 *out;
    u32 out_cap;
    u32 out_pos;
    u32 limit;      /* hard stop, allows measure mode with out == MOS_NULL */
    u8 err;         /* set when the input ran out mid-symbol */
} inflate_state;

/* ---- Adler-32 ----------------------------------------------------------- */

u32 mcr_adler32(u32 adler, const u8 *data, u32 len)
{
    u32 a = adler & 0xffffu;
    u32 b = (adler >> 16) & 0xffffu;
    u32 i;

    for (i = 0; i < len; i++) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

/* ---- bit reader --------------------------------------------------------- */

static int need(inflate_state *s, u32 n)
{
    while (s->bitcnt < n) {
        if (s->in_pos >= s->in_len) {
            s->err = 1;     /* truncated: every caller must check this */
            return -1;
        }
        s->bitbuf |= (u32)s->in[s->in_pos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    return 0;
}

static u32 bits(inflate_state *s, u32 n)
{
    u32 v;

    if (n == 0) {
        return 0;
    }
    if (need(s, n) != 0) {
        return 0xffffffffu;
    }
    v = s->bitbuf & ((1u << n) - 1u);
    s->bitbuf >>= n;
    s->bitcnt -= n;
    return v;
}

static void put_byte(inflate_state *s, u8 b)
{
    if (s->out_pos < s->limit) {
        if (s->out != MOS_NULL) {
            s->out[s->out_pos] = b;
        }
        s->out_pos++;
    }
}

/* ---- canonical Huffman -------------------------------------------------- */

/* Builds the decode tables. Returns 0 on success, <0 on an over-subscribed or
 * incomplete code (RFC 1951 3.2.7): both are corrupt streams here. */
static int construct(huff *h, const u16 *length, int n)
{
    int len, sym, left;
    u16 offs[MAXBITS + 1];

    for (len = 0; len <= MAXBITS; len++) {
        h->count[len] = 0;
    }
    for (sym = 0; sym < n; sym++) {
        h->count[length[sym]]++;
    }
    if (h->count[0] == (u16)n) {
        return 0;   /* no symbols: legal, decoding it always fails */
    }
    left = 1;
    for (len = 1; len <= MAXBITS; len++) {
        left <<= 1;
        left -= (int)h->count[len];
        if (left < 0) {
            return -1;  /* over-subscribed */
        }
    }
    if (left > 0 && n != 1) {
        return -1;      /* incomplete: RFC allows only the single-code case */
    }
    offs[1] = 0;
    for (len = 1; len < MAXBITS; len++) {
        offs[len + 1] = (u16)(offs[len] + h->count[len]);
    }
    for (sym = 0; sym < n; sym++) {
        if (length[sym] != 0) {
            h->symbol[offs[length[sym]]++] = (u16)sym;
        }
    }
    return 0;
}

static int decode(inflate_state *s, const huff *h)
{
    int len, code, first, index, count;

    code = first = index = 0;
    for (len = 1; len <= MAXBITS; len++) {
        int b = (int)bits(s, 1);
        if (s->err) {
            return -1;
        }
        code |= b;
        count = (int)h->count[len];
        if (code - count < first) {
            return (int)h->symbol[index + (code - first)];
        }
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;  /* ran out of codes */
}

/* ---- block decoders ----------------------------------------------------- */

static int stored(inflate_state *s)
{
    u32 len, nlen;

    s->bitbuf = 0;
    s->bitcnt = 0;
    if (s->in_pos + 4 > s->in_len) {
        return MCR_ERR_RANGE;
    }
    len = (u32)s->in[s->in_pos] | ((u32)s->in[s->in_pos + 1] << 8);
    nlen = (u32)s->in[s->in_pos + 2] | ((u32)s->in[s->in_pos + 3] << 8);
    s->in_pos += 4;
    if (len != (~nlen & 0xffffu)) {
        return MCR_ERR_FORMAT;
    }
    if (s->in_pos + len > s->in_len) {
        return MCR_ERR_RANGE;
    }
    if (s->out_pos + len > s->limit) {
        return MCR_ERR_LIMIT;
    }
    if (s->out != MOS_NULL) {
        u32 i;
        for (i = 0; i < len; i++) {
            s->out[s->out_pos + i] = s->in[s->in_pos + i];
        }
    }
    s->out_pos += len;
    s->in_pos += len;
    return MCR_OK;
}

static const u16 len_base[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51,
    59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const u16 len_extra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4,
    4, 5, 5, 5, 5, 0
};
static const u16 dist_base[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385,
    513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};
static const u16 dist_extra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10,
    10, 11, 11, 12, 12, 13, 13
};

static int codes(inflate_state *s, const huff *lencode, const huff *distcode)
{
    int symbol;
    int err;

    for (;;) {
        symbol = decode(s, lencode);
        if (symbol < 0) {
            return MCR_ERR_FORMAT;
        }
        if (symbol < 256) {
            if (s->out_pos >= s->limit) {
                return MCR_ERR_LIMIT;
            }
            put_byte(s, (u8)symbol);
        } else if (symbol == 256) {
            return MCR_OK;
        } else {
            u32 len, dist;
            int dsym;
            symbol -= 257;
            if (symbol >= 29) {
                return MCR_ERR_FORMAT;
            }
            len = len_base[symbol] + bits(s, len_extra[symbol]);
            if (s->err) {
                return MCR_ERR_RANGE;
            }
            dsym = decode(s, distcode);
            if (dsym < 0 || dsym >= 30) {
                return MCR_ERR_FORMAT;
            }
            dist = dist_base[dsym] + bits(s, dist_extra[dsym]);
            if (s->err) {
                return MCR_ERR_RANGE;
            }
            if (s->out_pos + len > s->limit) {
                return MCR_ERR_LIMIT;
            }
            if (dist > s->out_pos) {
                return MCR_ERR_FORMAT;   /* points before the start */
            }
            while (len-- > 0) {
                u32 from = s->out_pos - dist;
                u8 b;
                if (s->out == MOS_NULL) {
                    b = 0;
                } else {
                    b = s->out[from];
                }
                put_byte(s, b);
            }
            err = 0;
            (void)err;
        }
    }
}

static int fixed(inflate_state *s)
{
    huff lencode, distcode;
    u16 lengths[FIXLCODES];
    int sym, err;

    for (sym = 0; sym < 144; sym++) lengths[sym] = 8;
    for (; sym < 256; sym++) lengths[sym] = 9;
    for (; sym < 280; sym++) lengths[sym] = 7;
    for (; sym < FIXLCODES; sym++) lengths[sym] = 8;
    if (construct(&lencode, lengths, FIXLCODES) != 0) {
        return MCR_ERR_FORMAT;
    }
    /* The fixed distance tree has 32 five-bit codes. Codes 30 and 31 are
     * reserved; they must stay in the table or the tree looks incomplete. */
    for (sym = 0; sym < 32; sym++) lengths[sym] = 5;
    if (construct(&distcode, lengths, 32) != 0) {
        return MCR_ERR_FORMAT;
    }
    err = codes(s, &lencode, &distcode);
    return err;
}

static int dynamic(inflate_state *s)
{
    static const u8 order[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    int nlen, ndist, ncode, index, err;
    u16 lengths[MAXCODES];
    huff lencode, distcode;

    nlen = (int)bits(s, 5) + 257;
    ndist = (int)bits(s, 5) + 1;
    ncode = (int)bits(s, 4) + 4;
    if (nlen > MAXLCODES || ndist > MAXDCODES) {
        return MCR_ERR_FORMAT;
    }
    for (index = 0; index < ncode; index++) {
        u32 v = bits(s, 3);
        if (s->err || v > MAXBITS) {
            return MCR_ERR_RANGE;
        }
        lengths[order[index]] = (u16)v;
    }
    for (; index < 19; index++) {
        lengths[order[index]] = 0;
    }
    if (construct(&lencode, lengths, 19) != 0) {
        return MCR_ERR_FORMAT;
    }
    index = 0;
    while (index < nlen + ndist) {
        int symbol = decode(s, &lencode);
        if (symbol < 0) {
            return MCR_ERR_FORMAT;
        }
        if (symbol < 16) {
            if (symbol > MAXBITS) {
                return MCR_ERR_FORMAT;
            }
            lengths[index++] = (u16)symbol;
        } else {
            int repeat, value = 0;
            if (symbol == 16) {
                if (index == 0) {
                    return MCR_ERR_FORMAT;
                }
                value = lengths[index - 1];
                repeat = 3 + (int)bits(s, 2);
            } else if (symbol == 17) {
                repeat = 3 + (int)bits(s, 3);
            } else {
                repeat = 11 + (int)bits(s, 7);
            }
            if (s->err) {
                return MCR_ERR_RANGE;
            }
            if (index + repeat > nlen + ndist) {
                return MCR_ERR_FORMAT;
            }
            while (repeat-- > 0) {
                lengths[index++] = (u16)value;
            }
        }
    }
    if (lengths[256] == 0) {
        return MCR_ERR_FORMAT;  /* no end-of-block code */
    }
    if (construct(&lencode, lengths, nlen) != 0) {
        return MCR_ERR_FORMAT;
    }
    if (construct(&distcode, lengths + nlen, ndist) != 0) {
        return MCR_ERR_FORMAT;
    }
    err = codes(s, &lencode, &distcode);
    return err;
}

/* ---- public entry points ------------------------------------------------ */

static mcr_status run(const u8 *in, u32 in_len, u8 *out, u32 out_cap,
                      u32 max_out, u32 *out_len, u32 *in_used)
{
    inflate_state s;
    u32 cmf, flg, want;
    int last, type, err;

    if (out_len != MOS_NULL) *out_len = 0;
    if (in_used != MOS_NULL) *in_used = 0;
    if (in == MOS_NULL || in_len < 6) {
        return MCR_ERR_ARG;
    }
    cmf = in[0];
    flg = in[1];
    if ((cmf & 0x0fu) != 8) {
        return MCR_ERR_FORMAT;
    }
    if (((cmf << 8) + flg) % 31u != 0) {
        return MCR_ERR_FORMAT;
    }
    if ((flg & 0x20u) != 0) {
        return MCR_ERR_FORMAT;   /* preset dictionary: not used by MRE */
    }

    s.in = in;
    s.in_len = in_len;
    s.in_pos = 2;
    s.bitbuf = 0;
    s.bitcnt = 0;
    s.out = out;
    s.out_cap = out_cap;
    s.out_pos = 0;
    s.limit = (max_out < out_cap) ? max_out : out_cap;
    s.err = 0;
    if (out == MOS_NULL) {
        s.limit = max_out;
    }

    do {
        last = (int)bits(&s, 1);
        type = (int)bits(&s, 2);
        if (type == 0) {
            err = stored(&s);
        } else if (type == 1) {
            err = fixed(&s);
        } else if (type == 2) {
            err = dynamic(&s);
        } else {
            err = MCR_ERR_FORMAT;
        }
        if (s.err) {
            return MCR_ERR_RANGE;
        }
        if (err != MCR_OK) {
            if (err == MCR_ERR_LIMIT) {
                /* Not corruption: the caller's cap was reached. Leave the
                 * reader in a defined place and report what we have. */
                if (out_len != MOS_NULL) *out_len = s.out_pos;
                if (in_used != MOS_NULL) *in_used = s.in_pos;
                return MCR_ERR_LIMIT;
            }
            return (mcr_status)err;
        }
    } while (!last);

    /* align to a byte boundary and read the adler32 */
    s.bitbuf = 0;
    s.bitcnt = 0;
    if (s.in_pos + 4 > s.in_len) {
        return MCR_ERR_RANGE;
    }
    want = ((u32)in[s.in_pos] << 24) | ((u32)in[s.in_pos + 1] << 16) |
           ((u32)in[s.in_pos + 2] << 8) | (u32)in[s.in_pos + 3];
    s.in_pos += 4;

    if (out != MOS_NULL) {
        u32 got = mcr_adler32(1, out, s.out_pos);
        if (got != want && max_out >= out_cap) {
            return MCR_ERR_FORMAT;
        }
    }
    if (out_len != MOS_NULL) *out_len = s.out_pos;
    if (in_used != MOS_NULL) *in_used = s.in_pos;
    return MCR_OK;
}

mcr_status mcr_inflate_zlib(const u8 *in, u32 in_len, u8 *out, u32 out_cap,
                            u32 *out_len, u32 *in_used)
{
    if (out == MOS_NULL && out_cap != 0) {
        return MCR_ERR_ARG;
    }
    return run(in, in_len, out, out_cap, out_cap, out_len, in_used);
}

mcr_status mcr_inflate_measure(const u8 *in, u32 in_len, u32 max_out,
                               u32 *out_len, u32 *in_used)
{
    return run(in, in_len, MOS_NULL, max_out, max_out, out_len, in_used);
}
