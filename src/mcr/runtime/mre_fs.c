/* Francis's OS - RAM file system for the MRE vm_file_* calls.
 *
 * Games save scores and settings with vm_file_open / write / read. This module
 * keeps those files in guest heap memory for as long as the app runs; nothing
 * touches the host disk (on the phone a real store comes later). Signatures and
 * constants are from the SDK header vmio.h:
 *
 *   vm_file_open(VMWSTR name, mode, binary)   MODE_READ 1, MODE_WRITE 2,
 *       MODE_CREATE_ALWAYS_WRITE 4, MODE_APPEND 8; handle > 0, or
 *       VM_FILE_OPEN_ERROR (-2)
 *   vm_file_seek(h, offset, base)             BASE_BEGIN 1, CURR 2, END 3
 *   attributes                                VM_FS_ATTR_DIR 0x10, ARCHIVE 0x20
 *
 * Paths are UCS-2 in guest memory; they are kept as lower-case ASCII with '\'
 * separators, so "E:/Game/a.dat" and "e:\game\A.DAT" are the same file. A
 * missing parent directory does not stop a create: the phone's card has
 * whatever folders the installer made, which we cannot know.
 */
#include "mre_internal.h"

#define ATTR_DIR     0x10u
#define ATTR_ARCHIVE 0x20u
/* The running app's own .vxp, as vm_get_exec_filename names it. Games read
 * their resources from it with vm_file_open + vm_get_resource_offset_from_file.
 * It is read-only and served from the host copy of the file. */
#define SELF_FILE    (-2)
#define SELF_PATH    "e:\\app.vxp"

void mre_fs_reset(mre_runtime *rt)
{
    u32 i;
    for (i = 0; i < MRE_FS_FILES; i++) {
        rt->fs.files[i].used = 0;
    }
    for (i = 0; i < MRE_FS_HANDLES; i++) {
        rt->fs.handles[i].file = -1;
    }
    rt->fs.find_next = -1;
    rt->fs.opens = 0;
    rt->fs.failures = 0;
}

/* UCS-2 guest path -> normalised ASCII. Returns 0 on a bad or empty path. */
static int read_path(mre_runtime *rt, u32 wpath, char *out)
{
    u32 i;
    u32 n = 0;
    if (wpath == 0) {
        return 0;
    }
    for (i = 0; i < MRE_FS_NAME - 1u; i++) {
        u8 raw[2];
        u32 ch;
        if (!mcr_arm_read_bytes(&rt->cpu, wpath + i * 2u, raw, 2)) {
            return 0;
        }
        ch = (u32)raw[0] | ((u32)raw[1] << 8);
        if (ch == 0) {
            break;
        }
        if (ch == '/') {
            ch = '\\';
        }
        if (ch >= 'A' && ch <= 'Z') {
            ch += 32u;
        }
        if (ch >= 128u) {
            ch = '_';
        }
        if (ch == '\\' && n > 0 && out[n - 1u] == '\\') {
            continue;
        }
        out[n++] = (char)ch;
    }
    while (n > 0 && out[n - 1u] == '\\') {
        n--;
    }
    out[n] = '\0';
    return n > 0;
}

static int str_eq(const char *a, const char *b)
{
    return mre_streq(a, b);
}

static void str_cpy(char *d, const char *s)
{
    u32 i = 0;
    while (s[i] != '\0' && i + 1u < MRE_FS_NAME) {
        d[i] = s[i];
        i++;
    }
    d[i] = '\0';
}

static s32 find_file(mre_runtime *rt, const char *name)
{
    s32 i;
    for (i = 0; i < MRE_FS_FILES; i++) {
        if (rt->fs.files[i].used && str_eq(rt->fs.files[i].name, name)) {
            return i;
        }
    }
    return -1;
}

static s32 new_file(mre_runtime *rt, const char *name, u8 is_dir)
{
    s32 i;
    for (i = 0; i < MRE_FS_FILES; i++) {
        mre_fs_file *f = &rt->fs.files[i];
        if (!f->used) {
            f->used = 1;
            f->is_dir = is_dir;
            f->attr = is_dir ? ATTR_DIR : ATTR_ARCHIVE;
            f->data = 0;
            f->size = 0;
            f->cap = 0;
            str_cpy(f->name, name);
            return i;
        }
    }
    return -1;
}

static void drop_data(mre_runtime *rt, mre_fs_file *f)
{
    if (f->data != 0) {
        mre_mem_free(rt, f->data);
    }
    f->data = 0;
    f->size = 0;
    f->cap = 0;
}

