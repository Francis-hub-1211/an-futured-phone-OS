/* Francis's OS - FAT12/16/32 for the memory card (see mos_fat.h). */
#include "mos_fat.h"
#include "mos_string.h"

#define NONE 0xffffffffu
#define ENT_PER_SEC (MOS_FAT_SECTOR / 32u)
/* A directory holds at most 65,536 entries (2 MB, fatgen103). It also bounds
 * every walk of a FAT32 root whose chain loops on a damaged card. */
#define DIR_MAX_ENTRIES 65536u

static u32 rd16(const u8 *p)
{
    return (u32)p[0] | (u32)p[1] << 8;
}

static u32 rd32(const u8 *p)
{
    return rd16(p) | rd16(p + 2) << 16;
}

static void wr16(u8 *p, u32 v)
{
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
}

static void wr32(u8 *p, u32 v)
{
    wr16(p, v);
    wr16(p + 2, v >> 16);
}

/* ------------------------------------------------------------- sectors -- */

static int dev_read(mos_fat *fs, u32 lba, u8 *buf)
{
    if (fs->dev->read(fs->dev->ctx, lba, buf) != 0) {
        fs->io_error = 1;
        return -1;
    }
    return 0;
}

static int dev_write(mos_fat *fs, u32 lba, const u8 *buf)
{
    if (fs->dev->write == MOS_NULL || fs->dev->write(fs->dev->ctx, lba, buf) != 0) {
        fs->io_error = 1;
        if (lba == fs->buf_lba) {
            fs->buf_lba = NONE;         /* old or new on the card: read it again */
        }
        return -1;
    }
    if (lba == fs->buf_lba) {
        mos_memcpy(fs->buf, buf, MOS_FAT_SECTOR);   /* keep the cache true */
    }
    return 0;
}

/* The general cache: directory and file sectors. */
static u8 *buf_load(mos_fat *fs, u32 lba)
{
    if (fs->buf_lba != lba) {
        fs->buf_lba = NONE;
        if (dev_read(fs, lba, fs->buf) != 0) {
            return MOS_NULL;
        }
        fs->buf_lba = lba;
    }
    return fs->buf;
}

/* --------------------------------------------------------------- FAT -- */

static int fat_flush(mos_fat *fs)
{
    if (!fs->fat_dirty) {
        return 0;
    }
    int rc = 0;
    for (u32 k = 0; k < fs->nfats; k++) {
        if (dev_write(fs, fs->fat_lba + k * fs->fat_secs + fs->fat_lba_cached, fs->fat_buf) != 0) {
            rc = -1;
        }
    }
    fs->fat_dirty = 0;
    return rc;
}

static u8 *fat_sector(mos_fat *fs, u32 sec)
{
    if (sec >= fs->fat_secs) {
        fs->io_error = 1;
        return MOS_NULL;
    }
    if (fs->fat_lba_cached != sec) {
        if (fat_flush(fs) != 0) {
            return MOS_NULL;
        }
        fs->fat_lba_cached = NONE;
        if (dev_read(fs, fs->fat_lba + sec, fs->fat_buf) != 0) {
            return MOS_NULL;
        }
        fs->fat_lba_cached = sec;
    }
    return fs->fat_buf;
}

static int fat_byte(mos_fat *fs, u32 off)
{
    const u8 *s = fat_sector(fs, off / MOS_FAT_SECTOR);
    return s != MOS_NULL ? s[off % MOS_FAT_SECTOR] : -1;
}

static int fat_set_byte(mos_fat *fs, u32 off, u8 v)
{
    u8 *s = fat_sector(fs, off / MOS_FAT_SECTOR);
    if (s == MOS_NULL) {
        return -1;
    }
    s[off % MOS_FAT_SECTOR] = v;
    fs->fat_dirty = 1;
    return 0;
}

static u32 eoc_of(const mos_fat *fs)
{
    return fs->type == 12 ? 0xfffu : fs->type == 16 ? 0xffffu : 0x0fffffffu;
}

static int is_end(const mos_fat *fs, u32 v)
{
    /* end of chain, bad cluster, or a value that is not a cluster: stop */
    return v < 2u || v >= fs->clusters + 2u;
}

/* The FAT entry of cluster n; NONE on an I/O error. */
static u32 fat_get(mos_fat *fs, u32 n)
{
    if (fs->type == 12) {
        const u32 off = n + n / 2u;
        const int a = fat_byte(fs, off), b = fat_byte(fs, off + 1u);
        if (a < 0 || b < 0) {
            return NONE;
        }
        const u32 v = (u32)a | (u32)b << 8;
        return n & 1u ? v >> 4 : v & 0xfffu;
    }
    const u32 w = fs->type == 16 ? 2u : 4u;
    u32 v = 0;
    for (u32 i = 0; i < w; i++) {
        const int b = fat_byte(fs, n * w + i);
        if (b < 0) {
            return NONE;
        }
        v |= (u32)b << (8u * i);
    }
    return fs->type == 32 ? v & 0x0fffffffu : v;
}

static int fat_set(mos_fat *fs, u32 n, u32 v)
{
    if (fs->type == 12) {
        const u32 off = n + n / 2u;
        const int a = fat_byte(fs, off), b = fat_byte(fs, off + 1u);
        if (a < 0 || b < 0) {
            return -1;
        }
        if (n & 1u) {
            return fat_set_byte(fs, off, (u8)((a & 0x0f) | (v << 4 & 0xf0))) |
                   fat_set_byte(fs, off + 1u, (u8)(v >> 4));
        }
        return fat_set_byte(fs, off, (u8)v) |
               fat_set_byte(fs, off + 1u, (u8)((b & 0xf0) | (v >> 8 & 0x0f)));
    }
    if (fs->type == 16) {
        return fat_set_byte(fs, n * 2u, (u8)v) | fat_set_byte(fs, n * 2u + 1u, (u8)(v >> 8));
    }
    const int top = fat_byte(fs, n * 4u + 3u);    /* the 4 reserved bits stay */
    if (top < 0) {
        return -1;
    }
    v = (v & 0x0fffffffu) | ((u32)top & 0xf0u) << 24;
    for (u32 i = 0; i < 4u; i++) {
        if (fat_set_byte(fs, n * 4u + i, (u8)(v >> (8u * i))) != 0) {
            return -1;
        }
    }
    return 0;
}

static u32 cluster_lba(const mos_fat *fs, u32 c)
{
    return fs->data_lba + (c - 2u) * fs->spc;
}

/* FAT32: the free count in FSInfo becomes "unknown" before the first change,
 * so it is never wrong (fatgen103 allows 0xFFFFFFFF). */
