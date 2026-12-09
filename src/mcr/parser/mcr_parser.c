/* MasstelOS - MCR VXPParser.
 *
 * Reads only. Every read is guarded by a bounds check against the file size,
 * because the file is untrusted input. On any inconsistency the parser returns
 * MCR_ERR_FORMAT/MCR_ERR_RANGE and leaves out->format as MCR_FMT_UNKNOWN, so a
 * caller can never act on a half-filled record.
 */
#include "mcr_vxp.h"

#define ELF_MAG0 0x7Fu
#define ELF_MAG1 'E'
#define ELF_MAG2 'L'
#define ELF_MAG3 'F'

static int has(const u8 *f, u32 size, u32 off, u32 len)
{
    (void)f;
    return off <= size && len <= size - off;
}

/* Section header field offsets inside one 40-byte entry. */
static u32 sh_name(const u8 *f, u32 sh, u32 i)
{
    return mos_read_u32(f + sh + i * MCR_ELF_SH_SIZE + 0);
}
static u32 sh_type(const u8 *f, u32 sh, u32 i)
{
    return mos_read_u32(f + sh + i * MCR_ELF_SH_SIZE + 4);
}
static u32 sh_offset(const u8 *f, u32 sh, u32 i)
{
    return mos_read_u32(f + sh + i * MCR_ELF_SH_SIZE + 16);
}
static u32 sh_size(const u8 *f, u32 sh, u32 i)
{
    return mos_read_u32(f + sh + i * MCR_ELF_SH_SIZE + 20);
}
static u32 sh_link(const u8 *f, u32 sh, u32 i)
{
    return mos_read_u32(f + sh + i * MCR_ELF_SH_SIZE + 24);
}

static int name_eq(const u8 *f, u32 size, u32 off, const char *want)
{
    u32 i = 0;
    if (off >= size) {
        return 0;
    }
    for (;;) {
        if (off + i >= size) {
            return 0;
        }
        if (f[off + i] != (u8)want[i]) {
            return 0;
        }
        if (want[i] == '\0') {
            return 1;
        }
        i++;
    }
}

/* Copies a bounded, NUL-terminated resource name. Longer names are truncated;
 * the validator rejects duplicates after truncation can no longer hide. */
static void copy_name(char *dst, const u8 *src, u32 len)
{
    u32 i = 0;
    while (i + 1 < MCR_RES_NAME_MAX && i < len && src[i] != 0) {
        dst[i] = (char)src[i];
        i++;
    }
    dst[i] = '\0';
}

static mcr_status parse_vm_res(const u8 *f, u32 size, mcr_meta *out)
{
    u32 p = out->vm_res_off;
    u32 end = out->vm_res_off + out->vm_res_size;

    while (p < end) {
        u32 name_start = p;
        u32 name_len;
        mcr_res_entry *e;

        /* name\0 */
        while (p < end && f[p] != 0) {
            p++;
        }
        if (p >= end) {
            return MCR_ERR_RANGE;      /* unterminated name */
        }
        name_len = p - name_start;
        p++;                            /* skip NUL */

        if (name_len == 0) {
            return MCR_ERR_FORMAT;
        }
        if (name_eq(f, size, name_start, MCR_RES_END_MARKER)) {
            /* Measured end marker. It carries no payload, so it is a flag and
             * not a resource entry. */
            out->has_end_marker = 1;
            return MCR_OK;
        }
        if (out->res_count >= MCR_MAX_RES) {
            out->res_truncated = 1;
            return MCR_OK;
        }
        if (!has(f, size, p, 8)) {
            return MCR_ERR_RANGE;
        }

        e = &out->res[out->res_count];
        copy_name(e->name, f + name_start, name_len);
        e->offset = mos_read_u32(f + p);
        e->size = mos_read_u32(f + p + 4);
        p += 8;
        out->res_count++;
    }
    /* Ran out of section without the marker: still usable, but the validator
     * will reject it because the format is not what MRE writes. */
    return MCR_OK;
}

static void find_entry_symbol(const u8 *f, u32 size, mcr_meta *out)
{
    u32 i, count, strtab, strsize;

    if (!out->has_symtab) {
        return;
    }
    count = out->symtab_size / MCR_ELF_SYM_SIZE;
    strtab = 0;
    strsize = 0;
    for (i = 0; i < out->shnum; i++) {
        u32 sh = out->shoff;
        if (sh_offset(f, sh, i) == out->symtab_off && sh_size(f, sh, i) == out->symtab_size) {
            u32 link = sh_link(f, sh, i);
            if (link < out->shnum) {
                strtab = sh_offset(f, sh, link);
                strsize = sh_size(f, sh, link);
            }
            break;
        }
    }
    if (strtab == 0 || !has(f, size, strtab, strsize)) {
        return;
    }

    for (i = 0; i < count; i++) {
        u32 sym = out->symtab_off + i * MCR_ELF_SYM_SIZE;
        u32 st_name, st_value, st_size;
        u16 st_shndx;
        if (!has(f, size, sym, MCR_ELF_SYM_SIZE)) {
            return;
        }
        st_name = mos_read_u32(f + sym);
        st_value = mos_read_u32(f + sym + 4);
        st_size = mos_read_u32(f + sym + 8);
        st_shndx = mos_read_u16(f + sym + 14);
        if (st_name == 0 || st_name >= strsize) {
            continue;
        }
        if (!name_eq(f, size, strtab + st_name, "vm_entry")) {
            continue;
        }
        out->has_entry_symbol = 1;
        out->entry_value = st_value;
        out->entry_size = st_size;
        out->entry_shndx = st_shndx;
        /* The MRE loader branches to vm_entry with the state encoded in bit 0
         * (ARM vs Thumb). That bit is data, not a pointer. */
        out->arch = (st_value & 1u) ? MCR_ARCH_THUMB : MCR_ARCH_ARM;
        return;
    }
}

