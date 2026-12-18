/* MasstelOS - MCR packed-VXP container parser. See mcr_container.h. */
#include "mcr_container.h"
#include "mcr_inflate.h"

static u32 rd32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static int str_eq(const char *a, const char *b)
{
    u16 i;
    for (i = 0; i < MCR_PK_NAME_MAX; i++) {
        if (a[i] != b[i]) {
            return 0;
        }
        if (a[i] == 0) {
            return 1;
        }
    }
    return 0;
}

/* Names in tags are ASCII in ADS-packed apps and UCS-2LE in GCC/RVCT apps
 * ("B\0i\0t\0..."). UCS-2 is recognised by a zero high byte after the first
 * character and folded to ASCII ('?' outside it), so both read as text. */
static void copy_name(char *dst, const u8 *src, u32 len)
{
    u32 i, n = 0;
    const int ucs2 = len >= 2 && src[0] != 0 && src[1] == 0;
    if (ucs2) {
        for (i = 0; i + 1 < len && n < MCR_PK_NAME_MAX - 1; i += 2) {
            const u32 c = (u32)src[i] | ((u32)src[i + 1] << 8);
            if (c == 0) {
                break;
            }
            dst[n++] = (char)(c < 0x80u ? c : '?');
        }
        dst[n] = 0;
        return;
    }
    {
        u32 max = len < (MCR_PK_NAME_MAX - 1) ? len : (MCR_PK_NAME_MAX - 1);
        for (i = 0; i < max; i++) {
            dst[i] = (char)src[i];
        }
        dst[max] = 0;
    }
}

/* Finds the 86-byte end block by scanning backwards for 0xB4 "VDE10".
 * Returns its offset or 0. */
static u32 find_end(const u8 *d, u32 size)
{
    u32 i;
    if (size < MCR_PK_END_SIZE) {
        return 0;
    }
    i = size - MCR_PK_END_SIZE;
    for (;;) {
        if (d[i] == 0xB4u && d[i + 1] == 'V' && d[i + 2] == 'D' &&
            d[i + 3] == 'E' && d[i + 4] == '1' && d[i + 5] == '0') {
            return i;
        }
        if (i == 0) {
            return 0;
        }
        i--;
    }
}

static void read_tags(const u8 *data, u32 size, mcr_container *c)
{
    u32 p = c->tags_off;

    c->tag_count = 0;
    while (p + 8 <= size) {
        u32 id = rd32(data + p);
        u32 len = rd32(data + p + 4);
        p += 8;
        if (id == 0) {
            break;
        }
        if (p + len > size) {
            break;      /* truncated: keep what we have */
        }
        if (c->tag_count < MCR_PK_MAX_TAGS) {
            mcr_pk_tag *t = &c->tag[c->tag_count++];
            t->id = (u16)id;
            t->size = (len > 65535u) ? 0u : (u16)len;
            t->offset = p;
            t->value_size = len;
        } else {
            c->tag_truncated = 1;
        }
        p += len;
    }
}

static void read_resources(const u8 *data, u32 size, mcr_container *c)
{
    u32 p = c->res_off;
    u32 limit = c->res_off + c->res_size;

    c->res_count = 0;
    c->names_used = 0;
    if (limit > size) {
        limit = size;
    }
    while (p < limit) {
        u32 z = p;
        u32 nlen, off, len;

        while (z < limit && data[z] != 0) {
            z++;
        }
        if (z >= limit) {
            break;
        }
        nlen = z - p;
        if (nlen == 0) {
            break;              /* end of the directory */
        }
        if (z + 9 > limit) {
            break;
        }
        off = rd32(data + z + 1);
        len = rd32(data + z + 5);
        if (c->res_count < MCR_PK_MAX_RES &&
            c->names_used + (nlen < MCR_PK_NAME_MAX ? nlen + 1u : MCR_PK_NAME_MAX) <= MCR_PK_NAME_POOL) {
            mcr_pk_res *r = &c->res[c->res_count];
            u32 kept;
            r->name = c->names_used;
            copy_name(&c->names[c->names_used], data + p, nlen);
            kept = nlen < MCR_PK_NAME_MAX - 1u ? nlen : MCR_PK_NAME_MAX - 1u;
            /* packed: relative to the start of the directory; ELF: already
             * file offsets (the packer adds the section position) */
            r->offset = (c->res_absolute ? 0u : c->res_off) + off;
            r->size = len;
            if (r->offset > size || len > size - r->offset) {
                return;         /* bad offset: keep only valid entries */
            }
            c->names_used = (u16)(c->names_used + kept + 1u);
            c->res_count++;
        } else {
            c->res_truncated = 1;
        }
        p = z + 9;
    }
}