static int fsinfo_touch(mos_fat *fs)
{
    if (fs->type != 32 || fs->fsinfo_lba == 0 || fs->fsinfo_unknown) {
        return 0;
    }
    u8 *s = buf_load(fs, fs->fsinfo_lba);
    if (s == MOS_NULL) {
        return -1;
    }
    if (rd32(s) == 0x41615252u && rd32(s + 484) == 0x61417272u) {
        u8 tmp[MOS_FAT_SECTOR];
        mos_memcpy(tmp, s, sizeof(tmp));
        wr32(tmp + 488, NONE);
        wr32(tmp + 492, NONE);
        if (dev_write(fs, fs->fsinfo_lba, tmp) != 0) {
            return -1;
        }
    }
    fs->fsinfo_unknown = 1;
    return 0;
}

static void free_chain(mos_fat *fs, u32 c)
{
    for (u32 guard = 0; c >= 2u && c < fs->clusters + 2u && guard <= fs->clusters; guard++) {
        const u32 next = fat_get(fs, c);
        if (next == NONE || fat_set(fs, c, 0) != 0) {
            return;
        }
        if (c < fs->free_hint) {
            fs->free_hint = c;
        }
        if (is_end(fs, next)) {
            return;
        }
        c = next;
    }
}

/* A chain of n clusters, each ended with end-of-chain as it is linked, so the
 * FAT is consistent at every step. MOS_FAT_ERR_FULL frees what it took. */
static int alloc_chain(mos_fat *fs, u32 n, u32 *first)
{
    *first = 0;
    u32 prev = 0, c = fs->free_hint < 2u ? 2u : fs->free_hint;
    u32 scanned = 0;
    for (u32 i = 0; i < n; i++) {
        for (;;) {
            if (scanned++ > fs->clusters + n) {   /* went all the way round */
                if (*first) {
                    free_chain(fs, *first);
                }
                *first = 0;
                return MOS_FAT_ERR_FULL;
            }
            if (c >= fs->clusters + 2u) {
                c = 2;
            }
            const u32 v = fat_get(fs, c);
            if (v == NONE) {
                if (*first) {
                    free_chain(fs, *first);
                }
                *first = 0;
                return MOS_FAT_ERR_IO;
            }
            if (v == 0) {
                break;
            }
            c++;
        }
        if (fat_set(fs, c, eoc_of(fs)) != 0 || (prev && fat_set(fs, prev, c) != 0)) {
            if (*first) {
                free_chain(fs, *first);
            }
            *first = 0;
            return MOS_FAT_ERR_IO;
        }
        if (!prev) {
            *first = c;
        }
        prev = c;
        c++;
        fs->free_hint = c;
    }
    return MOS_FAT_OK;
}

/* ---------------------------------------------------- root directory -- */

/* Sector and byte offset of root entry n. 1 past the end of the directory's
 * storage, -1 on an I/O error. */
static int dirent_at(mos_fat *fs, u32 n, u32 *lba, u32 *off)
{
    *off = (n % ENT_PER_SEC) * 32u;
    if (fs->type != 32) {
        if (n >= fs->root_secs * ENT_PER_SEC) {
            return 1;
        }
        *lba = fs->root_lba + n / ENT_PER_SEC;
        return 0;
    }
    if (n >= DIR_MAX_ENTRIES) {
        return 1;
    }
    const u32 per = fs->spc * ENT_PER_SEC;
    const u32 ci = n / per;
    u32 i = 0, c = fs->root_clus;
    if (fs->dir_c != 0 && fs->dir_ci <= ci) {
        i = fs->dir_ci;
        c = fs->dir_c;
    }
    for (; i < ci; i++) {
        const u32 next = fat_get(fs, c);
        if (next == NONE) {
            return -1;
        }
        if (is_end(fs, next)) {
            return 1;
        }
        c = next;
    }
    fs->dir_ci = ci;
    fs->dir_c = c;
    *lba = cluster_lba(fs, c) + (n % per) / ENT_PER_SEC;
    return 0;
}

static int dirent_read(mos_fat *fs, u32 n, u8 *e)
{
    u32 lba, off;
    const int rc = dirent_at(fs, n, &lba, &off);
    if (rc != 0) {
        return rc;
    }
    const u8 *s = buf_load(fs, lba);
    if (s == MOS_NULL) {
        return -1;
    }
    mos_memcpy(e, s + off, 32);
    return 0;
}

static int dirent_write(mos_fat *fs, u32 n, const u8 *e)
{
    u32 lba, off;
    if (dirent_at(fs, n, &lba, &off) != 0) {
        return -1;
    }
    const u8 *s = buf_load(fs, lba);
    if (s == MOS_NULL) {
        return -1;
    }
    u8 tmp[MOS_FAT_SECTOR];
    mos_memcpy(tmp, s, sizeof(tmp));
    mos_memcpy(tmp + off, e, 32);
    return dev_write(fs, lba, tmp);
}

/* --------------------------------------------------------------- names -- */

static u8 checksum(const u8 *sfn)
{
    u8 s = 0;
    for (int i = 0; i < 11; i++) {
        s = (u8)(((s & 1u) << 7) + (s >> 1) + sfn[i]);
    }
    return s;
}

/* Appends code point u as UTF-8; returns the new length or -1 if it does not
 * fit (with the NUL). */
static int put_utf8(char *out, int len, int cap, u32 u)
{
    u8 b[3];
    int n;
    if (u < 0x80u) {
        b[0] = (u8)u;
        n = 1;
    } else if (u < 0x800u) {
        b[0] = (u8)(0xc0u | u >> 6);
        b[1] = (u8)(0x80u | (u & 0x3fu));
        n = 2;
    } else {
        b[0] = (u8)(0xe0u | u >> 12);
        b[1] = (u8)(0x80u | (u >> 6 & 0x3fu));
        b[2] = (u8)(0x80u | (u & 0x3fu));
        n = 3;
    }
    if (len + n >= cap) {
        return -1;
    }
    for (int i = 0; i < n; i++) {
        out[len++] = (char)b[i];
    }
    out[len] = 0;
    return len;
}

/* UTF-8 to UCS-2. Returns the number of units, or -1 for bad UTF-8, a code
 * point outside the BMP, or more than max units. */
static int utf8_to_ucs2(const char *s, u16 *out, int max)
{
    int n = 0;
    const u8 *p = (const u8 *)s;
    while (*p) {
        u32 u;
        if (*p < 0x80u) {
            u = *p++;
        } else if ((*p & 0xe0u) == 0xc0u && (p[1] & 0xc0u) == 0x80u) {
            u = (u32)(*p & 0x1fu) << 6 | (p[1] & 0x3fu);
            p += 2;
            if (u < 0x80u) {
                return -1;
            }
        } else if ((*p & 0xf0u) == 0xe0u && (p[1] & 0xc0u) == 0x80u && (p[2] & 0xc0u) == 0x80u) {
            u = (u32)(*p & 0x0fu) << 12 | (u32)(p[1] & 0x3fu) << 6 | (p[2] & 0x3fu);
            p += 3;
            if (u < 0x800u || (u >= 0xd800u && u < 0xe000u)) {
                return -1;
            }
        } else {
            return -1;
        }
        if (n >= max) {
            return -1;
        }
        out[n++] = (u16)u;
    }
    return n;
}

