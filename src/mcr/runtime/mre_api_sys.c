/* Francis's OS - MRE system, memory, timer, string, file and sound imports.
 *
 * Signatures and return codes come from the MRE SDK headers (vmsys.h,
 * vmstdlib.h, vmio.h, vmtimer.h, vmchset.h, vmmm.h, vmsim.h, vmpromng.h,
 * vmgettag.h). A row marks INFERRED where the header gives the shape but not
 * the meaning this OS can honour (no SIM, no network, no sound output yet).
 */
#include "mre_internal.h"

#include "mos_audio.h"

#define S32(x) ((int)(s32)(x))

static u32 h_zero(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return 0; }
static u32 h_minus1(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return (u32)-1; }

/* --------------------------------------------------------------- memory -- */

static u32 h_malloc(mre_runtime *rt, const u32 *a) { return mre_mem_alloc(rt, a[0]); }
static u32 h_realloc(mre_runtime *rt, const u32 *a) { return mre_mem_realloc(rt, a[0], a[1]); }

static u32 h_free(mre_runtime *rt, const u32 *a)
{
    mre_mem_free(rt, a[0]);
    return 0;
}

/* malloc_stat_t* vm_get_malloc_stat(void): {malloc_count, free_count, current,
 * peak, fail_times}, refreshed on each call in a heap block. */
static u32 h_malloc_stat(mre_runtime *rt, const u32 *a)
{
    u32 p;
    (void)a;
    if (rt->stat_block == 0) {
        rt->stat_block = mre_mem_alloc(rt, 32u);
    }
    p = rt->stat_block;
    if (p == 0) {
        return 0;
    }
    mcr_arm_write_u32(&rt->cpu, p, rt->mem.allocations);
    mcr_arm_write_u32(&rt->cpu, p + 4u, 0);
    mcr_arm_write_u32(&rt->cpu, p + 8u, rt->mem.in_use);
    mcr_arm_write_u32(&rt->cpu, p + 12u, rt->mem.peak);
    mcr_arm_write_u32(&rt->cpu, p + 16u, rt->mem.failures);
    return p;
}

static u32 h_total_mem(mre_runtime *rt, const u32 *a) { (void)a; return rt->heap_size; }

static u32 h_memcpy(mre_runtime *rt, const u32 *a)
{
    const u32 n = a[2];
    const u8 *s = n ? mcr_arm_region_of(&rt->cpu, a[1], n) : MOS_NULL;
    if (s != MOS_NULL) {
        mcr_arm_write_bytes(&rt->cpu, a[0], s, n);
    }
    return a[0];
}

/* ----------------------------------------------------------------- time -- */

static u32 h_tick_count(mre_runtime *rt, const u32 *a) { (void)a; return rt->now_ms; }

static int days_in(int y, int m)
{
    static const u8 d[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) {
        return 29;
    }
    return d[(m - 1) % 12];
}

/* vm_get_time(vm_time_t*): {year, mon (1-12), day (1-), hour, min, sec}. */
static u32 h_get_time(mre_runtime *rt, const u32 *a)
{
    s32 y = 2026, mo = 1, d = 1, h = 0, mi = 0, s = 0;
    u32 extra = rt->now_ms / 1000u;
    if (rt->clock_valid) {
        y = rt->clock_year; mo = rt->clock_mon; d = rt->clock_day;
        h = rt->clock_hour; mi = rt->clock_min; s = rt->clock_sec;
    }
    s += (s32)(extra % 60u); extra /= 60u;
    mi += (s32)(extra % 60u); extra /= 60u;
    h += (s32)(extra % 24u); extra /= 24u;
    d += (s32)extra;
    if (s >= 60) { s -= 60; mi++; }
    if (mi >= 60) { mi -= 60; h++; }
    if (h >= 24) { h -= 24; d++; }
    while (mo >= 1 && mo <= 12 && d > days_in(y, mo)) {
        d -= days_in(y, mo);
        if (++mo > 12) { mo = 1; y++; }
    }
    if (a[0] == 0) {
        return (u32)-1;
    }
    mcr_arm_write_u32(&rt->cpu, a[0], (u32)y);
    mcr_arm_write_u32(&rt->cpu, a[0] + 4u, (u32)mo);
    mcr_arm_write_u32(&rt->cpu, a[0] + 8u, (u32)d);
    mcr_arm_write_u32(&rt->cpu, a[0] + 12u, (u32)h);
    mcr_arm_write_u32(&rt->cpu, a[0] + 16u, (u32)mi);
    mcr_arm_write_u32(&rt->cpu, a[0] + 20u, (u32)s);
    return 0;
}

/* --------------------------------------------------------------- timers -- */

static u32 h_create_timer(mre_runtime *rt, const u32 *a)
{
    const u32 id = mre_timer_create(rt, a[0], a[1]);
    return id != 0 ? id : (u32)-1;
}

static u32 h_delete_timer(mre_runtime *rt, const u32 *a)
{
    return (u32)mre_timer_delete(rt, a[0]);
}

/* --------------------------------------------------------------- system -- */

static u32 h_exit_app(mre_runtime *rt, const u32 *a)
{
    (void)a;
    rt->exit_requested = 1;
    mre_lifecycle_set(rt, MRE_STATE_STOPPED, "app called vm_exit_app");
    return 0;
}

/* A NUL-ended ASCII string kept in guest heap memory for the app's lifetime. */
static u32 guest_cstr(mre_runtime *rt, const char *s)
{
    u32 n = 0;
    u32 p;
    while (s[n] != '\0') {
        n++;
    }
    p = mre_mem_alloc(rt, n + 1u);
    if (p != 0) {
        mcr_arm_write_bytes(&rt->cpu, p, s, n + 1u);
    }
    return p;
}