mcr_status mcr_vxp_parse(const u8 *file, u32 size, mcr_meta *out)
{
    u32 shoff, shnum, shstrndx, i;
    u32 sh;

    if (file == MOS_NULL || out == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    {
        int k;
        u8 *p = (u8 *)out;
        for (k = 0; k < (int)sizeof(*out); k++) {
            p[k] = 0;
        }
    }
    out->file_size = size;
    out->format = MCR_FMT_UNKNOWN;

    if (size < 52 || !has(file, size, 0, 52)) {
        return MCR_ERR_FORMAT;
    }
    if (file[0] != ELF_MAG0 || file[1] != ELF_MAG1 || file[2] != ELF_MAG2 || file[3] != ELF_MAG3) {
        return MCR_ERR_FORMAT;
    }
    out->is_elf = 1;
    out->elf_class = file[4];
    out->elf_data = file[5];
    if (out->elf_class != 1 || out->elf_data != 1) {
        /* MRE apps are ELF32 little-endian only. A 64-bit or big-endian file is
         * not an MRE app; report it instead of guessing. */
        out->format = MCR_FMT_ELF_OTHER;
        return MCR_ERR_FORMAT;
    }

    out->e_type = mos_read_u16(file + MCR_ELF_E_TYPE);
    out->e_machine = mos_read_u16(file + MCR_ELF_E_MACHINE);
    out->e_entry = mos_read_u32(file + MCR_ELF_E_ENTRY);
    shoff = mos_read_u32(file + MCR_ELF_E_SHOFF);
    shnum = mos_read_u16(file + MCR_ELF_E_SHNUM);
    shstrndx = mos_read_u16(file + MCR_ELF_E_SHSTRNDX);

    out->shoff = shoff;
    out->shnum = shnum;
    out->shstrndx = shstrndx;

    if (shnum == 0 || shnum > 96 || shoff == 0) {
        /* No section table: the file cannot describe its own resources. */
        out->format = MCR_FMT_ELF_OTHER;
        return MCR_ERR_FORMAT;
    }
    if (!has(file, size, shoff, shnum * MCR_ELF_SH_SIZE) || shstrndx >= shnum) {
        return MCR_ERR_RANGE;
    }

    sh = shoff;
    for (i = 0; i < shnum; i++) {
        u32 name_off = sh_name(file, sh, i);
        u32 type = sh_type(file, sh, i);
        u32 off = sh_offset(file, sh, i);
        u32 len = sh_size(file, sh, i);
        u32 strtab;

        if (name_off == 0) {
            continue;
        }
        strtab = sh_offset(file, sh, shstrndx);
        if (!has(file, size, strtab + name_off, 1)) {
            continue;
        }

        if (name_eq(file, size, strtab + name_off, ".vm_res")) {
            out->has_vm_res = 1;
            out->vm_res_off = off;
            out->vm_res_size = len;
            if (!has(file, size, off, len)) {
                return MCR_ERR_RANGE;
            }
        } else if (name_eq(file, size, strtab + name_off, ".interp")) {
            out->has_interp = 1;
            out->interp_off = off;
            out->interp_size = len;
        } else if (name_eq(file, size, strtab + name_off, ".symtab") && type == 2) {
            out->has_symtab = 1;
            out->symtab_off = off;
            out->symtab_size = len;
            if (!has(file, size, off, len)) {
                return MCR_ERR_RANGE;
            }
        }
    }

    if (!out->has_vm_res) {
        /* Valid ELF, but not shaped like an MRE app. */
        out->format = MCR_FMT_ELF_OTHER;
        return MCR_ERR_FORMAT;
    }

    if (out->vm_res_size == 0) {
        return MCR_ERR_FORMAT;
    }
    {
        mcr_status st = parse_vm_res(file, size, out);
        if (st != MCR_OK) {
            return st;
        }
    }
    if (out->res_truncated) {
        return MCR_ERR_LIMIT;
    }

    find_entry_symbol(file, size, out);

    out->format = MCR_FMT_ELF_VXP;
    if (out->arch == MCR_ARCH_UNKNOWN) {
        /* No vm_entry symbol: keep the class, the arch stays UNKNOWN. A backend
         * must refuse this file rather than guess an entry point. */
        out->arch = MCR_ARCH_UNKNOWN;
    }
    if (out->e_type != MCR_ET_DYN) {
        /* Still an MRE app if .vm_res is there; MRE ships ET_DYN, but a build
         * that relinks as ET_EXEC is not a reason to reject the resources. */
        out->e_type = out->e_type;
    }
    return MCR_OK;
}

const mcr_res_entry *mcr_meta_res(const mcr_meta *meta, u16 index)
{
    if (meta == MOS_NULL || index >= meta->res_count) {
        return MOS_NULL;
    }
    return &meta->res[index];
}

const mcr_res_entry *mcr_meta_find(const mcr_meta *meta, const char *name)
{
    u16 i;
    if (meta == MOS_NULL || name == MOS_NULL) {
        return MOS_NULL;
    }
    for (i = 0; i < meta->res_count; i++) {
        const char *a = meta->res[i].name;
        const char *b = name;
        while (*a != '\0' && *a == *b) {
            a++;
            b++;
        }
        if (*a == '\0' && *b == '\0') {
            return &meta->res[i];
        }
    }
    return MOS_NULL;
}