static int lower_eq(const char *a, const char *b)
{
    for (;; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') {
            x = (char)(x - 'A' + 'a');
        }
        if (y >= 'A' && y <= 'Z') {
            y = (char)(y - 'A' + 'a');
        }
        if (x != y) {
            return 0;
        }
        if (!x) {
            return 1;
        }
    }
}

static int sfn_char_ok(u8 c)
{
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
        return 1;
    }
    const char *extra = "$%'-_@~`!(){}^#&";
    for (; *extra; extra++) {
        if ((u8)*extra == c) {
            return 1;
        }
    }
    return 0;
}

/* The short name shown for an entry without a long name. */
static void sfn_to_name(const u8 *e, char *out, int cap)
{
    int len = 0;
    out[0] = 0;
    for (int part = 0; part < 2; part++) {
        const int from = part ? 8 : 0, to = part ? 11 : 8;
        int end = to;
        while (end > from && e[end - 1] == ' ') {
            end--;
        }
        if (part && end > from) {
            len = put_utf8(out, len, cap, '.');
        }
        const int lower = e[12] & (part ? 0x10 : 0x08);
        for (int i = from; i < end && len >= 0; i++) {
            u8 c = e[i];
            if (i == 0 && c == 0x05) {
                c = 0xe5;
            }
            if (c >= 0x80u) {
                c = '_';            /* an OEM code page character */
            } else if (lower && c >= 'A' && c <= 'Z') {
                c = (u8)(c - 'A' + 'a');
            }
            len = put_utf8(out, len, cap, c);
        }
        if (len < 0) {
            out[0] = 0;
            return;
        }
    }
}

/* 1 when an entry with this short name exists in the root. -1 on error. */
static int sfn_taken(mos_fat *fs, const u8 *sfn)
{
    u8 e[32];
    for (u32 n = 0;; n++) {
        const int rc = dirent_read(fs, n, e);
        if (rc < 0) {
            return -1;
        }
        if (rc > 0 || e[0] == 0) {
            return 0;
        }
        if (e[0] != 0xe5 && (e[11] & 0x3f) != 0x0f && mos_memcmp(e, sfn, 11) == 0) {
            return 1;
        }
    }
}

/* Short name for `name`. *need_lfn = 0 when name is itself a plain upper-case
 * 8.3 name. MOS_FAT_OK, or an error. */
static int make_sfn(mos_fat *fs, const char *name, u8 *sfn, int *need_lfn)
{
    mos_memset(sfn, ' ', 11);
    const int len = (int)mos_strlen(name);
    int dot = -1;
    for (int i = 0; i < len; i++) {
        if (name[i] == '.') {
            dot = i;
        }
    }
    const int base_len = dot < 0 ? len : dot, ext_len = dot < 0 ? 0 : len - dot - 1;
    int plain = base_len >= 1 && base_len <= 8 && ext_len <= 3 && name[0] != '.';
    for (int i = 0; i < len && plain; i++) {
        if (i != dot && !sfn_char_ok((u8)name[i])) {
            plain = 0;
        }
    }
    if (plain) {
        for (int i = 0; i < base_len; i++) {
            sfn[i] = (u8)name[i];
        }
        for (int i = 0; i < ext_len; i++) {
            sfn[8 + i] = (u8)name[dot + 1 + i];
        }
        const int t = sfn_taken(fs, sfn);
        if (t < 0) {
            return MOS_FAT_ERR_IO;
        }
        if (!t) {
            *need_lfn = 0;
            return MOS_FAT_OK;
        }
        mos_memset(sfn, ' ', 11);
    }
    *need_lfn = 1;
    /* basis name: upper case, no spaces or leading dots, others become '_' */
    u8 base[8], ext[3];
    int nb = 0, ne = 0;
    for (int i = 0, lead = 1; i < base_len && nb < 6; i++) {
        u8 c = (u8)name[i];
        if (c == ' ' || (c == '.' && lead)) {
            continue;
        }
        lead = 0;
        if ((c & 0xc0u) == 0x80u) {
            continue;                   /* the rest of a UTF-8 sequence */
        }
        if (c >= 'a' && c <= 'z') {
            c = (u8)(c - 'a' + 'A');
        }
        base[nb++] = sfn_char_ok(c) ? c : '_';
    }
    for (int i = dot + 1; dot >= 0 && i < len && ne < 3; i++) {
        u8 c = (u8)name[i];
        if (c == ' ' || (c & 0xc0u) == 0x80u) {
            continue;
        }
        if (c >= 'a' && c <= 'z') {
            c = (u8)(c - 'a' + 'A');
        }
        ext[ne++] = sfn_char_ok(c) ? c : '_';
    }
    if (nb == 0) {
        base[nb++] = '_';
    }
    for (int i = 0; i < ne; i++) {
        sfn[8 + i] = ext[i];
    }
    for (u32 tail = 1; tail < 1000000u; tail++) {
        char digits[8];
        int nd = 0;
        for (u32 t = tail; t; t /= 10u) {
            digits[nd++] = (char)('0' + t % 10u);
        }
        const int keep = nb < 8 - 1 - nd ? nb : 8 - 1 - nd;
        mos_memset(sfn, ' ', 8);
        for (int i = 0; i < keep; i++) {
            sfn[i] = base[i];
        }
        sfn[keep] = '~';
        for (int i = 0; i < nd; i++) {
            sfn[keep + 1 + i] = (u8)digits[nd - 1 - i];
        }
        const int t = sfn_taken(fs, sfn);
        if (t < 0) {
            return MOS_FAT_ERR_IO;
        }
        if (!t) {
            return MOS_FAT_OK;
        }
    }
    return MOS_FAT_ERR_FULL;
}

/* ------------------------------------------------------------- listing -- */

/* Calls visit for every file of the root, in order, until it returns 1. A
 * name the OS cannot hold is passed as "". Returns 1 when stopped by visit, 0
 * at the end, or a negative error. */
typedef int (*root_visit)(mos_fat *fs, const mos_fat_file *f, void *arg);