static u32 h_imei(mre_runtime *rt, const u32 *a)
{
    (void)a;
    if (rt->imei_str == 0) {
        rt->imei_str = guest_cstr(rt, "356000000000000");
    }
    return rt->imei_str;
}

static u32 h_imsi(mre_runtime *rt, const u32 *a)
{
    (void)a;
    if (rt->imsi_str == 0) {
        rt->imsi_str = guest_cstr(rt, "000000000000000");
    }
    return rt->imsi_str;
}

static void write_wstr(mre_runtime *rt, u32 at, const char *s)
{
    u32 i = 0;
    for (;;) {
        u8 raw[2];
        raw[0] = (u8)s[i];
        raw[1] = 0;
        mcr_arm_write_bytes(&rt->cpu, at + i * 2u, raw, 2);
        if (s[i] == '\0') {
            break;
        }
        i++;
    }
}

static u32 h_exec_filename(mre_runtime *rt, const u32 *a)
{
    if (a[0] == 0) {
        return (u32)-1;
    }
    write_wstr(rt, a[0], "e:\\app.vxp");
    return 0;
}

/* vm_get_vm_tag(short* filename, int tag_num, void* buf, int* buf_size):
 * the tags of this app's own container. GET_TAG_TRUE 1, NOT_FOUND -3,
 * INSUFFICIENT_BUF -1 (vmgettag.h). A NULL buf asks for the size. */
static u32 h_vm_tag(mre_runtime *rt, const u32 *a)
{
    const mcr_pk_tag *t = mcr_container_tag(&rt->container, (u16)a[1]);
    u32 cap = 0;
    if (t == MOS_NULL || a[3] == 0) {
        return (u32)-3;
    }
    mcr_arm_read_u32(&rt->cpu, a[3], &cap);
    if (a[2] == 0 || cap < t->value_size) {
        mcr_arm_write_u32(&rt->cpu, a[3], t->value_size);
        return a[2] == 0 ? 1u : (u32)-1;
    }
    if (t->offset + t->value_size > rt->file_size ||
        !mcr_arm_write_bytes(&rt->cpu, a[2], rt->file + t->offset, t->value_size)) {
        return 0;
    }
    mcr_arm_write_u32(&rt->cpu, a[3], t->value_size);
    return 1;
}

/* Bytes of the app's own file at an absolute offset, the one that
 * vm_get_resource_offset returns (vmres.h). */
static u32 file_bytes(mre_runtime *rt, u32 dst, u32 offset, u32 n)
{
    if (offset >= rt->file_size || dst == 0) {
        return 0;
    }
    if (offset + n > rt->file_size) {
        n = rt->file_size - offset;
    }
    return mcr_arm_write_bytes(&rt->cpu, dst, rt->file + offset, n) ? n : 0u;
}

/* vm_resource_get_data(data, offset, size): 0 on success (vmres.h). The
 * offset counts from the start of the resource block: Real Football passes
 * 0x8edb and only runs on when that is relative (absolute reads garbage). */
static u32 h_res_get_data(mre_runtime *rt, const u32 *a)
{
    return file_bytes(rt, a[0], rt->container.res_off + a[1], a[2]) == a[2] ? 0u : (u32)-1;
}

/* vm_resource_get_data_from_file(VMWSTR file, data, offset, size): only the
 * app's own file exists here, so the name is not checked. */
static u32 h_res_get_data_file(mre_runtime *rt, const u32 *a)
{
    return file_bytes(rt, a[1], rt->container.res_off + a[2], a[3]) == a[3] ? 0u : (u32)-1;
}

/* vm_get_resource_offset(char* res_name): absolute offset of a resource in
 * the app's file; 0 when there is none. */
static u32 res_offset(mre_runtime *rt, u32 name_addr)
{
    char name[MCR_PK_NAME_MAX];
    const mcr_pk_res *r;
    if (!mcr_arm_read_cstr(&rt->cpu, name_addr, name, sizeof(name))) {
        return 0;
    }
    r = mcr_container_res(&rt->container, name);
    return r != MOS_NULL ? r->offset : 0u;
}
static u32 h_res_offset(mre_runtime *rt, const u32 *a) { return res_offset(rt, a[0]); }
static u32 h_res_offset_file(mre_runtime *rt, const u32 *a) { return res_offset(rt, a[1]); }

static u32 h_language(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return 2u; /* ENGLISH */ }
static u32 h_system_drive(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return 'C'; }
static u32 h_card_drive(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return 'E'; }
static u32 h_one(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return 1; }

static u32 h_disk_free(mre_runtime *rt, const u32 *a)
{
    u8 raw[2];
    if (!mcr_arm_read_bytes(&rt->cpu, a[0], raw, 2)) {
        return 0;
    }
    return (raw[0] | 0x20u) == 'c' || (raw[0] | 0x20u) == 'e' ? 32u * 1024u * 1024u : 0u;
}

static u32 h_pmng_state(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return 1u; /* FOREGROUND */ }

/* ---------------------------------------------------------------- strings -- */

static u32 rd16(mre_runtime *rt, u32 at)
{
    u8 raw[2];
    return mcr_arm_read_bytes(&rt->cpu, at, raw, 2) ? (u32)raw[0] | ((u32)raw[1] << 8) : 0u;
}

static void wr16(mre_runtime *rt, u32 at, u32 v)
{
    u8 raw[2];
    raw[0] = (u8)v;
    raw[1] = (u8)(v >> 8);
    mcr_arm_write_bytes(&rt->cpu, at, raw, 2);
}