static void decode_tags(const u8 *data, mcr_container *out);

static u16 rd16(const u8 *p)
{
    return (u16)(p[0] | (p[1] << 8));
}

/* GCC/RVCT apps: an ARM ELF with the resources in a ".vm_res" section and
 * the same tag list + end block appended (TinyMRESDK PackApp, mre-makefile
 * build.py). Only the container side is read here: tags, name, resources.
 * Loading the code is mre_loader's job. Every offset is bounds-checked. */
static mcr_status parse_elf(const u8 *data, u32 size, mcr_container *out)
{
    u32 shoff, shnum, shent, shstr, i;
    u32 end;

    if (size < 52 || data[4] != 1 || data[5] != 1 || rd16(data + 18) != 40u) {
        return MCR_OK; /* an ELF, but not 32-bit little-endian ARM: not an MRE app */
    }
    out->elf = 1;

    end = find_end(data, size);
    if (end != 0) {
        const u32 tags_off = rd32(data + end + 74);
        if (tags_off != 0 && tags_off + 8 <= end) {
            out->has_end = 1;
            out->end_off = end;
            out->tags_off = tags_off;
            read_tags(data, size, out);
        }
    }

    shoff = rd32(data + 32);
    shent = rd16(data + 46);
    shnum = rd16(data + 48);
    shstr = rd16(data + 50);
    if (shoff != 0 && shent >= 40u && shnum != 0 && shstr < shnum && shoff <= size &&
        shnum <= (size - shoff) / shent) {
        const u8 *strsh = data + shoff + shstr * shent;
        const u32 str_off = rd32(strsh + 16);
        const u32 str_size = rd32(strsh + 20);
        if (str_off <= size && str_size <= size - str_off) {
            for (i = 0; i < shnum; i++) {
                const u8 *sh = data + shoff + i * shent;
                const u32 name = rd32(sh + 0);
                const u32 off = rd32(sh + 16);
                const u32 len = rd32(sh + 20);
                static const char want[] = ".vm_res";
                u32 k;
                if (name >= str_size || str_size - name < sizeof(want)) {
                    continue;
                }
                for (k = 0; k < sizeof(want); k++) {
                    if (data[str_off + name + k] != (u8)want[k]) {
                        break;
                    }
                }
                if (k != sizeof(want) || off > size || len > size - off) {
                    continue;
                }
                out->res_off = off;
                out->res_size = len;
                out->res_absolute = 1;
                read_resources(data, size, out);
                break;
            }
        }
    }
    decode_tags(data, out);
    return MCR_OK;
}