static int scan_root(mos_fat *fs, root_visit visit, void *arg)
{
    u16 units[20 * 13 + 1];
    int lfn_n = 0, lfn_next = 0;    /* entries in the long name; next ord wanted */
    u8 lfn_chk = 0;
    u8 e[32];
    for (u32 n = 0;; n++) {
        const int rc = dirent_read(fs, n, e);
        if (rc < 0) {
            return MOS_FAT_ERR_IO;
        }
        if (rc > 0 || e[0] == 0) {
            return 0;
        }
        if (e[0] == 0xe5) {
            lfn_next = 0;
            continue;
        }
        if ((e[11] & 0x3f) == 0x0f) {
            const int ord = e[0] & 0x3f;
            if ((e[0] & 0x40) && ord >= 1 && ord <= 20) {
                lfn_n = ord;
                lfn_chk = e[13];
                for (int i = 0; i < (int)(sizeof(units) / sizeof(units[0])); i++) {
                    units[i] = 0;
                }
            } else if (!(lfn_next != 0 && ord == lfn_next && e[13] == lfn_chk)) {
                lfn_next = 0;
                continue;
            }
            u16 *u = units + (ord - 1) * 13;
            for (int i = 0; i < 5; i++) {
                u[i] = (u16)rd16(e + 1 + 2 * i);
            }
            for (int i = 0; i < 6; i++) {
                u[5 + i] = (u16)rd16(e + 14 + 2 * i);
            }
            for (int i = 0; i < 2; i++) {
                u[11 + i] = (u16)rd16(e + 28 + 2 * i);
            }
            lfn_next = ord - 1;
            if (lfn_next == 0) {
                lfn_next = -1;          /* complete: waits for its short entry */
            }
            continue;
        }
        const int have_lfn = lfn_next == -1 && checksum(e) == lfn_chk;
        lfn_next = 0;
        if (e[11] & 0x18) {
            continue;                   /* volume label or folder */
        }
        mos_fat_file file, *f = &file;
        int len = 0;
        f->name[0] = 0;
        if (have_lfn) {
            for (int i = 0; i < lfn_n * 13 && units[i] != 0 && len >= 0; i++) {
                const u32 u = units[i];
                len = put_utf8(f->name, len, MOS_SD_NAME_LEN,
                               u >= 0xd800u && u < 0xe000u ? '?' : u);
            }
        } else {
            sfn_to_name(e, f->name, MOS_SD_NAME_LEN);
        }
        if (len < 0) {
            f->name[0] = 0;             /* name too long for the OS */
        }
        f->size = rd32(e + 28);
        f->first = rd16(e + 26) | (fs->type == 32 ? rd16(e + 20) << 16 : 0u);
        f->slot = n;
        f->lfn = (u8)(have_lfn ? lfn_n : 0);
        f->attr = e[11];
        if (visit(fs, f, arg)) {
            return 1;
        }
    }
}

/* Lists a file. When the list is full the OS's own files (".state",
 * ".shortcuts") still get in, in place of the last ordinary one. */
static int visit_list(mos_fat *fs, const mos_fat_file *f, void *arg)
{
    (void)arg;
    if (f->name[0] == 0) {
        fs->skipped++;
        return 0;
    }
    if (fs->count < MOS_FAT_MAX_FILES) {
        fs->files[fs->count++] = *f;
        return 0;
    }
    fs->skipped++;
    for (int i = fs->count - 1; f->name[0] == '.' && i >= 0; i--) {
        if (fs->files[i].name[0] != '.') {
            fs->files[i] = *f;
            break;
        }
    }
    return 0;
}

int mos_fat_rescan(mos_fat *fs)
{
    if (fs == MOS_NULL || fs->type == 0) {
        return MOS_FAT_ERR_FS;
    }
    fs->count = 0;
    fs->skipped = 0;
    fs->cur_file = -1;
    return scan_root(fs, visit_list, MOS_NULL) < 0 ? MOS_FAT_ERR_IO : MOS_FAT_OK;
}

int mos_fat_find(mos_fat *fs, const char *name)
{
    if (fs == MOS_NULL || fs->type == 0 || name == MOS_NULL) {
        return -1;
    }
    for (int i = 0; i < fs->count; i++) {
        if (lower_eq(fs->files[i].name, name)) {
            return i;
        }
    }
    return -1;
}

typedef struct {
    const char *name;
    mos_fat_file *out;
} name_query;

static int visit_name(mos_fat *fs, const mos_fat_file *f, void *arg)
{
    const name_query *q = (const name_query *)arg;
    (void)fs;
    if (f->name[0] == 0 || !lower_eq(f->name, q->name)) {
        return 0;
    }
    *q->out = *f;
    return 1;
}

/* The file called name, listed or not (a card can hold more than the list).
 * 1 found, 0 not there, or a negative error. */
static int locate(mos_fat *fs, const char *name, mos_fat_file *out)
{
    const int idx = mos_fat_find(fs, name);
    if (idx >= 0) {
        *out = fs->files[idx];
        return 1;
    }
    name_query q = {name, out};
    return fs->skipped != 0 ? scan_root(fs, visit_name, &q) : 0;
}

/* --------------------------------------------------------------- mount -- */

static int looks_like_bpb(const u8 *b)
{
    if (b[0] != 0xeb && b[0] != 0xe9) {
        return 0;
    }
    const u32 bps = rd16(b + 11), spc = b[13], rsvd = rd16(b + 14), nfats = b[16];
    return bps == MOS_FAT_SECTOR && spc != 0 && (spc & (spc - 1u)) == 0 && rsvd >= 1 &&
           (nfats == 1 || nfats == 2);
}