static u32 wlen(mre_runtime *rt, u32 s)
{
    u32 n = 0;
    if (s == 0) {
        return 0;
    }
    while (n < 65536u && rd16(rt, s + n * 2u) != 0) {
        n++;
    }
    return n;
}

static u32 h_wstrlen(mre_runtime *rt, const u32 *a) { return wlen(rt, a[0]); }

static u32 wcopy(mre_runtime *rt, u32 dst, u32 src, u32 max)
{
    u32 n = 0;
    while (n < max) {
        const u32 c = rd16(rt, src + n * 2u);
        if (c == 0) {
            break;
        }
        wr16(rt, dst + n * 2u, c);
        n++;
    }
    wr16(rt, dst + n * 2u, 0);
    return n;
}

static u32 h_wstrcpy(mre_runtime *rt, const u32 *a) { return wcopy(rt, a[0], a[1], 65535u); }
static u32 h_wstrncpy(mre_runtime *rt, const u32 *a) { return wcopy(rt, a[0], a[1], a[2]); }

static u32 h_wstrcat(mre_runtime *rt, const u32 *a)
{
    return wcopy(rt, a[0] + wlen(rt, a[0]) * 2u, a[1], 65535u);
}

static u32 h_wstrcmp(mre_runtime *rt, const u32 *a)
{
    u32 i;
    for (i = 0; i < 65536u; i++) {
        const u32 x = rd16(rt, a[0] + i * 2u), y = rd16(rt, a[1] + i * 2u);
        if (x != y) {
            return x < y ? (u32)-1 : 1u;
        }
        if (x == 0) {
            return 0;
        }
    }
    return 0;
}

static u32 h_wstarts_with(mre_runtime *rt, const u32 *a)
{
    u32 i;
    for (i = 0; i < 65536u; i++) {
        const u32 y = rd16(rt, a[1] + i * 2u);
        if (y == 0) {
            return 0;
        }
        if (rd16(rt, a[0] + i * 2u) != y) {
            return 1;
        }
    }
    return 1;
}

/* (VMWSTR dst, VMINT size_in_bytes, VMSTR src): bytes >= 0x80 become '?'
 * for ASCII; GB2312 double-byte characters are not mapped (no table yet) and
 * become '?' too (INFERRED stand-in). 0 success, -1 failure. */
static u32 to_ucs2(mre_runtime *rt, u32 dst, u32 size, u32 src, int gb)
{
    u32 i = 0, o = 0;
    if (dst == 0 || src == 0 || size < 2u) {
        return (u32)-1;
    }
    while (o + 1u < size / 2u) {
        u8 c;
        if (!mcr_arm_read_bytes(&rt->cpu, src + i, &c, 1) || c == 0) {
            break;
        }
        if (c >= 0x80u) {
            wr16(rt, dst + o * 2u, '?');
            i += gb ? 2u : 1u;
        } else {
            wr16(rt, dst + o * 2u, c);
            i++;
        }
        o++;
    }
    wr16(rt, dst + o * 2u, 0);
    return 0;
}

static u32 h_ascii_to_ucs2(mre_runtime *rt, const u32 *a) { return to_ucs2(rt, a[0], a[1], a[2], 0); }

/* vm_ucs2_string(VMSTR) -> VMWSTR. No prototype in the headers we have; the
 * vmio.h example passes its result straight to vm_get_disk_free_space, and
 * G-FLY passes it to vm_file_mkdir, so it returns a UCS-2 copy of an ASCII
 * string that the caller does not free. The copy lives in a runtime block
 * with two slots used in turn, so two results can be held at once (a source
 * and a destination path); a third call reuses the first slot. Up to 127
 * characters. */
#define UCS2_SLOT 256u
static u32 h_ucs2_string(mre_runtime *rt, const u32 *a)
{
    if (a[0] == 0) {
        return 0;
    }
    if (rt->ucs2_ring == 0) {
        rt->ucs2_ring = mre_mem_alloc(rt, 2u * UCS2_SLOT);
        if (rt->ucs2_ring == 0) {
            return 0;
        }
    }
    const u32 dst = rt->ucs2_ring + (rt->ucs2_next & 1u) * UCS2_SLOT;
    rt->ucs2_next++;
    return to_ucs2(rt, dst, UCS2_SLOT, a[0], 0) == 0 ? dst : 0;
}

/* vm_get_gmobi_language(void) -> two-letter code. Gmobi's own call, in no
 * header we have. What it returns is read from Gangnam Puzzle: it calls the
 * function only when vm_get_sym_entry finds it, copies the first two bytes of
 * the result into a 3-byte string and logs it as "sys lang: %s". So it is a
 * pointer to a language code; "en" matches vm_get_language (English). */
static u32 h_gmobi_language(mre_runtime *rt, const u32 *a)
{
    (void)a;
    if (rt->lang2_str == 0) {
        rt->lang2_str = guest_cstr(rt, "en");
    }
    return rt->lang2_str;
}

/* vm_get_sysconf / vm_get_app_state_list: in no header we have. Girl Tetris
 * passes a fresh buffer (128 and 8000 bytes), frees it right after, and runs
 * on whatever it got, so its layout matters nowhere we can see. The buffer is
 * left untouched and 0 returned, as before these rows existed; they are listed
 * so the gap is on record (evidence UNKNOWN) rather than silent. */
static u32 h_unknown_zero(mre_runtime *rt, const u32 *a)
{
    (void)rt;
    (void)a;
    return 0;
}
static u32 h_gb_to_ucs2(mre_runtime *rt, const u32 *a) { return to_ucs2(rt, a[0], a[1], a[2], 1); }