mcr_status mcr_container_parse(const u8 *data, u32 size, mcr_container *out)
{
    u32 end, tags_off, info_off;
    u16 i;

    if (out == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    {
        u8 *raw = (u8 *)out;
        u32 n = (u32)sizeof(mcr_container);
        for (i = 0; i < n; i++) {
            raw[i] = 0;
        }
    }
    out->file_size = size;
    if (data == MOS_NULL || size < 64) {
        return MCR_ERR_ARG;
    }

    if (data[0] == 0x7F && data[1] == 'E' && data[2] == 'L' && data[3] == 'F') {
        return parse_elf(data, size, out);
    }
    /* The packed shape starts with a zlib header. 0x78 is CM=8, CINFO=7.
     * Anything else is not this container (garbage). */
    if (data[0] != 0x78) {
        return MCR_OK;
    }
    if ((data[1] != 0x01 && data[1] != 0x5E && data[1] != 0x9C &&
         data[1] != 0xDA) || ((data[0] << 8) + data[1]) % 31 != 0) {
        return MCR_OK;
    }

    end = find_end(data, size);
    if (end == 0) {
        return MCR_OK;      /* zlib but no VDE10 block: not a packed VXP */
    }
    tags_off = rd32(data + end + 74);
    if (tags_off == 0 || tags_off + 8 > end) {
        return MCR_ERR_FORMAT;
    }
    /* The info struct sits right before the tags, and its size word is the
     * last u32 before them: this is the check MREmu makes in ArmApp. */
    if (tags_off < MCR_PK_INFO_SIZE + 4) {
        return MCR_ERR_FORMAT;
    }
    info_off = tags_off - 4 - MCR_PK_INFO_SIZE;
    if (rd32(data + tags_off - 4) != MCR_PK_INFO_SIZE) {
        return MCR_ERR_FORMAT;
    }

    out->packed = 1;
    out->has_end = 1;
    out->end_off = end;
    out->tags_off = tags_off;
    out->info_off = info_off;
    out->has_info = 1;

    out->ro_off = rd32(data + info_off + 0);
    out->ro_size = rd32(data + info_off + 4);
    out->ro_out = rd32(data + info_off + 8);
    out->rw_off = rd32(data + info_off + 12);
    out->rw_size = rd32(data + info_off + 16);
    out->rw_out = rd32(data + info_off + 20);
    out->zi_size = rd32(data + info_off + 24);
    out->res_off = rd32(data + info_off + 28);
    out->res_size = rd32(data + info_off + 32);

    /* Bounds. The decompressed sizes get the same ceiling as a file, so a
     * corrupt header cannot ask for an arbitrary allocation. */
    if (out->ro_size == 0 || out->ro_off > size || out->ro_size > size - out->ro_off ||
        out->rw_off > size || out->rw_size > size - out->rw_off ||
        out->res_off > size || out->res_size > size - out->res_off ||
        out->ro_out > MCR_MAX_VXP_BYTES || out->rw_out > MCR_MAX_VXP_BYTES ||
        out->zi_size > MCR_MAX_VXP_BYTES) {
        out->packed = 0;
        return MCR_ERR_FORMAT;
    }
    if (out->res_off >= tags_off) {
        out->packed = 0;    /* resources always sit before the tags */
        return MCR_ERR_FORMAT;
    }

    /* signature: 64 bytes after the 10-byte end marker */
    {
        u32 k;
        out->sig_present = 0;
        for (k = 0; k < 64; k++) {
            if (data[end + 10 + k] != 0) {
                out->sig_present = 1;
                break;
            }
        }
    }

    read_tags(data, size, out);
    read_resources(data, size, out);
    decode_tags(data, out);
    return MCR_OK;
}

static void decode_tags(const u8 *data, mcr_container *out)
{
    out->ram_kb = mcr_container_tag_u32(data, out, MCR_TAG_RAM_KB, MOS_NULL);
    out->filetype = mcr_container_tag_u32(data, out, MCR_TAG_FILETYPE, MOS_NULL);
    out->screen_raw = mcr_container_tag_u32(data, out, MCR_TAG_SCREEN, MOS_NULL);
    out->engine_raw = mcr_container_tag_u32(data, out, MCR_TAG_ENGINE, MOS_NULL);
    out->zipped = (u8)(mcr_container_tag_u32(data, out, MCR_TAG_ZIPPED, MOS_NULL) != 0);

    {
        const mcr_pk_tag *t = mcr_container_tag(out, MCR_TAG_NAME);
        if (t != MOS_NULL && t->value_size > 0) {
            copy_name(out->name, data + t->offset, t->value_size);
        }
        t = mcr_container_tag(out, MCR_TAG_DEVELOPER);
        if (t != MOS_NULL && t->value_size > 0) {
            copy_name(out->developer, data + t->offset, t->value_size);
        }
        t = mcr_container_tag(out, MCR_TAG_APIS);
        if (t != MOS_NULL) {
            out->api_count = (u16)(t->value_size / 8);   /* pairs of u32 */
        }
    }
}

static int str_eq_nocase(const char *a, const char *b)
{
    for (;;) {
        char x = *a++;
        char y = *b++;
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) {
            return 0;
        }
        if (x == '\0') {
            return 1;
        }
    }
}