int mos_fat_mount(mos_fat *fs, const mos_blockdev *dev)
{
    if (fs == MOS_NULL || dev == MOS_NULL || dev->read == MOS_NULL) {
        return MOS_FAT_ERR_FS;
    }
    mos_memset(fs, 0, sizeof(*fs));
    fs->dev = dev;
    fs->buf_lba = NONE;
    fs->fat_lba_cached = NONE;
    fs->cur_file = -1;
    fs->date = (u16)((2026 - 1980) << 9 | 1 << 5 | 1);
    u8 *s = buf_load(fs, 0);
    if (s == MOS_NULL) {
        return fs->last_error = MOS_FAT_ERR_IO;
    }
    u32 part = 0;
    if (!looks_like_bpb(s)) {
        if (s[510] != 0x55 || s[511] != 0xaa) {
            return fs->last_error = MOS_FAT_ERR_FS;
        }
        /* MBR: the first FAT partition, else the first partition at all */
        u32 any = 0;
        for (int i = 0; i < 4; i++) {
            const u8 *p = s + 446 + 16 * i;
            const u32 start = rd32(p + 8);
            const u8 t = p[4];
            if (start == 0 || t == 0) {
                continue;
            }
            if (!any) {
                any = start;
            }
            if (t == 0x01 || t == 0x04 || t == 0x06 || t == 0x0b || t == 0x0c || t == 0x0e) {
                part = start;
                break;
            }
        }
        if (!part) {
            part = any;
        }
        if (!part || (s = buf_load(fs, part)) == MOS_NULL || !looks_like_bpb(s)) {
            return fs->last_error = s == MOS_NULL ? MOS_FAT_ERR_IO : MOS_FAT_ERR_FS;
        }
    }
    const u32 spc = s[13], rsvd = rd16(s + 14), nfats = s[16], root_ents = rd16(s + 17);
    const u32 total = rd16(s + 19) ? rd16(s + 19) : rd32(s + 32);
    const u32 fat_secs = rd16(s + 22) ? rd16(s + 22) : rd32(s + 36);
    const u32 root_secs = (root_ents * 32u + MOS_FAT_SECTOR - 1u) / MOS_FAT_SECTOR;
    /* compared without sums that could wrap round on a damaged boot sector */
    if (fat_secs == 0 || total <= rsvd || fat_secs > (total - rsvd) / nfats ||
        root_secs >= total - rsvd - nfats * fat_secs || part > NONE - total) {
        return fs->last_error = MOS_FAT_ERR_FS;
    }
    const u32 meta = rsvd + nfats * fat_secs + root_secs;
    const u32 clusters = (total - meta) / spc;
    if (clusters > 0x0ffffff5u) {           /* more than FAT32 can number */
        return fs->last_error = MOS_FAT_ERR_FS;
    }
    const int type = clusters < 4085u ? 12 : clusters < 65525u ? 16 : 32;
    /* the FAT must have an entry for every cluster */
    const u32 need = type == 12 ? (clusters + 2u) * 3u / 2u + 1u : (clusters + 2u) * (u32)(type / 8);
    if ((need + MOS_FAT_SECTOR - 1u) / MOS_FAT_SECTOR > fat_secs ||
        (type == 32) != (root_ents == 0)) {
        return fs->last_error = MOS_FAT_ERR_FS;
    }
    fs->part_lba = part;
    fs->spc = spc;
    fs->nfats = nfats;
    fs->fat_secs = fat_secs;
    fs->fat_lba = part + rsvd;
    fs->root_lba = fs->fat_lba + nfats * fat_secs;
    fs->root_secs = root_secs;
    fs->data_lba = fs->root_lba + root_secs;
    fs->clusters = clusters;
    fs->type = type;
    fs->free_hint = 2;
    if (type == 32) {
        fs->root_clus = rd32(s + 44);
        const u32 fsi = rd16(s + 48);
        fs->fsinfo_lba = fsi != 0 && fsi != 0xffffu && fsi < rsvd ? part + fsi : 0;
        if (fs->root_clus < 2u || fs->root_clus >= clusters + 2u) {
            fs->type = 0;
            return fs->last_error = MOS_FAT_ERR_FS;
        }
        /* BPB_ExtFlags bit 7: mirroring off, only the copy in bits 0..3 is
         * current. BPB_FSVer other than 0:0 must not be mounted. */
        const u32 ext = rd16(s + 40), active = ext & 0x0fu;
        if (rd16(s + 42) != 0 || ((ext & 0x80u) && active >= nfats)) {
            fs->type = 0;
            return fs->last_error = MOS_FAT_ERR_FS;
        }
        if (ext & 0x80u) {
            fs->fat_lba += active * fat_secs;
            fs->nfats = 1;
        }
    }
    const int rc = mos_fat_rescan(fs);
    if (rc != MOS_FAT_OK) {
        fs->type = 0;
    }
    return fs->last_error = rc;
}

void mos_fat_set_clock(mos_fat *fs, int year, int month, int day, int hour, int minute,
                       int second)
{
    if (fs == MOS_NULL || year < 1980 || year > 2107 || month < 1 || month > 12 || day < 1 ||
        day > 31) {
        return;
    }
    fs->date = (u16)((year - 1980) << 9 | month << 5 | day);
    fs->time = (u16)(hour << 11 | minute << 5 | second / 2);
}

/* ---------------------------------------------------------------- read -- */

int mos_fat_read(mos_fat *fs, const char *name, u32 off, u8 *dst, u32 len)
{
    const int idx = mos_fat_find(fs, name);
    if (idx < 0) {
        return -1;
    }
    const mos_fat_file *f = &fs->files[idx];
    if (off >= f->size || len == 0) {
        return 0;
    }
    if (len > f->size - off) {
        len = f->size - off;
    }
    if (len > 0x7fffffffu) {
        len = 0x7fffffffu;
    }
    const u32 csize = fs->spc * MOS_FAT_SECTOR;
    u32 ci = off / csize;
    u32 i = 0, c = f->first;
    if (fs->cur_file == idx && fs->cur_index <= ci) {
        i = fs->cur_index;
        c = fs->cur_cluster;
    }
    for (; i < ci; i++) {
        c = fat_get(fs, c);
        if (c == NONE || is_end(fs, c)) {
            return -1;
        }
    }
    u32 done = 0;
    while (done < len) {
        if (is_end(fs, c)) {
            break;
        }
        fs->cur_file = idx;
        fs->cur_index = ci;
        fs->cur_cluster = c;
        const u32 in = (off + done) % csize;
        const u32 sec = in / MOS_FAT_SECTOR, at = in % MOS_FAT_SECTOR;
        const u8 *s = buf_load(fs, cluster_lba(fs, c) + sec);
        if (s == MOS_NULL) {
            return done ? (int)done : -1;
        }
        u32 n = MOS_FAT_SECTOR - at;
        if (n > len - done) {
            n = len - done;
        }
        mos_memcpy(dst + done, s + at, n);
        done += n;
        if ((off + done) % csize == 0 && done < len) {
            c = fat_get(fs, c);
            ci++;
            if (c == NONE) {
                break;
            }
        }
    }
    return (int)done;
}

/* --------------------------------------------------------------- write -- */

static int writable(const mos_fat *fs)
{
    return fs != MOS_NULL && fs->type != 0 && fs->dev->write != MOS_NULL;
}

/* Writes len bytes into the chain from `first` (already long enough). */
static int write_data(mos_fat *fs, u32 first, const u8 *src, u32 len)
{
    u8 tmp[MOS_FAT_SECTOR];
    u32 c = first, done = 0;
    while (done < len) {
        for (u32 s = 0; s < fs->spc && done < len; s++) {
            const u8 *p = src + done;
            u32 n = MOS_FAT_SECTOR;
            if (len - done < MOS_FAT_SECTOR) {
                n = len - done;
                mos_memset(tmp, 0, sizeof(tmp));
                mos_memcpy(tmp, p, n);
                p = tmp;
            }
            if (dev_write(fs, cluster_lba(fs, c) + s, p) != 0) {
                return MOS_FAT_ERR_IO;
            }
            done += n;
        }
        if (done < len) {
            c = fat_get(fs, c);
            if (c == NONE || is_end(fs, c)) {
                return MOS_FAT_ERR_IO;
            }
        }
    }
    return MOS_FAT_OK;
}