/* (VMSTR dst, VMINT size, VMWSTR src) */
static u32 h_ucs2_to_ascii(mre_runtime *rt, const u32 *a)
{
    u32 o = 0;
    if (a[0] == 0 || a[2] == 0 || a[1] == 0) {
        return (u32)-1;
    }
    while (o + 1u < a[1]) {
        const u32 c = rd16(rt, a[2] + o * 2u);
        u8 b;
        if (c == 0) {
            break;
        }
        b = (u8)(c < 0x80u ? c : '?');
        mcr_arm_write_bytes(&rt->cpu, a[0] + o, &b, 1);
        o++;
    }
    {
        const u8 z = 0;
        mcr_arm_write_bytes(&rt->cpu, a[0] + o, &z, 1);
    }
    return 0;
}

/* vm_chset_convert(src_type, dst_type, src, dst, dst_size): ASCII/UTF-8 <->
 * UCS-2 for the 7-bit range (ASCII 1, UTF8 37, UCS2 38 in vmchset.h). */
static u32 h_chset_convert(mre_runtime *rt, const u32 *a)
{
    const u32 from = a[0], to = a[1], src = a[2], dst = a[3], size = mre_arg(rt, 4);
    const int narrow_from = from == 1u || from == 37u || from == 25u;
    const int narrow_to = to == 1u || to == 37u || to == 25u;
    if (narrow_from && to == 38u) {
        return to_ucs2(rt, dst, size, src, from == 25u);
    }
    if (from == 38u && narrow_to) {
        const u32 args[3] = {dst, size, src};
        return h_ucs2_to_ascii(rt, args);
    }
    if (from == to && src != 0 && dst != 0 && size != 0) {
        u32 i;
        for (i = 0; i < size; i++) {
            u8 c = 0;
            mcr_arm_read_bytes(&rt->cpu, src + i, &c, 1);
            mcr_arm_write_bytes(&rt->cpu, dst + i, &c, 1);
            if (c == 0 && (from != 38u || (i & 1u))) {
                break;
            }
        }
        return 0;
    }
    return (u32)-1;
}

static u32 h_lower_case(mre_runtime *rt, const u32 *a)
{
    u32 i;
    for (i = 0; i < 65536u; i++) {
        u8 c = 0;
        if (!mcr_arm_read_bytes(&rt->cpu, a[1] + i, &c, 1)) {
            break;
        }
        if (c >= 'A' && c <= 'Z') {
            c = (u8)(c + 32u);
        }
        mcr_arm_write_bytes(&rt->cpu, a[0] + i, &c, 1);
        if (c == 0) {
            break;
        }
    }
    return 0;
}

static u32 h_ends_with(mre_runtime *rt, const u32 *a)
{
    char s1[256];
    char s2[256];
    u32 n1 = 0, n2 = 0;
    mcr_arm_read_cstr(&rt->cpu, a[0], s1, sizeof(s1));
    mcr_arm_read_cstr(&rt->cpu, a[1], s2, sizeof(s2));
    while (s1[n1] != '\0') n1++;
    while (s2[n2] != '\0') n2++;
    if (n2 > n1) {
        return 1;
    }
    return mre_streq(s1 + n1 - n2, s2) ? 0u : 1u;
}

/* ----------------------------------------------------------------- files -- */

static u32 h_file_open(mre_runtime *rt, const u32 *a) { return (u32)mre_fs_open(rt, a[0], a[1], a[2]); }
static u32 h_file_close(mre_runtime *rt, const u32 *a) { mre_fs_close(rt, (s32)a[0]); return 0; }
static u32 h_file_read(mre_runtime *rt, const u32 *a) { return (u32)mre_fs_read(rt, (s32)a[0], a[1], a[2], a[3]); }
static u32 h_file_write(mre_runtime *rt, const u32 *a) { return (u32)mre_fs_write(rt, (s32)a[0], a[1], a[2], a[3]); }
static u32 h_file_seek(mre_runtime *rt, const u32 *a) { return (u32)mre_fs_seek(rt, (s32)a[0], (s32)a[1], a[2]); }
static u32 h_file_tell(mre_runtime *rt, const u32 *a) { return (u32)mre_fs_tell(rt, (s32)a[0]); }
static u32 h_file_eof(mre_runtime *rt, const u32 *a) { return (u32)mre_fs_eof(rt, (s32)a[0]); }
static u32 h_file_size(mre_runtime *rt, const u32 *a) { return (u32)mre_fs_size(rt, (s32)a[0], a[1]); }
static u32 h_file_delete(mre_runtime *rt, const u32 *a) { return (u32)mre_fs_delete(rt, a[0]); }
static u32 h_file_rename(mre_runtime *rt, const u32 *a) { return (u32)mre_fs_rename(rt, a[0], a[1]); }
static u32 h_file_mkdir(mre_runtime *rt, const u32 *a) { return (u32)mre_fs_mkdir(rt, a[0]); }
static u32 h_file_rmdir(mre_runtime *rt, const u32 *a) { return (u32)mre_fs_rmdir(rt, a[0]); }
static u32 h_file_get_attr(mre_runtime *rt, const u32 *a) { return (u32)mre_fs_get_attr(rt, a[0]); }
static u32 h_file_set_attr(mre_runtime *rt, const u32 *a) { return (u32)mre_fs_set_attr(rt, a[0], a[1]); }
static u32 h_find_first(mre_runtime *rt, const u32 *a) { return (u32)mre_fs_find_first(rt, a[0], a[1], 0); }
static u32 h_find_next(mre_runtime *rt, const u32 *a) { return (u32)mre_fs_find_next(rt, a[1], 0); }
static u32 h_find_first_ext(mre_runtime *rt, const u32 *a) { return (u32)mre_fs_find_first(rt, a[0], a[1], 1); }
static u32 h_find_next_ext(mre_runtime *rt, const u32 *a) { return (u32)mre_fs_find_next(rt, a[1], 1); }