/* An exact match wins; otherwise names compare without case, as on the
 * phone's FAT card (Runaway Car asks for "language_en.TXT", the container
 * holds "language_en.txt"). */
const mcr_pk_res *mcr_container_res(const mcr_container *c, const char *name)
{
    u16 i;
    if (c == MOS_NULL || name == MOS_NULL) {
        return MOS_NULL;
    }
    for (i = 0; i < c->res_count; i++) {
        if (str_eq(&c->names[c->res[i].name], name)) {
            return &c->res[i];
        }
    }
    for (i = 0; i < c->res_count; i++) {
        if (str_eq_nocase(&c->names[c->res[i].name], name)) {
            return &c->res[i];
        }
    }
    return MOS_NULL;
}

const mcr_pk_res *mcr_container_res_at(const mcr_container *c, u16 index)
{
    if (c == MOS_NULL || index >= c->res_count) {
        return MOS_NULL;
    }
    return &c->res[index];
}

const char *mcr_container_res_name(const mcr_container *c, const mcr_pk_res *r)
{
    if (c == MOS_NULL || r == MOS_NULL || r->name >= MCR_PK_NAME_POOL) {
        return "";
    }
    return &c->names[r->name];
}

const mcr_pk_tag *mcr_container_tag(const mcr_container *c, u16 id)
{
    u16 i;
    if (c == MOS_NULL) {
        return MOS_NULL;
    }
    for (i = 0; i < c->tag_count; i++) {
        if (c->tag[i].id == id) {
            return &c->tag[i];
        }
    }
    return MOS_NULL;
}

u32 mcr_container_tag_u32(const u8 *data, const mcr_container *c, u16 id,
                          int *found)
{
    const mcr_pk_tag *t = mcr_container_tag(c, id);
    if (found != MOS_NULL) {
        *found = 0;
    }
    if (t == MOS_NULL || t->value_size != 4 || data == MOS_NULL) {
        return 0;
    }
    if (found != MOS_NULL) {
        *found = 1;
    }
    return rd32(data + t->offset);
}

mcr_status mcr_container_read_ro(const mcr_container *c, const u8 *data, u32 size,
                                 u8 *dst, u32 dst_cap)
{
    u32 out = 0;
    if (c == MOS_NULL || data == MOS_NULL || dst == MOS_NULL || !c->packed) {
        return MCR_ERR_ARG;
    }
    if (c->ro_off > size || c->ro_size > size - c->ro_off) {
        return MCR_ERR_RANGE;
    }
    if (c->ro_out > dst_cap) {
        return MCR_ERR_LIMIT;
    }
    return mcr_inflate_zlib(data + c->ro_off, c->ro_size, dst, c->ro_out, &out, MOS_NULL);
}

mcr_status mcr_container_read_rw(const mcr_container *c, const u8 *data, u32 size,
                                 u8 *dst, u32 dst_cap)
{
    u32 out = 0;
    if (c == MOS_NULL || data == MOS_NULL || dst == MOS_NULL || !c->packed) {
        return MCR_ERR_ARG;
    }
    if (c->rw_off > size || c->rw_size > size - c->rw_off) {
        return MCR_ERR_RANGE;
    }
    if (c->rw_out > dst_cap) {
        return MCR_ERR_LIMIT;
    }
    return mcr_inflate_zlib(data + c->rw_off, c->rw_size, dst, c->rw_out, &out, MOS_NULL);
}

const char *mcr_container_kind(const mcr_container *c)
{
    if (c == MOS_NULL) {
        return "none";
    }
    return c->packed ? "packed-vxp (zipped ADS)" : "not a packed container";
}