static int zero_cluster(mos_fat *fs, u32 c)
{
    u8 z[MOS_FAT_SECTOR];
    mos_memset(z, 0, sizeof(z));
    for (u32 s = 0; s < fs->spc; s++) {
        if (dev_write(fs, cluster_lba(fs, c) + s, z) != 0) {
            return MOS_FAT_ERR_IO;
        }
    }
    return MOS_FAT_OK;
}

/* Directory entries of one file are always written inside one sector, so a
 * create, a rename or a delete is a single sector write: a power cut leaves
 * the old state or the new one, never half a long name. */

/* k consecutive free entries in the root, within one sector. *zero gets the
 * first never-used (0x00) entry, which ends the directory for readers. On
 * FAT32 the root grows by a zeroed cluster when there is no room. */
static int find_slots(mos_fat *fs, u32 k, u32 *at, u32 *zero)
{
    for (int pass = 0; pass < 2; pass++) {
        u32 run = 0;
        u8 e[32];
        *zero = NONE;
        for (u32 n = 0;; n++) {
            const int rc = dirent_read(fs, n, e);
            if (rc < 0) {
                return MOS_FAT_ERR_IO;
            }
            if (rc > 0) {
                break;
            }
            if (n % ENT_PER_SEC == 0) {
                run = 0;                /* a run never crosses a sector */
            }
            if (e[0] == 0 && *zero == NONE) {
                *zero = n;
            }
            run = e[0] == 0 || e[0] == 0xe5 ? run + 1u : 0u;
            if (run == k) {
                *at = n + 1u - k;
                return MOS_FAT_OK;
            }
        }
        if (fs->type != 32 || pass) {
            return MOS_FAT_ERR_FULL;
        }
        /* FAT32: one more cluster at the end of the root chain */
        u32 last = fs->root_clus, guard = 0;
        for (;;) {
            const u32 next = fat_get(fs, last);
            if (next == NONE) {
                return MOS_FAT_ERR_IO;
            }
            if (++guard * fs->spc * ENT_PER_SEC >= DIR_MAX_ENTRIES) {
                return MOS_FAT_ERR_FULL;    /* as big as a directory gets, or a loop */
            }
            if (is_end(fs, next)) {
                break;
            }
            last = next;
        }
        u32 c;
        int rc = alloc_chain(fs, 1, &c);
        if (rc != MOS_FAT_OK) {
            return rc;
        }
        if ((rc = zero_cluster(fs, c)) != MOS_FAT_OK) {
            free_chain(fs, c);
            return rc;
        }
        if (fat_set(fs, last, c) != 0 || fat_flush(fs) != 0) {
            return MOS_FAT_ERR_IO;
        }
        fs->dir_c = 0;
    }
    return MOS_FAT_ERR_FULL;
}

/* The entries for `name`: long-name parts (highest first), then the short
 * entry, whose bytes 11..31 come from `proto` (attributes, times, cluster,
 * size). Returns how many (1..6), or a negative error. */
static int build_entries(mos_fat *fs, const char *name, const u8 *proto, u8 *ents)
{
    for (const u8 *p = (const u8 *)name; *p; p++) {
        /* characters no FAT name may hold (fatgen103, long names) */
        if (*p < 0x20u || *p == 0x7fu || *p == '"' || *p == '*' || *p == '/' || *p == ':' ||
            *p == '<' || *p == '>' || *p == '?' || *p == '\\' || *p == '|') {
            return MOS_FAT_ERR_NAME;
        }
    }
    u16 units[5 * 13];
    const int nu = utf8_to_ucs2(name, units, (int)(sizeof(units) / sizeof(units[0])));
    if (nu <= 0) {
        return MOS_FAT_ERR_NAME;
    }
    u8 sfn[11];
    int need_lfn;
    const int rc = make_sfn(fs, name, sfn, &need_lfn);
    if (rc != MOS_FAT_OK) {
        return rc;
    }
    const u32 nl = need_lfn ? ((u32)nu + 12u) / 13u : 0u;
    const u8 chk = checksum(sfn);
    for (u32 k = 0; k < nl; k++) {
        u8 *e = ents + 32u * k;
        const u32 ord = nl - k;
        mos_memset(e, 0, 32);
        e[0] = (u8)(ord | (k == 0 ? 0x40u : 0u));
        e[11] = 0x0f;
        e[13] = chk;
        for (int i = 0; i < 13; i++) {
            const int ui = (int)(ord - 1u) * 13 + i;
            const u32 v = ui < nu ? units[ui] : ui == nu ? 0u : 0xffffu;
            u8 *q = i < 5 ? e + 1 + 2 * i : i < 11 ? e + 14 + 2 * (i - 5) : e + 28 + 2 * (i - 11);
            wr16(q, v);
        }
    }
    u8 *e = ents + 32u * nl;
    mos_memcpy(e, sfn, 11);
    mos_memcpy(e + 11, proto + 11, 21);
    if (sfn[0] == 0xe5) {
        e[0] = 0x05;
    }
    return (int)nl + 1;
}

/* Marks the never-used entries [from, to) as deleted, so entries written at
 * `to` are not hidden behind a 0x00 that ends the directory. Harmless if cut
 * short: these entries were free either way. Stops at the sector of `to`,
 * which the caller writes itself. */
static int unzero_before(mos_fat *fs, u32 from, u32 to)
{
    const u32 stop = to - to % ENT_PER_SEC;
    for (u32 n = from; n < stop; n = n - n % ENT_PER_SEC + ENT_PER_SEC) {
        u32 lba, off;
        if (dirent_at(fs, n, &lba, &off) != 0) {
            return MOS_FAT_ERR_IO;
        }
        const u8 *s = buf_load(fs, lba);
        if (s == MOS_NULL) {
            return MOS_FAT_ERR_IO;
        }
        u8 tmp[MOS_FAT_SECTOR];
        mos_memcpy(tmp, s, sizeof(tmp));
        for (u32 i = off / 32u; i < ENT_PER_SEC; i++) {
            if (tmp[i * 32u] == 0) {
                tmp[i * 32u] = 0xe5;
            }
        }
        if (dev_write(fs, lba, tmp) != 0) {
            return MOS_FAT_ERR_IO;
        }
    }
    return MOS_FAT_OK;
}

/* One sector write: the k entries at `at`; inside that sector, entries in
 * [del_lo, del_hi] are marked deleted and never-used ones before `at` too. */