/* ----------------------------------------------------------------- sound -- */

/* No audio driver yet: playback calls succeed silently, so games run on.
 * MIDI returns handle 1; the end-of-play callback is never called. */
/* vmmm.h: vm_midi_play_by_bytes(midibuf, len, repeat, cb). The file is copied
 * out of guest memory and handed to the OS MIDI player (src/audio), which is
 * heard wherever the platform has a sound output (web emulator; not the
 * TA-1272 yet). The callback's event codes are not in the headers we have, so
 * it is never called rather than called with invented values. A file the
 * player rejects still gets a handle, as before, and stays silent.
 * The player copies the file into its own buffer, so it is read in place from
 * guest memory (no 48 KB staging copy). */
static u32 h_midi_play(mre_runtime *rt, const u32 *a)
{
    const u32 len = a[1];
    const u8 *smf = (a[0] == 0 || len == 0 || len > MOS_AUDIO_MIDI_CAP)
                        ? MOS_NULL : mcr_arm_region_of(&rt->cpu, a[0], len);
    if (smf == MOS_NULL) {
        return 1u;
    }
    const int h = mos_audio_midi_play(smf, len, (int)a[2]);
    return h > 0 ? (u32)h : 1u;
}

/* vm_midi_play's arguments are not in the headers read: stays silent. */
static u32 h_midi_silent(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return 1u; }

static u32 h_midi_stop(mre_runtime *rt, const u32 *a)
{
    (void)rt;
    mos_audio_midi_stop((int)a[0]);
    return 0;
}

static u32 h_midi_stop_all(mre_runtime *rt, const u32 *a)
{
    (void)rt;
    (void)a;
    mos_audio_stop_all();
    return 0;
}

static u32 h_midi_pause(mre_runtime *rt, const u32 *a)
{
    (void)rt;
    mos_audio_midi_pause((int)a[0], 1);
    return 0;
}

static u32 h_midi_resume(mre_runtime *rt, const u32 *a)
{
    (void)rt;
    mos_audio_midi_pause((int)a[0], 0);
    return 0;
}

static u32 h_midi_get_time(mre_runtime *rt, const u32 *a)
{
    if (a[1] != 0) {
        mcr_arm_write_u32(&rt->cpu, a[1], mos_audio_midi_time_ms((int)a[0]));
    }
    return 0;
}

static u32 h_res_load(mre_runtime *rt, const u32 *a) { return mre_res_load(rt, a[0], a[1]); }

static u32 h_app_log(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return 0; }

#define SY MRE_SUB_SYSTEM
#define ME MRE_SUB_MEMORY
#define TI MRE_SUB_TIMER
#define FI MRE_SUB_FILE
#define SO MRE_SUB_SOUND
#define RE MRE_SUB_RESOURCE
#define C MRE_EV_CONFIRMED
#define S MRE_EV_STRONGLY_SUPPORTED
#define I MRE_EV_INFERRED
#define U MRE_EV_UNKNOWN