static mre_fs_handle *handle_get(mre_runtime *rt, s32 h)
{
    if (h < 1 || h > MRE_FS_HANDLES ||
        (rt->fs.handles[h - 1].file < 0 && rt->fs.handles[h - 1].file != SELF_FILE)) {
        return MOS_NULL;
    }
    return &rt->fs.handles[h - 1];
}

static u32 file_size_of(const mre_runtime *rt, const mre_fs_handle *hd)
{
    return hd->file == SELF_FILE ? rt->file_size : rt->fs.files[hd->file].size;
}

s32 mre_fs_open(mre_runtime *rt, u32 wpath, u32 mode, u32 binary)
{
    char name[MRE_FS_NAME];
    s32 fi;
    s32 h;
    (void)binary;
    rt->fs.opens++;
    if (!read_path(rt, wpath, name)) {
        rt->fs.failures++;
        return -2;
    }
    if (mre_streq(name, SELF_PATH)) {
        if (mode != 1u) {
            rt->fs.failures++;
            return -2;                          /* the app file is read-only */
        }
        for (h = 0; h < MRE_FS_HANDLES; h++) {
            if (rt->fs.handles[h].file == -1) {
                rt->fs.handles[h].file = SELF_FILE;
                rt->fs.handles[h].mode = 1;
                rt->fs.handles[h].pos = 0;
                return h + 1;
            }
        }
        rt->fs.failures++;
        return -2;
    }
    fi = find_file(rt, name);
    if (fi >= 0 && rt->fs.files[fi].is_dir) {
        rt->fs.failures++;
        return -2;
    }
    if (fi < 0) {
        if (mode == 1u) {                       /* MODE_READ on a missing file */
            rt->fs.failures++;
            return -2;
        }
        fi = new_file(rt, name, 0);
        if (fi < 0) {
            rt->fs.failures++;
            return -2;
        }
    } else if (mode == 4u) {                    /* MODE_CREATE_ALWAYS_WRITE */
        drop_data(rt, &rt->fs.files[fi]);
    }
    for (h = 0; h < MRE_FS_HANDLES; h++) {
        if (rt->fs.handles[h].file == -1) {
            rt->fs.handles[h].file = fi;
            rt->fs.handles[h].mode = (u8)mode;
            rt->fs.handles[h].pos = mode == 8u ? rt->fs.files[fi].size : 0u;
            return h + 1;
        }
    }
    rt->fs.failures++;
    return -2;
}

s32 mre_fs_close(mre_runtime *rt, s32 h)
{
    mre_fs_handle *hd = handle_get(rt, h);
    if (hd == MOS_NULL) {
        return -1;
    }
    hd->file = -1;
    return 0;
}

static void write_u32(mre_runtime *rt, u32 addr, u32 v)
{
    if (addr != 0) {
        mcr_arm_write_u32(&rt->cpu, addr, v);
    }
}

s32 mre_fs_read(mre_runtime *rt, s32 h, u32 dst, u32 size, u32 nread_ptr)
{
    mre_fs_handle *hd = handle_get(rt, h);
    mre_fs_file *f;
    u32 n;
    write_u32(rt, nread_ptr, 0);
    if (hd == MOS_NULL) {
        return -1;
    }
    if (hd->file == SELF_FILE) {
        n = hd->pos < rt->file_size ? rt->file_size - hd->pos : 0u;
        if (n > size) {
            n = size;
        }
        if (n > 0 && !mcr_arm_write_bytes(&rt->cpu, dst, rt->file + hd->pos, n)) {
            return -1;
        }
        hd->pos += n;
        write_u32(rt, nread_ptr, n);
        return (s32)n;
    }
    f = &rt->fs.files[hd->file];
    n = hd->pos < f->size ? f->size - hd->pos : 0u;
    if (n > size) {
        n = size;
    }
    if (n > 0) {
        const u8 *src = mcr_arm_region_of(&rt->cpu, f->data + hd->pos, n);
        if (src == MOS_NULL || !mcr_arm_write_bytes(&rt->cpu, dst, src, n)) {
            return -1;
        }
    }
    hd->pos += n;
    write_u32(rt, nread_ptr, n);
    return (s32)n;
}