static int write_sector_entries(mos_fat *fs, u32 at, const u8 *ents, u32 k, u32 del_lo,
                                u32 del_hi)
{
    u32 lba, off;
    if (dirent_at(fs, at, &lba, &off) != 0) {
        return MOS_FAT_ERR_IO;
    }
    const u8 *s = buf_load(fs, lba);
    if (s == MOS_NULL) {
        return MOS_FAT_ERR_IO;
    }
    u8 tmp[MOS_FAT_SECTOR];
    mos_memcpy(tmp, s, sizeof(tmp));
    const u32 base = at - at % ENT_PER_SEC;
    for (u32 i = 0; i < ENT_PER_SEC; i++) {
        const u32 n = base + i;
        if ((n >= del_lo && n <= del_hi) || (n < at && tmp[i * 32u] == 0)) {
            tmp[i * 32u] = 0xe5;
        }
    }
    mos_memcpy(tmp + off, ents, 32u * k);
    return dev_write(fs, lba, tmp) == 0 ? MOS_FAT_OK : MOS_FAT_ERR_IO;
}

static int add_entries(mos_fat *fs, const char *name, const u8 *proto)
{
    u8 ents[6 * 32];
    const int k = build_entries(fs, name, proto, ents);
    if (k < 0) {
        return k;
    }
    u32 at, zero;
    int rc = find_slots(fs, (u32)k, &at, &zero);
    if (rc == MOS_FAT_OK && zero != NONE && zero < at) {
        rc = unzero_before(fs, zero, at);
    }
    if (rc != MOS_FAT_OK) {
        return rc;
    }
    return write_sector_entries(fs, at, ents, (u32)k, NONE, 0);
}

/* Deletes a file's entries: one write when they share a sector (always for
 * files this driver made). Entries a PC spread over two sectors are deleted
 * from the short entry's sector backwards, so a cut leaves at most an
 * orphaned long-name part, which every FAT reader ignores. */
static int delete_entries(mos_fat *fs, const mos_fat_file *f)
{
    const u32 lo = f->slot - f->lfn;
    u32 n = f->slot;
    for (;;) {
        u32 lba, off;
        if (dirent_at(fs, n, &lba, &off) != 0) {
            return MOS_FAT_ERR_IO;
        }
        const u8 *s = buf_load(fs, lba);
        if (s == MOS_NULL) {
            return MOS_FAT_ERR_IO;
        }
        u8 tmp[MOS_FAT_SECTOR];
        mos_memcpy(tmp, s, sizeof(tmp));
        const u32 first = n - n % ENT_PER_SEC;
        for (u32 m = first > lo ? first : lo; m <= n; m++) {
            tmp[(m % ENT_PER_SEC) * 32u] = 0xe5;
        }
        if (dev_write(fs, lba, tmp) != 0) {
            return MOS_FAT_ERR_IO;
        }
        if (first <= lo) {
            return MOS_FAT_OK;
        }
        n = first - 1u;
    }
}

/* After a rename cut short (see mos_fat_rename) two names can share the data:
 * then the clusters stay with the other name. */
static int visit_shared(mos_fat *fs, const mos_fat_file *f, void *arg)
{
    const mos_fat_file *mine = (const mos_fat_file *)arg;
    (void)fs;
    return f->first == mine->first && f->slot != mine->slot;
}

/* 1 also when the root cannot be read: then nothing is freed. */
static int chain_shared(mos_fat *fs, const mos_fat_file *mine)
{
    mos_fat_file f = *mine;
    return scan_root(fs, visit_shared, &f) != 0;
}

static int finish(mos_fat *fs, int rc)
{
    if (fat_flush(fs) != 0 && rc == MOS_FAT_OK) {
        rc = MOS_FAT_ERR_IO;
    }
    const int r2 = mos_fat_rescan(fs);
    if (rc == MOS_FAT_OK && r2 != MOS_FAT_OK) {
        rc = r2;
    }
    return fs->last_error = rc;
}

int mos_fat_write(mos_fat *fs, const char *name, const u8 *src, u32 len)
{
    if (!writable(fs)) {
        return MOS_FAT_ERR_RO;
    }
    if (name == MOS_NULL || (src == MOS_NULL && len != 0)) {
        return MOS_FAT_ERR_NAME;
    }
    const u32 nlen = mos_strlen(name);
    if (nlen == 0 || nlen >= MOS_SD_NAME_LEN || name[nlen - 1] == ' ' || name[nlen - 1] == '.') {
        return MOS_FAT_ERR_NAME;
    }
    if (fsinfo_touch(fs) != 0) {
        return finish(fs, MOS_FAT_ERR_IO);
    }
    const u32 csize = fs->spc * MOS_FAT_SECTOR;
    const u32 need = (len + csize - 1u) / csize;
    u32 first = 0;
    int rc = alloc_chain(fs, need, &first);
    if (rc == MOS_FAT_OK && need) {
        rc = write_data(fs, first, src, len);
    }
    if (rc == MOS_FAT_OK) {
        rc = fat_flush(fs) == 0 ? MOS_FAT_OK : MOS_FAT_ERR_IO;  /* chain on disk first */
    }
    if (rc != MOS_FAT_OK) {
        if (first) {
            free_chain(fs, first);
        }
        return finish(fs, rc);
    }
    u8 e[32];
    mos_fat_file f;
    const int there = locate(fs, name, &f);
    if (there < 0) {
        free_chain(fs, first);
        return finish(fs, MOS_FAT_ERR_IO);
    }
    if (there) {
        /* replace: the existing short entry now points at the new data */
        if (dirent_read(fs, f.slot, e) != 0) {
            free_chain(fs, first);
            return finish(fs, MOS_FAT_ERR_IO);
        }
        wr16(e + 20, fs->type == 32 ? first >> 16 : 0u);
        wr16(e + 26, first & 0xffffu);
        wr32(e + 28, len);
        wr16(e + 22, fs->time);
        wr16(e + 24, fs->date);
        wr16(e + 18, fs->date);
        e[11] |= 0x20;                  /* archive */
        if (dirent_write(fs, f.slot, e) != 0) {
            /* The entry may have reached the card all the same, so neither
             * chain is freed: lost clusters are harmless, a file pointing at
             * free ones is not. */
            return finish(fs, MOS_FAT_ERR_IO);
        }
        if (f.first && !chain_shared(fs, &f)) {
            free_chain(fs, f.first);
        }
        return finish(fs, MOS_FAT_OK);
    }
    mos_memset(e, 0, sizeof(e));
    e[11] = 0x20;
    wr16(e + 14, fs->time);
    wr16(e + 16, fs->date);
    wr16(e + 18, fs->date);
    wr16(e + 20, fs->type == 32 ? first >> 16 : 0u);
    wr16(e + 22, fs->time);
    wr16(e + 24, fs->date);
    wr16(e + 26, first & 0xffffu);
    wr32(e + 28, len);
    rc = add_entries(fs, name, e);
    if (rc != MOS_FAT_OK && rc != MOS_FAT_ERR_IO && first) {
        free_chain(fs, first);          /* after an I/O error: kept, as above */
    }
    return finish(fs, rc);
}