const mre_row mre_rows_sys[] = {
    MRE_ROW("vm_malloc", ME, C, h_malloc, "vmstdlib.h: void* (int size); first-fit guest heap, zeroed"),
    MRE_ROW("vm_calloc", ME, C, h_malloc, "vmstdlib.h: void* (int size); zeroed"),
    MRE_ROW("vm_realloc", ME, C, h_realloc, "vmstdlib.h: (p, size); copies min(old, new) bytes"),
    MRE_ROW("vm_free", ME, C, h_free, "vmstdlib.h: frees the block; unknown pointers are ignored"),
    MRE_ROW("vm_global_malloc", ME, I, h_malloc, "same heap as vm_malloc"),
    MRE_ROW("vm_global_free", ME, I, h_free, "same heap as vm_free"),
    MRE_ROW("vm_get_malloc_stat", ME, C, h_malloc_stat, "vmsys.h: malloc_stat_t* {malloc_count, free_count, current, peak, fail_times}"),
    MRE_ROW("vm_get_mre_total_mem_size", ME, C, h_total_mem, "vmsys.h: VMUINT; the guest heap size"),
    MRE_ROW("vm_memcpy", ME, C, h_memcpy, "vmstdlib.h: (dst, src, count)"),

    MRE_ROW("vm_get_time", SY, C, h_get_time, "vmsys.h: vm_time_t {year, mon, day, hour, min, sec}; host clock + run time; 0"),
    MRE_ROW("vm_get_tick_count", SY, C, h_tick_count, "vmsys.h: ms since the app started"),
    MRE_ROW("vm_exit_app", SY, C, h_exit_app, "vmsys.h: void (void); stops the app after the current call"),
    MRE_ROW("vm_get_imei", SY, I, h_imei, "vmsys.h: VMSTR; a fixed placeholder, this OS has no modem"),
    MRE_ROW("vm_get_imsi", SY, I, h_imsi, "vmsys.h: VMSTR; a fixed placeholder (no SIM)"),
    MRE_ROW("vm_get_exec_filename", SY, I, h_exec_filename, "vmio.h: (VMWSTR out); \"e:\\\\app.vxp\""),
    MRE_ROW("vm_get_vm_tag", SY, C, h_vm_tag, "vmgettag.h: (file, tag, buf, int* size); this app's own container tags; 1 / -1 / -3"),
    MRE_ROW("vm_resource_get_data", RE, S, h_res_get_data, "vmres.h: (data, offset, size); offset from the resource block (Real Football); 0 on success"),
    MRE_ROW("vm_resource_get_data_from_file", RE, I, h_res_get_data_file, "vmres.h: (file, data, offset, size); the app's own file, offset as vm_resource_get_data"),
    MRE_ROW("vm_get_resource_offset", RE, S, h_res_offset, "vmres.h: (res_name) absolute offset in the app file, 0 if absent"),
    MRE_ROW("vm_get_resource_offset_from_file", RE, S, h_res_offset_file, "vmres.h: (file, res_name); absolute: the Mtone games vm_file_read the app file there"),
    MRE_ROW("vm_load_resource", RE, S, h_res_load, "vmres.h: (name, int* size); copy in guest heap"),
    MRE_ROW("vm_get_language", SY, C, h_language, "vmchset.h vm_language_t: ENGLISH (2)"),
    MRE_ROW("vm_get_system_driver", SY, C, h_system_drive, "vmio.h: drive letter 'C'"),
    MRE_ROW("vm_get_removeable_driver", SY, C, h_card_drive, "vmio.h: drive letter 'E' (memory card)"),
    MRE_ROW("vm_get_disk_free_space", SY, C, h_disk_free, "vmio.h: (VMWSTR drive); 32 MiB on C and E"),
    MRE_ROW("vm_switch_power_saving_mode", SY, C, h_zero, "vmsys.h: 0"),
    MRE_ROW("vm_is_support_pen_touch", SY, C, h_zero, "vmsys.h: 0, keypad phone"),
    MRE_ROW("vm_is_support_wifi", SY, C, h_zero, "0, no Wi-Fi"),
    MRE_ROW("vm_wifi_is_connected", SY, C, h_zero, "0"),
    MRE_ROW("vm_has_sim_card", SY, C, h_zero, "vmsim.h: 0, this OS runs without the modem"),
    MRE_ROW("vm_get_sim_card_status", SY, C, h_zero, "vmsim.h: VM_SIM_STATE_VACANT (0)"),
    MRE_ROW("vm_get_apn_info", SY, I, h_minus1, "no network: -1"),
    MRE_ROW("vm_get_sys_scene", SY, I, h_zero, "vmsys.h: 0"),
    MRE_ROW("vm_pmng_get_current_handle", SY, I, h_one, "vmpromng.h: process handle 1"),
    MRE_ROW("vm_pmng_state", SY, C, h_pmng_state, "vmpromng.h: VM_PMNG_FOREGROUND (1)"),
    MRE_ROW("vm_pmng_set_event_filter", SY, I, h_zero, "VM_PMNG_OP_OK (0)"),
    MRE_ROW("vm_pmng_restore_default_event_filter", SY, I, h_zero, "VM_PMNG_OP_OK (0)"),
    MRE_ROW("vm_pmng_send_app_sys_event", SY, I, h_zero, "VM_PMNG_OP_OK (0)"),
    MRE_ROW("vm_sm_load", SY, I, h_minus1, "vmsm.h: no shared modules on this OS: -1"),
    MRE_ROW("vm_sm_get_func_entry", SY, I, h_zero, "no shared modules: 0"),
    MRE_ROW("vm_sm_unload", SY, I, h_zero, "0"),
    MRE_ROW("vm_kbd_set_mode", SY, I, h_zero, "0"),
    MRE_ROW("vm_set_key_tone_state", SY, I, h_zero, "0"),
    MRE_ROW("vm_vibrator_once", SY, I, h_zero, "no vibrator driver: no effect"),
    MRE_ROW("vm_app_log", SY, C, h_app_log, "message stays in guest memory; the log hook shows the call"),

    MRE_ROW("vm_create_timer", TI, C, h_create_timer, "vmtimer.h: (ms, proc); id 1.., -1 when full"),
    MRE_ROW("vm_create_timer_ex", TI, C, h_create_timer, "vmtimer.h: same shape as vm_create_timer"),
    MRE_ROW("vm_delete_timer", TI, C, h_delete_timer, "vmtimer.h: 0 / -1; slot reused"),
    MRE_ROW("vm_delete_timer_ex", TI, C, h_delete_timer, "vmtimer.h: 0 / -1"),

    MRE_ROW("vm_wstrlen", SY, C, h_wstrlen, "vmstdlib.h: UCS-2 units to NUL"),
    MRE_ROW("vm_wstrcpy", SY, C, h_wstrcpy, "vmstdlib.h: returns units copied"),
    MRE_ROW("vm_wstrncpy", SY, C, h_wstrncpy, "vmstdlib.h: (dst, src, length)"),
    MRE_ROW("vm_wstrcat", SY, C, h_wstrcat, "vmstdlib.h: returns units copied"),
    MRE_ROW("vm_wstrcmp", SY, C, h_wstrcmp, "vmstdlib.h: <0, 0, >0"),
    MRE_ROW("vm_wstarts_with", SY, C, h_wstarts_with, "vmstdlib.h: 0 when a starts with b"),
    MRE_ROW("vm_ends_with", SY, C, h_ends_with, "vmstdlib.h: 0 when s1 ends with s2"),
    MRE_ROW("vm_lower_case", SY, C, h_lower_case, "vmstdlib.h: (dst, src) ASCII"),
    MRE_ROW("vm_ascii_to_ucs2", SY, C, h_ascii_to_ucs2, "vmchset.h: (dst, size_bytes, src); 0 / -1"),
    MRE_ROW("vm_ucs2_to_ascii", SY, C, h_ucs2_to_ascii, "vmchset.h: (dst, size, src); non-ASCII -> '?'"),
    MRE_ROW("vm_ucs2_string", SY, S, h_ucs2_string, "vmio.h example + G-FLY: ASCII -> UCS-2 copy, 2 runtime slots"),
    MRE_ROW("vm_is_support_keyborad", SY, C, h_one, "vmio.h: VMINT (void); TRUE, the phone has a keypad"),
    MRE_ROW("vm_get_gmobi_language", SY, I, h_gmobi_language, "no header; Gangnam Puzzle reads a 2-letter code: \"en\""),
    MRE_ROW("vm_get_sysconf", SY, U, h_unknown_zero, "no header; buffer layout unknown: untouched, 0"),
    MRE_ROW("vm_get_app_state_list", SY, U, h_unknown_zero, "no header; buffer layout unknown: untouched, 0"),
    MRE_ROW("vm_gb2312_to_ucs2", SY, I, h_gb_to_ucs2, "vmchset.h signature; ASCII kept, GB2312 characters -> '?' (no table yet)"),
    MRE_ROW("vm_chset_convert", SY, I, h_chset_convert, "vmchset.h: ASCII/UTF-8/GB2312 <-> UCS-2 for 7-bit text only"),

    MRE_ROW("vm_file_open", FI, C, h_file_open, "vmio.h: RAM file system; handle > 0 or -2"),
    MRE_ROW("vm_file_close", FI, C, h_file_close, "vmio.h"),
    MRE_ROW("vm_file_read", FI, C, h_file_read, "vmio.h: (h, data, len, *nread); bytes read"),
    MRE_ROW("vm_file_write", FI, C, h_file_write, "vmio.h: (h, data, len, *written); bytes written"),
    MRE_ROW("vm_file_commit", FI, C, h_zero, "vmio.h: RAM files are always committed: 0"),
    MRE_ROW("vm_file_seek", FI, C, h_file_seek, "vmio.h: BASE_BEGIN 1, CURR 2, END 3"),
    MRE_ROW("vm_file_tell", FI, C, h_file_tell, "vmio.h"),
    MRE_ROW("vm_file_is_eof", FI, C, h_file_eof, "vmio.h: 1 at the end"),
    MRE_ROW("vm_file_getfilesize", FI, C, h_file_size, "vmio.h: (h, VMUINT*); 0"),
    MRE_ROW("vm_file_delete", FI, C, h_file_delete, "vmio.h: 0 / -1"),
    MRE_ROW("vm_file_rename", FI, C, h_file_rename, "vmio.h: 0 / -1"),
    MRE_ROW("vm_file_mkdir", FI, C, h_file_mkdir, "vmio.h: 0, non-zero when it exists"),
    MRE_ROW("vm_file_rmdir", FI, C, h_file_rmdir, "vmio.h: 0 / -1"),
    MRE_ROW("vm_file_get_attributes", FI, C, h_file_get_attr, "vmio.h: -1 or VM_FS_ATTR_* (DIR 0x10, ARCHIVE 0x20)"),
    MRE_ROW("vm_file_set_attributes", FI, C, h_file_set_attr, "vmio.h: 0 / -1"),
    MRE_ROW("vm_find_first", FI, C, h_find_first, "vmio.h: (pattern, vm_fileinfo_t*); handle or -1"),
    MRE_ROW("vm_find_next", FI, C, h_find_next, "vmio.h: (handle, vm_fileinfo_t*); 0 or -1"),
    MRE_ROW("vm_find_close", FI, C, h_zero, "vmio.h"),
    MRE_ROW("vm_find_first_ext", FI, C, h_find_first_ext, "vmio.h: (pattern, vm_fileinfo_ext*)"),
    MRE_ROW("vm_find_next_ext", FI, C, h_find_next_ext, "vmio.h"),
    MRE_ROW("vm_find_close_ext", FI, C, h_zero, "vmio.h"),

    MRE_ROW("vm_get_filename", SY, C, mre_h_get_filename, "vmstdlib.h: (path, out) UCS-2, part after the last \\ or /"),
    MRE_ROW("vm_selector_run", FI, C, mre_h_selector_run, "vmio.h: no system file selector yet: VM_SELECTOR_ERR_NOT_SUPPORT (-2)"),
    MRE_ROW("vm_input_text", SY, C, mre_h_input_text, "vmio.h: no editor screen yet: <0 (failed to open)"),
    MRE_ROW("vm_input_text2", SY, C, mre_h_input_text, "vmio.h: no editor screen yet: <0"),
    MRE_ROW("vm_input_text3", SY, C, mre_h_input_text, "vmio.h: no editor screen yet: <0"),
    MRE_ROW("vm_input_set_editor_title", SY, C, mre_h_editor_title, "vmio.h: FALSE, no editor screen"),
    MRE_ROW("vm_sim_card_count", SY, C, mre_h_sim_count, "vmsim.h: VM_SIM_NO (0), no SIM stack"),
    MRE_ROW("vm_sms_get_box_size", SY, C, mre_h_sms_box_size, "vmsms.h: 0 messages, no SMS store"),
    MRE_ROW("vm_pmng_set_bg", SY, C, mre_h_pmng_set_bg, "vmpromng.h: one foreground app: VM_PMNG_NO_OP_IN_STATUS (-2)"),
    MRE_ROW("vm_pmng_get_process_property", SY, C, mre_h_pmng_property, "vmpromng.h: VM_PMNG_PROCESS_NO_EXISTS (-1)"),
    MRE_ROW("vm_start_app", SY, C, mre_h_start_app, "vmpromng.h: void; a second app is not started"),
    MRE_ROW("vm_start_native_browser", SY, C, mre_h_browser, "vmio.h: -2 not supported, no browser"),
    MRE_ROW("vm_create_camera_instance", SY, C, mre_h_cam_create, "vmcamera.h: no camera: VM_CAM_ERR_UNSUPPORT_OPERATION (-5)"),
    MRE_ROW("vm_camera_register_notify", SY, C, mre_h_cam_other, "vmcamera.h: VM_CAM_ERR_INVALID_CAM_HANDLE (-4)"),
    MRE_ROW("vm_camera_get_support_preview_size", SY, C, mre_h_cam_other, "vmcamera.h: -4, no handle"),
    MRE_ROW("vm_camera_set_preview_size", SY, C, mre_h_cam_other, "vmcamera.h: -4, no handle"),
    MRE_ROW("vm_camera_preview_start", SY, C, mre_h_cam_other, "vmcamera.h: -4, no handle"),
    MRE_ROW("vm_camera_preview_stop", SY, C, mre_h_cam_other, "vmcamera.h: -4, no handle"),
    MRE_ROW("vm_release_camera_instance", SY, C, mre_h_cam_other, "vmcamera.h: -4, no handle"),
    MRE_ROW("vm_editor_create", SY, C, mre_h_editor_create, "vmeditor.h: NULL, no native editor yet"),
    MRE_ROW("vm_editor_activate", SY, C, mre_h_editor_void, "vmeditor.h: void, NULL handle"),
    MRE_ROW("vm_editor_set_IME", SY, C, mre_h_editor_void, "vmeditor.h: void, NULL handle"),
    MRE_ROW("vm_editor_set_margin", SY, C, mre_h_editor_void, "vmeditor.h: void, NULL handle"),
    MRE_ROW("vm_editor_set_softkey", SY, C, mre_h_editor_void, "vmeditor.h: void, NULL handle"),
    MRE_ROW("vm_editor_set_bg_border_style", SY, C, mre_h_editor_void, "vmeditor.h: void, NULL handle"),
    MRE_ROW("vm_editor_set_multiline_text_font", SY, C, mre_h_editor_void, "vmeditor.h: void, NULL handle"),
    MRE_ROW("vm_editor_get_softkey_height", SY, C, mre_h_editor_void, "vmeditor.h: 0, no editor soft-key bar"),
    MRE_ROW("vm_sprintf", SY, C, mre_h_sprintf, "vmstdlib.h: (buf, fmt, ...) integer printf, %f from IEEE bits"),
    MRE_ROW("vm_vsprintf", SY, C, mre_h_vsprintf, "vmstdlib.h: (buf, fmt, va_list) AAPCS va_list = arg pointer"),
    MRE_ROW("vm_mul_lang_set_lang", SY, C, mre_h_lang_set, "vmmullang.h: 1..3 accepted (ENG/CHS/CHT), else 0"),
    MRE_ROW("vm_mul_lang_get_lang", SY, C, mre_h_lang_get, "vmmullang.h: last set, VM_LANG_ENG (1) by default"),
    MRE_ROW("vm_set_volume", SO, I, h_zero, "vmmm.h: no audio driver yet; no effect"),
    MRE_ROW("vm_midi_play_by_bytes", SO, I, h_midi_play, "vmmm.h: OS MIDI player (src/audio); handle >= 1, callback never called"),
    MRE_ROW("vm_midi_play_by_bytes_ex", SO, I, h_midi_play, "vmmm.h: same as vm_midi_play_by_bytes"),
    MRE_ROW("vm_midi_play", SO, I, h_midi_silent, "vmmm.h: arguments unknown, silent, handle 1"),
    MRE_ROW("vm_midi_stop", SO, I, h_midi_stop, "vmmm.h: stops that handle"),
    MRE_ROW("vm_midi_stop_all", SO, I, h_midi_stop_all, "vmmm.h: stops all sound"),
    MRE_ROW("vm_midi_pause", SO, I, h_midi_pause, "vmmm.h: 0"),
    MRE_ROW("vm_midi_resume", SO, I, h_midi_resume, "vmmm.h: 0"),
    MRE_ROW("vm_midi_get_time", SO, I, h_midi_get_time, "vmmm.h: (handle, *ms) writes ms played"),
    MRE_ROW("vm_audio_play_bytes", SO, I, h_zero, "vmmm.h: VM_AUDIO_SUCCEED (0), silent"),
    MRE_ROW("vm_audio_play_file", SO, I, h_zero, "vmmm.h: VM_AUDIO_SUCCEED (0), silent"),
    MRE_ROW("vm_audio_stop", SO, I, h_zero, "vmmm.h: 0"),
    MRE_ROW("vm_audio_pause", SO, I, h_zero, "vmmm.h: 0"),
    MRE_ROW("vm_audio_resume", SO, I, h_zero, "vmmm.h: 0"),
    MRE_ROW("vm_audio_get_time", SO, I, h_zero, "vmmm.h: 0"),
    MRE_ROW("vm_audio_bytes_duration", SO, I, h_zero, "vmmm.h: 0"),
    MRE_ROW("vm_audio_suspend_bg_play", SO, I, h_zero, "vmmm.h: no effect"),
    MRE_ROW("vm_audio_resume_bg_play", SO, I, h_zero, "vmmm.h: no effect"),
};

const u16 mre_rows_sys_count = (u16)(sizeof(mre_rows_sys) / sizeof(mre_rows_sys[0]));