s32 mre_fs_write(mre_runtime *rt, s32 h, u32 src, u32 size, u32 nwritten_ptr)
{
    mre_fs_handle *hd = handle_get(rt, h);
    mre_fs_file *f;
    u32 end;
    write_u32(rt, nwritten_ptr, 0);
    if (hd == MOS_NULL || hd->mode == 1u || hd->file == SELF_FILE || size > 1024u * 1024u) {
        return -1;
    }
    f = &rt->fs.files[hd->file];
    end = hd->pos + size;
    if (end > f->cap) {
        u32 cap = f->cap ? f->cap : 256u;
        u32 nd;
        while (cap < end) {
            cap *= 2u;
        }
        nd = mre_mem_realloc(rt, f->data, cap);
        if (nd == 0) {
            return -1;
        }
        f->data = nd;
        f->cap = cap;
    }
    if (hd->pos > f->size) {
        /* a seek past the end leaves a gap of zeros */
        u8 *gap = mcr_arm_region_rw(&rt->cpu, f->data + f->size, hd->pos - f->size);
        u32 k;
        for (k = 0; gap != MOS_NULL && k < hd->pos - f->size; k++) {
            gap[k] = 0;
        }
    }
    if (size > 0) {
        const u8 *s = mcr_arm_region_of(&rt->cpu, src, size);
        if (s == MOS_NULL || !mcr_arm_write_bytes(&rt->cpu, f->data + hd->pos, s, size)) {
            return -1;
        }
    }
    hd->pos = end;
    if (end > f->size) {
        f->size = end;
    }
    write_u32(rt, nwritten_ptr, size);
    return (s32)size;
}

s32 mre_fs_seek(mre_runtime *rt, s32 h, s32 offset, u32 base)
{
    mre_fs_handle *hd = handle_get(rt, h);
    s32 at;
    if (hd == MOS_NULL) {
        return -1;
    }
    switch (base) {
    case 1: at = offset; break;
    case 2: at = (s32)hd->pos + offset; break;
    case 3: at = (s32)file_size_of(rt, hd) + offset; break;
    default: return -1;
    }
    if (at < 0) {
        return -1;
    }
    hd->pos = (u32)at;
    return 0;
}

s32 mre_fs_tell(mre_runtime *rt, s32 h)
{
    mre_fs_handle *hd = handle_get(rt, h);
    return hd == MOS_NULL ? -1 : (s32)hd->pos;
}

s32 mre_fs_eof(mre_runtime *rt, s32 h)
{
    mre_fs_handle *hd = handle_get(rt, h);
    if (hd == MOS_NULL) {
        return 1;
    }
    return hd->pos >= file_size_of(rt, hd) ? 1 : 0;
}

s32 mre_fs_size(mre_runtime *rt, s32 h, u32 size_ptr)
{
    mre_fs_handle *hd = handle_get(rt, h);
    if (hd == MOS_NULL) {
        return -1;
    }
    write_u32(rt, size_ptr, file_size_of(rt, hd));
    return 0;
}

static int file_open_now(const mre_runtime *rt, s32 fi)
{
    u32 h;
    for (h = 0; h < MRE_FS_HANDLES; h++) {
        if (rt->fs.handles[h].file == fi) {
            return 1;
        }
    }
    return 0;
}

s32 mre_fs_delete(mre_runtime *rt, u32 wpath)
{
    char name[MRE_FS_NAME];
    s32 fi;
    if (!read_path(rt, wpath, name)) {
        return -1;
    }
    fi = find_file(rt, name);
    if (fi < 0 || rt->fs.files[fi].is_dir || file_open_now(rt, fi)) {
        return -1;
    }
    drop_data(rt, &rt->fs.files[fi]);
    rt->fs.files[fi].used = 0;
    return 0;
}

s32 mre_fs_rename(mre_runtime *rt, u32 wold, u32 wnew)
{
    char a[MRE_FS_NAME];
    char b[MRE_FS_NAME];
    s32 fi;
    if (!read_path(rt, wold, a) || !read_path(rt, wnew, b)) {
        return -1;
    }
    fi = find_file(rt, a);
    if (fi < 0 || find_file(rt, b) >= 0) {
        return -1;
    }
    str_cpy(rt->fs.files[fi].name, b);
    return 0;
}

s32 mre_fs_mkdir(mre_runtime *rt, u32 wpath)
{
    char name[MRE_FS_NAME];
    if (!read_path(rt, wpath, name)) {
        return -1;
    }
    if (find_file(rt, name) >= 0) {
        return -1;                              /* exists already */
    }
    return new_file(rt, name, 1) >= 0 ? 0 : -1;
}

s32 mre_fs_rmdir(mre_runtime *rt, u32 wpath)
{
    char name[MRE_FS_NAME];
    s32 fi;
    if (!read_path(rt, wpath, name)) {
        return -1;
    }
    fi = find_file(rt, name);
    if (fi < 0 || !rt->fs.files[fi].is_dir) {
        return -1;
    }
    rt->fs.files[fi].used = 0;
    return 0;
}