int mos_fat_remove(mos_fat *fs, const char *name)
{
    if (!writable(fs)) {
        return MOS_FAT_ERR_RO;
    }
    const int idx = mos_fat_find(fs, name);
    if (idx < 0) {
        return MOS_FAT_ERR_NAME;
    }
    const mos_fat_file f = fs->files[idx];
    if (fsinfo_touch(fs) != 0) {
        return finish(fs, MOS_FAT_ERR_IO);
    }
    int rc = delete_entries(fs, &f);
    if (rc == MOS_FAT_OK && f.first && !chain_shared(fs, &f)) {
        free_chain(fs, f.first);
    }
    return finish(fs, rc);
}

int mos_fat_rename(mos_fat *fs, const char *from, const char *to)
{
    if (!writable(fs)) {
        return MOS_FAT_ERR_RO;
    }
    const int idx = mos_fat_find(fs, from);
    const u32 tlen = to != MOS_NULL ? mos_strlen(to) : 0u;
    if (idx < 0 || tlen == 0 || tlen >= MOS_SD_NAME_LEN || to[tlen - 1] == ' ' ||
        to[tlen - 1] == '.') {
        return MOS_FAT_ERR_NAME;
    }
    const mos_fat_file f = fs->files[idx];
    mos_fat_file clash;
    const int there = locate(fs, to, &clash);
    if (there != 0 && (there < 0 || clash.slot != f.slot)) {    /* itself: a case change */
        return there < 0 ? MOS_FAT_ERR_IO : MOS_FAT_ERR_NAME;
    }
    u8 e[32];
    if (dirent_read(fs, f.slot, e) != 0) {
        return finish(fs, MOS_FAT_ERR_IO);
    }
    e[12] = 0;                          /* the case flags belonged to the old name */
    u8 ents[6 * 32];
    const int k = build_entries(fs, to, e, ents);
    if (k < 0) {
        return finish(fs, k);
    }
    const u32 lo = f.slot - f.lfn, base = f.slot - f.slot % ENT_PER_SEC;
    if (lo >= base) {
        /* Old entries in one sector: put the new ones in the same sector,
         * on free or old places, and do it all in one write. Old entries are
         * live, so no never-used entry can come before them. */
        u32 lba, off;
        if (dirent_at(fs, f.slot, &lba, &off) != 0) {
            return finish(fs, MOS_FAT_ERR_IO);
        }
        const u8 *s = buf_load(fs, lba);
        if (s == MOS_NULL) {
            return finish(fs, MOS_FAT_ERR_IO);
        }
        u32 run = 0;
        for (u32 i = 0; i < ENT_PER_SEC; i++) {
            const u32 n = base + i;
            const u8 b0 = s[i * 32u];
            run = (b0 == 0 || b0 == 0xe5 || (n >= lo && n <= f.slot)) ? run + 1u : 0u;
            if (run == (u32)k) {
                return finish(fs, write_sector_entries(fs, n + 1u - (u32)k, ents, (u32)k, lo,
                                                       f.slot));
            }
        }
    }
    /* No room there: new entries first (one write), then the old ones. A cut
     * in between leaves two names for the same data, which chkdsk/fsck
     * report as cross-linked; it is the only case that can. */
    u32 at, zero;
    int rc = find_slots(fs, (u32)k, &at, &zero);
    if (rc == MOS_FAT_OK && zero != NONE && zero < at) {
        rc = unzero_before(fs, zero, at);
    }
    if (rc == MOS_FAT_OK) {
        rc = write_sector_entries(fs, at, ents, (u32)k, NONE, 0);
    }
    if (rc == MOS_FAT_OK) {
        rc = delete_entries(fs, &f);
    }
    return finish(fs, rc);
}

u32 mos_fat_free_clusters(mos_fat *fs)
{
    u32 n = 0;
    if (fs == MOS_NULL || fs->type == 0) {
        return 0;
    }
    for (u32 c = 2; c < fs->clusters + 2u; c++) {
        const u32 v = fat_get(fs, c);
        if (v == NONE) {
            break;
        }
        n += v == 0;
    }
    return n;
}

u32 mos_fat_cluster_bytes(const mos_fat *fs)
{
    return fs != MOS_NULL ? fs->spc * MOS_FAT_SECTOR : 0u;
}

/* ------------------------------------------------------- mos_sd ops -- */

static int op_present(void *ctx)
{
    return ((const mos_fat *)ctx)->type != 0;
}

static int op_count(void *ctx)
{
    return ((const mos_fat *)ctx)->count;
}

static int op_entry(void *ctx, int index, char *name, int cap, u32 *size)
{
    const mos_fat *fs = (const mos_fat *)ctx;
    if (index < 0 || index >= fs->count) {
        return 0;
    }
    if (name != MOS_NULL && cap > 0) {
        mos_strlcpy(name, fs->files[index].name, (size_t)cap);
    }
    if (size != MOS_NULL) {
        *size = fs->files[index].size;
    }
    return 1;
}

static int op_read(void *ctx, const char *name, u32 off, u8 *dst, u32 len)
{
    return mos_fat_read((mos_fat *)ctx, name, off, dst, len);
}

static int op_write(void *ctx, const char *name, const u8 *src, u32 len)
{
    return mos_fat_write((mos_fat *)ctx, name, src, len) == MOS_FAT_OK ? 0 : -1;
}

static int op_remove(void *ctx, const char *name)
{
    return mos_fat_remove((mos_fat *)ctx, name) == MOS_FAT_OK ? 0 : -1;
}

static int op_rename(void *ctx, const char *from, const char *to)
{
    return mos_fat_rename((mos_fat *)ctx, from, to) == MOS_FAT_OK ? 0 : -1;
}

static const mos_sd_ops k_ops_rw = {op_present, op_count, op_entry, op_read,
                                    op_write,   op_remove, op_rename};
static const mos_sd_ops k_ops_ro = {op_present, op_count, op_entry, op_read,
                                    MOS_NULL,   MOS_NULL,  MOS_NULL};

const mos_sd_ops *mos_fat_sd_ops(const mos_fat *fs)
{
    return fs != MOS_NULL && fs->dev != MOS_NULL && fs->dev->write != MOS_NULL ? &k_ops_rw
                                                                               : &k_ops_ro;
}