s32 mre_fs_get_attr(mre_runtime *rt, u32 wpath)
{
    char name[MRE_FS_NAME];
    s32 fi;
    if (!read_path(rt, wpath, name)) {
        return -1;
    }
    /* A bare drive ("e:") is the card's root: it exists. */
    if (name[1] == ':' && name[2] == '\0') {
        return (s32)ATTR_DIR;
    }
    fi = find_file(rt, name);
    return fi < 0 ? -1 : (s32)rt->fs.files[fi].attr;
}

s32 mre_fs_set_attr(mre_runtime *rt, u32 wpath, u32 attr)
{
    char name[MRE_FS_NAME];
    s32 fi;
    if (!read_path(rt, wpath, name)) {
        return -1;
    }
    fi = find_file(rt, name);
    if (fi < 0) {
        return -1;
    }
    rt->fs.files[fi].attr = (u8)((attr & ~ATTR_DIR) | (rt->fs.files[fi].is_dir ? ATTR_DIR : 0u));
    return 0;
}

/* '*' and '?' wildcards; "*.*" matches every name. */
static int wild(const char *p, const char *s)
{
    if (*p == '\0') {
        return *s == '\0';
    }
    if (*p == '*') {
        if (p[1] == '.' && p[2] == '*' && p[3] == '\0') {
            return 1;
        }
        for (;;) {
            if (wild(p + 1, s)) {
                return 1;
            }
            if (*s == '\0') {
                return 0;
            }
            s++;
        }
    }
    if (*s != '\0' && (*p == '?' || *p == *s)) {
        return wild(p + 1, s + 1);
    }
    return 0;
}

static void write_wname(mre_runtime *rt, u32 at, const char *name, u32 max_chars)
{
    u32 i = 0;
    while (name[i] != '\0' && i + 1u < max_chars) {
        u8 raw[2];
        raw[0] = (u8)name[i];
        raw[1] = 0;
        mcr_arm_write_bytes(&rt->cpu, at + i * 2u, raw, 2);
        i++;
    }
    {
        const u8 z[2] = {0, 0};
        mcr_arm_write_bytes(&rt->cpu, at + i * 2u, z, 2);
    }
}

static s32 find_from(mre_runtime *rt, s32 start, u32 info_ptr, int ext)
{
    s32 i;
    for (i = start; i < MRE_FS_FILES; i++) {
        const mre_fs_file *f = &rt->fs.files[i];
        if (f->used && wild(rt->fs.find_pattern, f->name)) {
            const char *base = f->name;
            const char *p;
            for (p = f->name; *p != '\0'; p++) {
                if (*p == '\\') {
                    base = p + 1;
                }
            }
            if (ext) {
                /* vm_fileinfo_ext: name w/o path (260 wchars) .. attributes @531,
                 * filesize @580 */
                u8 zero[64];
                u32 k;
                for (k = 0; k < sizeof(zero); k++) {
                    zero[k] = 0;
                }
                mcr_arm_write_bytes(&rt->cpu, info_ptr + 520u, zero, 64u);
                write_wname(rt, info_ptr, base, 260u);
                {
                    const u8 a = f->attr;
                    mcr_arm_write_bytes(&rt->cpu, info_ptr + 531u, &a, 1u);
                }
                mcr_arm_write_u32(&rt->cpu, info_ptr + 580u, f->size);
            } else {
                /* vm_fileinfo_t: full path (260 wchars), size @520 */
                write_wname(rt, info_ptr, f->name, 260u);
                mcr_arm_write_u32(&rt->cpu, info_ptr + 520u, f->size);
            }
            rt->fs.find_next = i + 1;
            return i;
        }
    }
    rt->fs.find_next = -1;
    return -1;
}

s32 mre_fs_find_first(mre_runtime *rt, u32 wpattern, u32 info_ptr, int ext)
{
    if (!read_path(rt, wpattern, rt->fs.find_pattern) || info_ptr == 0) {
        return -1;
    }
    return find_from(rt, 0, info_ptr, ext) >= 0 ? 1 : -1;
}

s32 mre_fs_find_next(mre_runtime *rt, u32 info_ptr, int ext)
{
    if (rt->fs.find_next < 0 || info_ptr == 0) {
        return -1;
    }
    return find_from(rt, rt->fs.find_next, info_ptr, ext) >= 0 ? 0 : -1;
}

int mre_fs_path(mre_runtime *rt, u32 wpath, char *out)
{
    return read_path(rt, wpath, out);
}

int mre_fs_lookup(mre_runtime *rt, const char *name, u32 *addr, u32 *size)
{
    const s32 i = find_file(rt, name);
    if (i < 0 || rt->fs.files[i].is_dir) {
        return 0;
    }
    *addr = rt->fs.files[i].data;
    *size = rt->fs.files[i].size;
    return 1;
}
