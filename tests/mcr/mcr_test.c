/* Host tests for MCR.
 *
 * The VXP files used here are built byte by byte in this file, from the layout
 * measured on real MRE apps (ELF32 ET_DYN + .vm_res with an "mre-2.0" end
 * record + a vm_entry symbol). No third-party binary is copied into the repo
 * and no guest code is executed: the runtime is driven through the test-only
 * backend and through the exported vm_* entry points.
 */
#include <stdio.h>
#include <string.h>

#include "mcr.h"
#include "mcr_arm.h"
#include "mcr_app.h"
#include "mcr_api.h"
#include "mcr_backend.h"
#include "mcr_diag.h"
#include "mcr_fs.h"
#include "mcr_gfx.h"
#include "mcr_input.h"
#include "mcr_mem.h"
#include "mcr_res.h"
#include "mcr_time.h"
#include "mcr_vxp.h"
#include "mre_internal.h"
#include "mre_runtime.h"
#include "mre_jpeg.h"
#include "jpeg_fixture.h"
#include "mos_audio.h"
#include "mos_clip.h"
#include "../mp3_fixture.h"
#include "mos_fb.h"
#include "mos_platform.h"
#include "armprog/prog.h"
#include "armprog_fixture.h"
#include "zlib_fixtures.h"
#include "elfapp_fixture.h"

static int g_checks;
static int g_fails;

/* One backing block for every runtime test: the HOST profile asks for a 4 MB
 * arena plus 48 slots, so anything smaller is refused by design. */
static u8 g_backing[8u * 1024u * 1024u];

#define CHECK(cond)                                                        \
    do {                                                                   \
        g_checks++;                                                        \
        if (!(cond)) {                                                     \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
            g_fails++;                                                     \
        }                                                                  \
    } while (0)

#define CHECK_EQ(a, e)                                                     \
    do {                                                                   \
        g_checks++;                                                        \
        long a_ = (long)(a);                                               \
        long e_ = (long)(e);                                               \
        if (a_ != e_) {                                                    \
            printf("FAIL %s:%d: %s == %ld, expected %ld\n", __FILE__,      \
                   __LINE__, #a, a_, e_);                                  \
            g_fails++;                                                     \
        }                                                                  \
    } while (0)

/* ---------------------------------------------------------------- */
/* VXP builder                                                       */
/* ---------------------------------------------------------------- */

typedef struct {
    u32 size;
    u32 off_text;
    u32 off_vmres;
    u32 off_strtab;
    u32 off_symtab;
    u32 res_off_field;
    u32 marker_off;
    u32 sym_name_field;
    u32 sym_value_field;
} vxp_layout;

static void w16(u8 *b, u32 o, u16 v)
{
    b[o] = (u8)(v & 0xFF);
    b[o + 1] = (u8)(v >> 8);
}

static void w32(u8 *b, u32 o, u32 v)
{
    b[o] = (u8)(v & 0xFF);
    b[o + 1] = (u8)((v >> 8) & 0xFF);
    b[o + 2] = (u8)((v >> 16) & 0xFF);
    b[o + 3] = (u8)((v >> 24) & 0xFF);
}

static u32 rd32(const u8 *b, u32 o)
{
    return (u32)b[o] | ((u32)b[o + 1] << 8) | ((u32)b[o + 2] << 16) | ((u32)b[o + 3] << 24);
}

static void section(u8 *b, u32 shoff, int i, u32 name, u32 type, u32 off, u32 size,
                    u32 link, u32 entsize)
{
    u32 s = shoff + (u32)i * 40;
    w32(b, s + 0, name);
    w32(b, s + 4, type);
    w32(b, s + 8, 0);
    w32(b, s + 12, 0);
    w32(b, s + 16, off);
    w32(b, s + 20, size);
    w32(b, s + 24, link);
    w32(b, s + 28, 0);
    w32(b, s + 32, 4);
    w32(b, s + 36, entsize);
}

/* Builds one valid VXP. Returns its size, 0 when cap is too small. */
static u32 build_vxp(u8 *b, u32 cap, vxp_layout *L)
{
    static const char shstr[] = "\0.text\0.symtab\0.strtab\0.vm_res\0.shstrtab\0";
    const u32 shstr_len = (u32)sizeof(shstr);
    u32 off_text = 52;
    u32 off_strtab = off_text + 16;
    u32 off_symtab = off_strtab + 16;
    u32 off_vmres = off_symtab + 32;
    u32 off_shstr = off_vmres + 32;
    u32 shoff = (off_shstr + shstr_len + 3u) & ~3u;
    u32 size = shoff + 6u * 40u;
    u32 i;

    if (size > cap) {
        return 0;
    }
    for (i = 0; i < cap; i++) {
        b[i] = 0;
    }

    /* .text: 16 bytes of recognisable payload */
    for (i = 0; i < 16; i++) {
        b[off_text + i] = (u8)(0xA0 + i);
    }

    /* .strtab: "\0vm_entry\0" */
    b[off_strtab] = 0;
    memcpy(b + off_strtab + 1, "vm_entry", 8);

    /* .symtab: null symbol + vm_entry (odd st_value = Thumb) */
    w32(b, off_symtab + 16 + 0, 1);
    w32(b, off_symtab + 16 + 4, 9);
    w32(b, off_symtab + 16 + 8, 16);
    b[off_symtab + 16 + 12] = 0x12;
    b[off_symtab + 16 + 13] = 0;
    w16(b, off_symtab + 16 + 14, 1);

    /* .vm_res: "res.bin" + offset + size, then the "mre-2.0" end record */
    memcpy(b + off_vmres, "res.bin", 7);
    w32(b, off_vmres + 8, off_text);
    w32(b, off_vmres + 12, 16);
    memcpy(b + off_vmres + 16, "mre-2.0", 7);
    w32(b, off_vmres + 24, 0);
    w32(b, off_vmres + 28, 0);

    memcpy(b + off_shstr, shstr, shstr_len);

    /* ELF header */
    b[0] = 0x7F;
    b[1] = 'E';
    b[2] = 'L';
    b[3] = 'F';
    b[4] = 1;   /* ELFCLASS32 */
    b[5] = 1;   /* ELFDATA2LSB */
    b[6] = 1;   /* EV_CURRENT */
    w16(b, 16, 3);    /* ET_DYN */
    w16(b, 18, 40);   /* EM_ARM */
    w32(b, 20, 1);
    w32(b, 24, 9);    /* e_entry */
    w32(b, 28, 0);
    w32(b, 32, shoff);
    w16(b, 40, 52);
    w16(b, 42, 0);
    w16(b, 44, 0);
    w16(b, 46, 40);
    w16(b, 48, 6);
    w16(b, 50, 5);    /* .shstrtab */

    section(b, shoff, 1, 1, 1, off_text, 16, 0, 0);
    section(b, shoff, 2, 7, 2, off_symtab, 32, 3, 16);
    section(b, shoff, 3, 15, 3, off_strtab, 16, 0, 0);
    section(b, shoff, 4, 23, 1, off_vmres, 32, 0, 0);
    section(b, shoff, 5, 31, 3, off_shstr, shstr_len, 0, 0);

    if (L != NULL) {
        L->size = size;
        L->off_text = off_text;
        L->off_vmres = off_vmres;
        L->off_strtab = off_strtab;
        L->off_symtab = off_symtab;
        L->res_off_field = off_vmres + 8;
        L->marker_off = off_vmres + 16;
        L->sym_name_field = off_symtab + 16;
        L->sym_value_field = off_symtab + 20;
    }
    return size;
}

/* ---------------------------------------------------------------- */
/* fake platform                                                     */
/* ---------------------------------------------------------------- */

static int g_key_queue[8];
static int g_key_head;
static int g_key_tail;
static u32 g_now_ms;
static int g_panel_pushes;

static void fake_uart(const char *d, unsigned n) { (void)d; (void)n; }
static void fake_panel(const u16 *p, int w, int h) { (void)p; (void)w; (void)h; g_panel_pushes++; }
static u32 fake_millis(void) { return g_now_ms; }
static void fake_halt(void) {}
static int fake_settings_read(u8 *dst, int cap) { (void)dst; (void)cap; return 0; }
static int fake_settings_write(const u8 *src, int len) { (void)src; (void)len; return 0; }

static int fake_key_poll(void)
{
    if (g_key_head == g_key_tail) {
        return MOS_KEY_NONE;
    }
    return g_key_queue[g_key_head++ % 8];
}

static const mos_platform g_plat = {
    .uart_write = fake_uart,
    .panel_present = fake_panel,
    .key_poll = fake_key_poll,
    .millis = fake_millis,
    .halt = fake_halt,
    .settings_read = fake_settings_read,
    .settings_write = fake_settings_write
};

/* The OS core (mos_log, mos_settings) reads this global; MCR itself is given
 * the same table through mcr_runtime_init. */
const mos_platform *mos_plat = &g_plat;

static void key_push(int k)
{
    if (g_key_tail - g_key_head < 8) {
        g_key_queue[g_key_tail++ % 8] = k;
    }
}

/* ---------------------------------------------------------------- */
/* tests                                                             */
/* ---------------------------------------------------------------- */

static void test_parse(void)
{
    static u8 buf[1024];
    vxp_layout L;
    mcr_meta meta;
    u32 n = build_vxp(buf, sizeof(buf), &L);

    CHECK(n > 52);
    CHECK_EQ(mcr_vxp_parse(buf, n, &meta), MCR_OK);
    CHECK_EQ(meta.format, MCR_FMT_ELF_VXP);
    CHECK_EQ(meta.e_type, 3);
    CHECK_EQ(meta.e_machine, 40);
    CHECK_EQ(meta.arch, MCR_ARCH_THUMB);
    CHECK_EQ(meta.has_entry_symbol, 1);
    CHECK_EQ(meta.entry_value, 9);
    CHECK_EQ(meta.entry_size, 16);
    CHECK_EQ(meta.has_vm_res, 1);
    CHECK_EQ(meta.has_end_marker, 1);
    CHECK_EQ(meta.res_count, 1);
    CHECK(strcmp(meta.res[0].name, "res.bin") == 0);
    CHECK_EQ(meta.res[0].offset, L.off_text);
    CHECK_EQ(meta.res[0].size, 16);
    CHECK(mcr_meta_find(&meta, "res.bin") != NULL);
    CHECK(mcr_meta_find(&meta, "nope.bin") == NULL);
    CHECK(mcr_meta_res(&meta, 99) == NULL);
    CHECK_EQ(mcr_vxp_validate(buf, n, &meta, NULL), MCR_OK);

    /* ARM state instead of Thumb */
    w32(buf, L.sym_value_field, 8);
    CHECK_EQ(mcr_vxp_parse(buf, n, &meta), MCR_OK);
    CHECK_EQ(meta.arch, MCR_ARCH_ARM);
    w32(buf, L.sym_value_field, 9);

    /* no vm_entry symbol: still a VXP, but nothing to jump to */
    w32(buf, L.sym_name_field, 0);
    CHECK_EQ(mcr_vxp_parse(buf, n, &meta), MCR_OK);
    CHECK_EQ(meta.has_entry_symbol, 0);
    CHECK_EQ(meta.res_count, 1);
    w32(buf, L.sym_name_field, 1);
}

static void test_parse_bad(void)
{
    static u8 buf[1024];
    vxp_layout L;
    mcr_meta meta;
    u32 n = build_vxp(buf, sizeof(buf), &L);

    /* not ELF at all */
    buf[1] = 'X';
    CHECK_EQ(mcr_vxp_parse(buf, n, &meta), MCR_ERR_FORMAT);
    CHECK_EQ(meta.format, MCR_FMT_UNKNOWN);
    buf[1] = 'E';

    /* ELF but no .vm_res: a valid ELF that is not an MRE app */
    {
        /* rename the section in the section-name table */
        u32 shoff = rd32(buf, 32);
        u32 nameoff = rd32(buf, shoff + 4u * 40u);   /* relative to .shstrtab */
        u32 strbase = rd32(buf, shoff + 5u * 40u + 16u);
        buf[strbase + nameoff + 2] = 'z';   /* ".vm_res" -> ".vz_res" */
    }
    CHECK_EQ(mcr_vxp_parse(buf, n, &meta), MCR_ERR_FORMAT);
    CHECK_EQ(meta.format, MCR_FMT_ELF_OTHER);
}

static void test_validate_bad(void)
{
    static u8 buf[1024];
    vxp_layout L;
    mcr_meta meta;
    u32 n = build_vxp(buf, sizeof(buf), &L);
    u32 bad = 0;

    CHECK_EQ(mcr_vxp_parse(buf, n, &meta), MCR_OK);

    /* resource offset outside the file */
    w32(buf, L.res_off_field, 0xFFFFFF00u);
    CHECK_EQ(mcr_vxp_parse(buf, n, &meta), MCR_OK);
    CHECK_EQ(mcr_vxp_validate(buf, n, &meta, &bad), MCR_ERR_RANGE);
    CHECK_EQ(bad, 0xFFFFFF00u);
    w32(buf, L.res_off_field, L.off_text);

    /* end marker removed: the table was cut or is not an MRE table */
    CHECK_EQ(mcr_vxp_parse(buf, n, &meta), MCR_OK);
    buf[L.marker_off] = 'x';
    CHECK_EQ(mcr_vxp_parse(buf, n, &meta), MCR_OK);
    CHECK_EQ(mcr_vxp_validate(buf, n, &meta, NULL), MCR_ERR_FORMAT);
    buf[L.marker_off] = 'm';

    /* size ceiling is checked before anything else */
    CHECK_EQ(mcr_vxp_parse(buf, n, &meta), MCR_OK);
    CHECK_EQ(mcr_vxp_validate(buf, MCR_MAX_VXP_BYTES + 1u, &meta, NULL), MCR_ERR_LIMIT);

    /* zero-length file */
    CHECK_EQ(mcr_vxp_parse(buf, 0, &meta), MCR_ERR_FORMAT);
    CHECK_EQ(mcr_vxp_validate(buf, 0, &meta, NULL), MCR_ERR_FORMAT);
}

static void test_memory(void)
{
    static u8 backing[1024 * 1024];
    mcr_mem mem;
    mcr_mem_stats st;
    const mcr_profile *p = mcr_profile_get(MCR_PROFILE_48MB);
    void *a, *b, *slot1, *slot2;

    CHECK(p != NULL);
    CHECK_EQ(mcr_mem_init(&mem, p, backing, sizeof(backing)), MCR_OK);
    CHECK_EQ(mcr_mem_used(&mem), 0);
    CHECK_EQ(mcr_mem_low(&mem), 0);

    a = mcr_mem_alloc(&mem, MCR_TAG_APP, 1000);
    CHECK(a != NULL);
    CHECK_EQ(mcr_mem_used(&mem), 1000);
    b = mcr_mem_alloc(&mem, MCR_TAG_APP, 1000);
    CHECK(b != NULL);
    CHECK(b > a);
    CHECK_EQ(mcr_mem_used(&mem), 2000);

    /* the arena is 512 KB: a 1 MB request must fail and change nothing */
    CHECK(mcr_mem_alloc(&mem, MCR_TAG_RES, 1024u * 1024u) == NULL);
    CHECK_EQ(mcr_mem_used(&mem), 2000);
    CHECK_EQ(mem.stats.failures, 1);

    slot1 = mcr_mem_pool_get(&mem, MCR_TAG_GFX);
    slot2 = mcr_mem_pool_get(&mem, MCR_TAG_GFX);
    CHECK(slot1 != NULL && slot2 != NULL && slot1 != slot2);
    CHECK_EQ(mcr_mem_check_leaks(&mem, &st), 1);
    CHECK_EQ(st.pool_live, 2);
    CHECK_EQ(mcr_mem_pool_put(&mem, MCR_TAG_GFX, slot1), MCR_OK);
    CHECK_EQ(mcr_mem_pool_put(&mem, MCR_TAG_GFX, slot1), MCR_ERR_RANGE);
    CHECK_EQ(mcr_mem_pool_put(&mem, MCR_TAG_GFX, slot2), MCR_OK);
    CHECK_EQ(mcr_mem_check_leaks(&mem, &st), 0);

    /* a pointer from outside the pool is refused, not written */
    {
        int local = 0;
        CHECK_EQ(mcr_mem_pool_put(&mem, MCR_TAG_GFX, &local), MCR_ERR_RANGE);
    }

    CHECK_EQ(mcr_mem_arena_reset(&mem), 2000);
    CHECK_EQ(mcr_mem_used(&mem), 0);
    CHECK(mem.stats.peak >= 2000);

    /* a buffer too small for the profile is refused up front */
    CHECK_EQ(mcr_mem_init(&mem, p, backing, 64 * 1024), MCR_ERR_NO_MEM);
}

static void test_gfx(void)
{
    static u16 fb_pixels[240 * 320];
    static u8 backing[1024 * 1024];
    mos_fb fb;
    mcr_mem mem;
    mcr_gfx g;
    const mcr_profile *p = mcr_profile_get(MCR_PROFILE_48MB);
    int l0, l1, l2;
    int handles[2];
    int x = 0, y = 0, w = 0, h = 0;

    mos_fb_attach(&fb, fb_pixels, 240, 320);
    mos_fb_clear(&fb, 0);
    CHECK_EQ(mcr_mem_init(&mem, p, backing, sizeof(backing)), MCR_OK);
    CHECK_EQ(mcr_gfx_init(&g, &mem, p, &fb), MCR_OK);

    l0 = mcr_gfx_create_layer(&g, 0, 0, 240, 320, MCR_GFX_NO_TRANS);
    CHECK(l0 >= 0);
    CHECK_EQ(mcr_gfx_create_layer(&g, 0, 0, 240, 320, MCR_GFX_NO_TRANS), -MCR_ERR_NO_MEM);

    CHECK_EQ(mcr_gfx_clear(&g, l0, 0x1234), MCR_OK);
    handles[0] = l0;
    CHECK_EQ(mcr_gfx_flush(&g, handles, 1), MCR_OK);
    CHECK_EQ(fb.pixels[0], 0x1234);
    CHECK_EQ(fb.pixels[240 * 320 - 1], 0x1234);
    CHECK_EQ(mcr_gfx_take_dirty(&g, &x, &y, &w, &h), 1);
    CHECK_EQ(x, 0);
    CHECK_EQ(y, 0);
    CHECK_EQ(w, 240);
    CHECK_EQ(h, 320);
    CHECK_EQ(mcr_gfx_take_dirty(&g, &x, &y, &w, &h), 0);
    CHECK_EQ(mcr_gfx_delete_layer(&g, l0), MCR_OK);
    CHECK_EQ(mcr_gfx_delete_layer(&g, l0), MCR_ERR_STATE);

    /* layer limit comes from the profile (2 at 48 MB) */
    l0 = mcr_gfx_create_layer(&g, 0, 0, 8, 8, MCR_GFX_NO_TRANS);
    l1 = mcr_gfx_create_layer(&g, 8, 8, 8, 8, 0xF800);
    CHECK(l0 >= 0 && l1 >= 0);
    l2 = mcr_gfx_create_layer(&g, 16, 16, 8, 8, MCR_GFX_NO_TRANS);
    CHECK_EQ(l2, -MCR_ERR_LIMIT);

    /* transparency: one transparent pixel of the upper layer leaves the pixel
     * of the layer below intact, and the rest of the upper layer is drawn. */
    CHECK_EQ(mcr_gfx_fill(&g, l0, 0, 0, 8, 8, 0x0001), MCR_OK);
    CHECK_EQ(mcr_gfx_fill(&g, l1, 0, 0, 8, 8, 0x07E0), MCR_OK);
    CHECK_EQ(mcr_gfx_fill(&g, l1, 0, 0, 1, 1, 0xF800), MCR_OK);
    handles[0] = l0;
    handles[1] = l1;
    CHECK_EQ(mcr_gfx_flush(&g, handles, 2), MCR_OK);
    CHECK_EQ(fb.pixels[8 * 240 + 8], 0x1234);   /* l1 at (8,8): transparent, so
                                                 * the framebuffer keeps the
                                                 * value from the earlier flush */
    CHECK_EQ(fb.pixels[8 * 240 + 9], 0x07E0);   /* next pixel is drawn          */
    CHECK_EQ(fb.pixels[0], 0x0001);             /* l0 at (0,0)                  */
    CHECK_EQ(mcr_gfx_delete_layer(&g, l0), MCR_OK);
    CHECK_EQ(mcr_gfx_delete_layer(&g, l1), MCR_OK);

    /* out-of-order handles are ignored, not fatal */
    CHECK_EQ(mcr_gfx_flush(&g, handles, 1), MCR_OK);
    CHECK_EQ(mcr_gfx_flush(&g, NULL, 1), MCR_ERR_ARG);
}

static int g_key_events;
static int g_last_event;
static int g_last_code;

static void key_handler(int event, int code)
{
    g_key_events++;
    g_last_event = event;
    g_last_code = code;
}

static void test_input(void)
{
    mcr_input in;
    static const struct { int mos; int vm; } map[] = {
        { MOS_KEY_UP, MCR_KEY_UP }, { MOS_KEY_DOWN, MCR_KEY_DOWN },
        { MOS_KEY_LEFT, MCR_KEY_LEFT }, { MOS_KEY_RIGHT, MCR_KEY_RIGHT },
        { MOS_KEY_OK, MCR_KEY_OK }, { MOS_KEY_SOFT_LEFT, MCR_KEY_LEFT_SOFTKEY },
        { MOS_KEY_SOFT_RIGHT, MCR_KEY_RIGHT_SOFTKEY }, { MOS_KEY_BACK, MCR_KEY_BACK },
        { MOS_KEY_0, MCR_KEY_NUM0 }, { MOS_KEY_5, MCR_KEY_NUM0 + 5 },
        { MOS_KEY_9, MCR_KEY_NUM9 }, { MOS_KEY_STAR, MCR_KEY_STAR },
        { MOS_KEY_HASH, MCR_KEY_POUND }
    };
    int i;

    CHECK_EQ(mcr_input_init(&in), MCR_OK);
    for (i = 0; i < (int)(sizeof(map) / sizeof(map[0])); i++) {
        CHECK_EQ(mcr_input_map_key(map[i].mos), map[i].vm);
    }
    CHECK_EQ(mcr_input_map_key(MOS_KEY_NONE), 0);
    CHECK_EQ(mcr_input_map_key(999), 0);

    /* no handler: the event is dropped, not lost silently in a counter only */
    CHECK_EQ(mcr_input_post(&in, MOS_KEY_OK, 1), MCR_ERR_STATE);
    CHECK_EQ(in.dropped, 1);

    CHECK_EQ(mcr_input_set_handler(&in, key_handler), MCR_OK);
    CHECK_EQ(mcr_input_post(&in, MOS_KEY_OK, 1), MCR_OK);
    CHECK_EQ(g_key_events, 1);
    CHECK_EQ(g_last_event, MCR_KEY_EVENT_DOWN);
    CHECK_EQ(g_last_code, MCR_KEY_OK);
    CHECK_EQ(mcr_input_post(&in, MOS_KEY_OK, 0), MCR_OK);
    CHECK_EQ(g_last_event, MCR_KEY_EVENT_UP);

    /* draining the HAL hook delivers DOWN then UP for each press */
    g_key_head = g_key_tail = 0;
    key_push(MOS_KEY_1);
    key_push(MOS_KEY_HASH);
    g_key_events = 0;
    CHECK_EQ(mcr_input_poll(&in, &g_plat), 4);
    CHECK_EQ(g_key_events, 4);

    /* an unmapped key is refused and counted */
    CHECK_EQ(mcr_input_post(&in, 999, 1), MCR_ERR_UNSUPPORTED);
    CHECK_EQ(mcr_input_set_handler(&in, NULL), MCR_OK);
}

static int g_timer_hits;
static void timer_cb(int id, void *ctx)
{
    (void)id;
    g_timer_hits += ctx != NULL ? 2 : 1;
}

static void test_time(void)
{
    mcr_time t;
    int id, periodic;

    g_now_ms = 1000;
    CHECK_EQ(mcr_time_init(&t, &g_plat), MCR_OK);
    CHECK_EQ(mcr_time_now(&t), 1000);
    CHECK_EQ(mcr_time_start(&t, 0, 0, timer_cb, NULL), -MCR_ERR_ARG);

    g_timer_hits = 0;
    id = mcr_time_start(&t, 100, 0, timer_cb, (void *)1);
    CHECK(id >= 0);
    CHECK_EQ(mcr_time_tick(&t, 1050), 0);
    CHECK_EQ(g_timer_hits, 0);
    CHECK_EQ(mcr_time_tick(&t, 1100), 1);
    CHECK_EQ(g_timer_hits, 2);          /* ctx != NULL -> 2 per hit */
    CHECK_EQ(mcr_time_tick(&t, 1200), 0); /* one-shot is gone */
    CHECK_EQ(mcr_time_stop(&t, id), MCR_ERR_STATE);

    periodic = mcr_time_start(&t, 100, 1, timer_cb, NULL);
    CHECK(periodic >= 0);
    CHECK_EQ(mcr_time_tick(&t, 1300), 1);
    CHECK_EQ(mcr_time_tick(&t, 1400), 1);
    CHECK_EQ(mcr_time_stop(&t, periodic), MCR_OK);

    /* wrap-safe: a timer started near 2^32 must still fire after the wrap */
    g_now_ms = 0xFFFFFF00u;
    CHECK_EQ(mcr_time_init(&t, &g_plat), MCR_OK);
    CHECK(mcr_time_start(&t, 0x200, 0, timer_cb, NULL) >= 0);
    /* 0xFFFFFF00 + 0x200 wraps to 0x00000100, so 0x150 is due and 0x50 is not */
    CHECK_EQ(mcr_time_tick(&t, 0x00000050u), 0);
    CHECK_EQ(mcr_time_tick(&t, 0x00000150u), 1);
}

static void test_files_and_resources(void)
{
    static u8 img[1024];
    static u8 data[64];
    vxp_layout L;
    u32 n = build_vxp(img, sizeof(img), &L);
    mcr_meta meta;
    mcr_mem mem;
    mcr_fs fs;
    mcr_res res;
    mcr_fs_source src;
    const mcr_profile *p = mcr_profile_get(MCR_PROFILE_HOST);
    u32 got = 0, cursor = 0;
    int h;

    CHECK_EQ(mcr_vxp_parse(img, n, &meta), MCR_OK);
    mcr_fs_source_from_memory(&src, img, n);
    CHECK_EQ(mcr_fs_init(&fs, &src), MCR_OK);
    CHECK_EQ(mcr_mem_init(&mem, p, g_backing, sizeof(g_backing)), MCR_OK);
    CHECK_EQ(mcr_res_init(&res, &mem, p, &fs), MCR_OK);

    h = mcr_fs_open(&fs, &src, 0, n, 0);
    CHECK(h >= 0);
    CHECK_EQ(mcr_fs_read(&fs, h, data, 4, &got), MCR_OK);
    CHECK_EQ(got, 4);
    CHECK(data[0] == 0x7F && data[1] == 'E');
    CHECK_EQ(mcr_fs_tell(&fs, h), 4);
    CHECK_EQ(mcr_fs_seek(&fs, h, n + 1), MCR_ERR_RANGE);
    CHECK_EQ(mcr_fs_seek(&fs, h, n), MCR_OK);
    CHECK_EQ(mcr_fs_read(&fs, h, data, 4, &got), MCR_OK);
    CHECK_EQ(got, 0);    /* clean EOF */
    CHECK_EQ(mcr_fs_write(&fs, h, data, 4, NULL), MCR_ERR_UNSUPPORTED);
    CHECK_EQ(mcr_fs_close(&fs, h), MCR_OK);
    CHECK_EQ(mcr_fs_close(&fs, h), MCR_ERR_STATE);

    /* a range past the source is refused before a byte is read */
    CHECK_EQ(mcr_fs_open(&fs, &src, n - 2, 4, 0), -MCR_ERR_RANGE);

    /* resource read: exactly the 16 bytes at .text */
    CHECK_EQ(mcr_res_read(&res, &meta, "res.bin", data, sizeof(data), &got), MCR_OK);
    CHECK_EQ(got, 16);
    CHECK_EQ(data[0], 0xA0);
    CHECK_EQ(data[15], 0xAF);
    CHECK_EQ(res.cache_misses, 1);

    /* second read hits the one-entry cache (HOST profile enables it) */
    CHECK_EQ(mcr_res_read(&res, &meta, "res.bin", data, sizeof(data), &got), MCR_OK);
    CHECK_EQ(res.cache_hits, 1);

    /* a buffer smaller than the resource is refused, not truncated */
    CHECK_EQ(mcr_res_read(&res, &meta, "res.bin", data, 8, &got), MCR_ERR_NO_MEM);

    /* chunked read walks the whole resource and then stops */
    cursor = 0;
    {
        u32 total = 0;
        while (cursor < 16) {
            CHECK_EQ(mcr_res_chunk(&res, &meta, "res.bin", &cursor, data, 4, &got), MCR_OK);
            total += got;
            if (got == 0) {
                break;
            }
        }
        CHECK_EQ(total, 16);
        CHECK_EQ(cursor, 16);
    }
    CHECK_EQ(mcr_res_read(&res, &meta, "missing.bin", data, sizeof(data), &got), MCR_ERR_ARG);

    mcr_res_cache_drop(&res);
    mcr_res_shutdown(&res);
    mcr_fs_shutdown(&fs);
}

static void test_runtime_lifecycle(void)
{
    static u16 fb_pixels[240 * 320];
    static u8 img[1024];
    static u8 backing[1024 * 1024];
    static u8 img2[1024];
    mos_fb fb;
    mcr_runtime rt;
    const mcr_profile *p = mcr_profile_get(MCR_PROFILE_48MB);
    vxp_layout L;
    u32 n = build_vxp(img, sizeof(img), &L);
    u32 n2 = build_vxp(img2, sizeof(img2), NULL);
    int slot, i;
    u32 used_after_close = 0;
    u32 bad = 0;

    mos_fb_attach(&fb, fb_pixels, 240, 320);
    CHECK_EQ(mcr_runtime_init(&rt, &g_plat, p, backing, sizeof(backing), &fb), MCR_OK);
    /* ELF backend is first on purpose: a real MRE app is understood and refused. */
    CHECK_EQ(mcr_runtime_mount(&rt, img, n), MCR_OK);

    slot = mcr_app_open(&rt, "real.vxp", img, n);
    CHECK(slot >= 0);
    CHECK_EQ(rt.apps[slot].state, MCR_APP_LOADED);
    CHECK(strcmp(rt.apps[slot].backend->name, "mre-elf-arm") == 0);
    CHECK_EQ(mcr_app_start(&rt, slot), MCR_ERR_UNSUPPORTED);
    CHECK_EQ(rt.apps[slot].state, MCR_APP_FAILED);
    CHECK(rt.apps[slot].refusal != NULL);
    CHECK_EQ(rt.current, -1);
    CHECK_EQ(mcr_app_close(&rt, slot), MCR_OK);

    /* lifecycle through the test-only backend */
    CHECK_EQ(mcr_runtime_allow_test(&rt, 1), MCR_OK);
    slot = mcr_app_open(&rt, "demo.vxp", img, n);
    CHECK(slot >= 0);
    CHECK_EQ(mcr_app_set_backend(&rt, slot, "host-test"), MCR_OK);
    CHECK_EQ(mcr_app_start(&rt, slot), MCR_OK);
    CHECK_EQ(rt.apps[slot].state, MCR_APP_RUNNING);
    CHECK_EQ(mcr_app_current(&rt), slot);
    CHECK_EQ(mcr_app_start(&rt, slot), MCR_ERR_STATE);
    CHECK_EQ(mcr_app_pause(&rt, slot), MCR_OK);
    CHECK_EQ(rt.apps[slot].state, MCR_APP_PAUSED);
    CHECK_EQ(mcr_app_tick(&rt), MCR_OK);
    CHECK_EQ(mcr_app_resume(&rt, slot), MCR_OK);
    CHECK_EQ(mcr_app_tick(&rt), MCR_OK);
    CHECK_EQ(mcr_app_close(&rt, slot), MCR_OK);
    CHECK_EQ(mcr_app_close(&rt, slot), MCR_ERR_STATE);

    /* open/close 50 times: the footprint must not grow */
    for (i = 0; i < 50; i++) {
        slot = mcr_app_open(&rt, "loop.vxp", img, n);
        CHECK(slot >= 0);
        if (slot < 0) {
            break;
        }
        CHECK_EQ(mcr_app_set_backend(&rt, slot, "host-test"), MCR_OK);
        CHECK_EQ(mcr_app_start(&rt, slot), MCR_OK);
        CHECK_EQ(mcr_app_tick(&rt), MCR_OK);
        if (i == 0) {
            /* hold one layer to prove close releases it */
            int l = mcr_gfx_create_layer(&rt.gfx, 0, 0, 16, 16, MCR_GFX_NO_TRANS);
            CHECK(l >= 0);
        }
        CHECK_EQ(mcr_app_close(&rt, slot), MCR_OK);
        used_after_close = mcr_mem_used(&rt.mem);
        if (i == 0) {
            CHECK_EQ(used_after_close, 0);
        }
    }
    CHECK_EQ(used_after_close, 0);
    CHECK_EQ(rt.mem.stats.pool_live, 0);

    /* a second image can be mounted after the first one is closed */
    CHECK_EQ(mcr_runtime_mount(&rt, img2, n2), MCR_OK);
    slot = mcr_app_open(&rt, "second.vxp", img2, n2);
    CHECK(slot >= 0);
    CHECK_EQ(mcr_app_close(&rt, slot), MCR_OK);

    /* a truncated file lands in FAILED with a reason, not in a crash */
    slot = mcr_app_open(&rt, "cut.vxp", img, 40);
    CHECK(slot >= 0);
    CHECK_EQ(rt.apps[slot].state, MCR_APP_FAILED);
    CHECK(rt.apps[slot].refusal != NULL);
    CHECK_EQ(mcr_app_close(&rt, slot), MCR_OK);

    /* four slots, then the fifth is refused */
    for (i = 0; i < MCR_MAX_APPS; i++) {
        CHECK(mcr_app_open(&rt, "fill.vxp", img, n) >= 0);
    }
    CHECK_EQ(mcr_app_open(&rt, "overflow.vxp", img, n), -MCR_ERR_LIMIT);
    for (i = 0; i < MCR_MAX_APPS; i++) {
        mcr_app_close(&rt, i);
    }

    /* validate still reports the offset it refused */
    CHECK_EQ(mcr_vxp_validate(img, n, &rt.apps[0].meta, &bad), MCR_OK);
    mcr_runtime_shutdown(&rt);
}

static void test_api(void)
{
    static u16 fb_pixels[240 * 320];
    mos_fb fb;
    mcr_runtime rt;
    const mcr_profile *p = mcr_profile_get(MCR_PROFILE_HOST);
    u16 count = 0;
    const mcr_api_entry *t;
    int layer, handles[1];

    mos_fb_attach(&fb, fb_pixels, 240, 320);
    CHECK_EQ(mcr_runtime_init(&rt, &g_plat, p, g_backing, sizeof(g_backing), &fb), MCR_OK);
    CHECK_EQ(mcr_api_bind(&rt.api), 1);

    CHECK_EQ(vm_graphic_get_screen_width(), 240);
    CHECK_EQ(vm_graphic_get_screen_height(), 320);
    layer = vm_graphic_create_layer(0, 0, 240, 320, -1);
    CHECK(layer >= 0);
    CHECK_EQ(vm_graphic_delete_layer(999), -MCR_ERR_ARG);
    handles[0] = layer;
    CHECK_EQ(vm_graphic_flush_layer(handles, 1), 0);
    CHECK_EQ(vm_graphic_flush_layer(NULL, 0), -MCR_ERR_ARG);
    vm_reg_keyboard_callback(key_handler);
    CHECK(rt.input.handler == key_handler);
    CHECK_EQ(vm_graphic_delete_layer(layer), 0);

    t = mcr_api_table(&count);
    /* 61 = the 14 entries MCR started with, plus the names read out of a real
     * VXP. Adding names must never add "implemented" flags: 6 stays 6. */
    CHECK_EQ(count, 61);
    CHECK_EQ(mcr_api_implemented_count(), 6);
    CHECK(strcmp(t[0].name, "vm_graphic_get_screen_width") == 0);
    CHECK(strcmp(mcr_api_status_name(MCR_API_UNKNOWN_SIGNATURE), "UNKNOWN_SIGNATURE") == 0);
    CHECK(strcmp(mcr_api_status_name(MCR_API_BLOCKED), "BLOCKED") == 0);

    mcr_api_shutdown(&rt.api);
    CHECK_EQ(vm_graphic_get_screen_width(), -MCR_ERR_STATE);
    mcr_runtime_shutdown(&rt);
}

static void test_diagnostics(void)
{
    static u16 fb_pixels[240 * 320];
    static u8 backing[1024 * 1024];
    static u8 img[1024];
    static char report[2048];
    mos_fb fb;
    mcr_runtime rt;
    mcr_diag_snapshot snap;
    const mcr_profile *p = mcr_profile_get(MCR_PROFILE_48MB);
    u32 n = build_vxp(img, sizeof(img), NULL);
    u32 len;
    int slot;

    mos_fb_attach(&fb, fb_pixels, 240, 320);
    CHECK_EQ(mcr_runtime_init(&rt, &g_plat, p, backing, sizeof(backing), &fb), MCR_OK);
    memset(report, 0, sizeof(report));

    len = mcr_diag_report(&rt, report, sizeof(report));
    CHECK(len > 100);
    CHECK(strstr(report, "mcr.profile=48MB") != NULL);
    CHECK(strstr(report, "api.implemented=6") != NULL);
    CHECK(strstr(report, "mem.cap=1048576") != NULL);

    mcr_diag_snapshot_get(&rt, &snap);
    CHECK_EQ(snap.api_total, 61);
    CHECK_EQ(snap.api_implemented, 6);
    CHECK(snap.app_name[0] == '\0');

    CHECK_EQ(mcr_runtime_mount(&rt, img, n), MCR_OK);
    slot = mcr_app_open(&rt, "diag.vxp", img, n);
    CHECK(slot >= 0);
    CHECK_EQ(mcr_app_start(&rt, slot), MCR_ERR_UNSUPPORTED);
    mcr_diag_snapshot_get(&rt, &snap);
    CHECK_EQ(snap.apps_loaded, 1);
    CHECK(snap.app_refusal != NULL);
    (void)mcr_diag_api_lines(report, sizeof(report));
    CHECK(strstr(report, "vm_load_resource=UNKNOWN_SIGNATURE") != NULL);
    CHECK_EQ(mcr_app_close(&rt, slot), MCR_OK);
    mcr_runtime_shutdown(&rt);
}

static void test_profiles(void)
{
    const mcr_profile *p48 = mcr_profile_get(MCR_PROFILE_48MB);
    const mcr_profile *p64 = mcr_profile_get(MCR_PROFILE_64MB);
    const mcr_profile *ph = mcr_profile_get(MCR_PROFILE_HOST);

    CHECK(p48 != NULL && p64 != NULL && ph != NULL);
    CHECK(mcr_profile_get(99) == NULL);
    /* the profiles differ in policy, not in name only */
    CHECK(p48->arena_bytes < p64->arena_bytes);
    CHECK(p64->arena_bytes < ph->arena_bytes);
    CHECK(p48->gfx_max_layers < p64->gfx_max_layers);
    CHECK_EQ(p48->allow_double_buffer, 0);
    CHECK_EQ(p64->allow_double_buffer, 1);
    CHECK_EQ(p48->cache_enabled, 0);
    CHECK_EQ(p64->cache_enabled, 1);
    CHECK_EQ(p48->app_ram_cap, 1024u * 1024u);
    CHECK(p48->app_ram_cap < p64->app_ram_cap);
    /* 64 MB is still not the phone's whole RAM */
    CHECK(p64->arena_bytes < 4u * 1024u * 1024u);
}


/* ---------------------------------------------------------------- */
/* ARM interpreter (the VXP executor)                                */
/* ---------------------------------------------------------------- */

/* Hand-assembled ARM words: the point is that the decoder is checked with
 * encodings a compiler really emits, not with anything we invented at runtime. */
static u8 g_code[0x1000];
static u8 g_stack[0x1000];
static u8 g_data[0x1000];

#define CODE_BASE  0x00001000u
#define STACK_BASE 0x00002000u
#define DATA_BASE  0x00003000u

static void put_insn(u32 index, u32 word)
{
    u8 *p = &g_code[index * 4];
    p[0] = (u8)(word & 0xFF);
    p[1] = (u8)((word >> 8) & 0xFF);
    p[2] = (u8)((word >> 16) & 0xFF);
    p[3] = (u8)((word >> 24) & 0xFF);
}

static void put_half(u32 index, u32 half)
{
    u8 *p = &g_code[index * 2];
    p[0] = (u8)(half & 0xFF);
    p[1] = (u8)((half >> 8) & 0xFF);
}

static int arm_svc_calls;
static u32 arm_svc_last;

static int test_svc(mcr_arm *cpu, u32 imm, void *user)
{
    (void)user;
    arm_svc_calls++;
    arm_svc_last = imm;
    if (imm == 0x800001u) {
        cpu->r[0] = 0x42;
        return 1;              /* return to LR, the import-trampoline rule */
    }
    if (imm == 0x800002u) {
        cpu->r[0] = 0x43;
        return 0;              /* behave like a normal call: continue */
    }
    if (imm == 0x01u) {        /* Thumb `svc #1`: return to LR */
        cpu->r[0] = 0x44;
        return 1;
    }
    return -1;                 /* unknown: stop, never guess */
}

static void arm_setup(mcr_arm *cpu)
{
    mcr_arm_reset(cpu);
    memset(g_code, 0, sizeof(g_code));
    memset(g_stack, 0, sizeof(g_stack));
    memset(g_data, 0, sizeof(g_data));
    CHECK_EQ(mcr_arm_map(cpu, CODE_BASE, sizeof(g_code), g_code, 0, 1), MCR_ARM_OK);
    CHECK_EQ(mcr_arm_map(cpu, STACK_BASE, sizeof(g_stack), g_stack, 1, 0), MCR_ARM_OK);
    CHECK_EQ(mcr_arm_map(cpu, DATA_BASE, sizeof(g_data), g_data, 1, 0), MCR_ARM_OK);
    cpu->r[13] = STACK_BASE + sizeof(g_stack) - 8;
    cpu->svc = test_svc;
    arm_svc_calls = 0;
    arm_svc_last = 0;
}

/* The MRE runtime modules: registry, graphics, heap, input ring, lifecycle.
 * No VXP runs here; the loader is only asked to refuse something that is not a
 * packed container. A real run is the --vxp emulator job (docs/mcr). */
static void test_mre_runtime(void)
{
    static mre_runtime rt;
    u16 count;
    u16 i;
    const mre_api_desc *d;
    u8 bogus[8];

    CHECK_EQ(mre_runtime_backing_bytes(),
             (u32)(MRE_IMAGE_MAX + MRE_CONTEXT_SZ + MRE_DATA_SZ + MRE_STACK_SZ +
                   MRE_HEAP_SZ + MRE_STUB_SZ + MRE_SCREEN_BYTES));

    CHECK_EQ(mre_runtime_init(&rt), MCR_OK);
    CHECK_EQ(mre_runtime_state(&rt), MRE_STATE_EMPTY);
    CHECK(mre_runtime_screen(&rt) == MOS_NULL);   /* no pixels before an app */

    /* not a packed VXP: refused, and the state says FAULT, never RUNNING */
    memset(bogus, 0x11, sizeof(bogus));
    CHECK(mre_runtime_open(&rt, bogus, sizeof(bogus), g_backing,
                           sizeof(g_backing)) != MCR_OK);
    CHECK_EQ(mre_runtime_state(&rt), MRE_STATE_FAULT);
    CHECK(mre_runtime_reason(&rt)[0] != '\0');
    mre_runtime_close(&rt);
    CHECK_EQ(mre_runtime_state(&rt), MRE_STATE_EMPTY);

    /* graphics bridge: clip, fill, colour, and a fully clipped rectangle.
     * The screen lives in the backing block, so the test points at its own. */
    rt.gfx.screen = (u16 *)(void *)g_backing;
    mre_gfx_reset(&rt);
    {
        mre_surf disp;
        CHECK(mre_gfx_buf_surf(&rt, MRE_FB_BASE, &disp));
        /* vm_graphic_set_clip takes two inclusive corners (vmgraph.h). */
        mre_gfx_set_clip(&rt, 0, 0, MRE_SCREEN_W - 1, MRE_SCREEN_H - 1);
        mre_gfx_fill(&rt, &disp, 10, 20, 4, 3, 0x1234);
        CHECK_EQ(rt.gfx.pixels_written, 12);
        CHECK_EQ(rt.gfx.screen[20 * MRE_SCREEN_W + 10], 0x1234);
        mre_gfx_fill(&rt, &disp, -5, -5, 4, 4, 0x1234);
        CHECK_EQ(rt.gfx.pixels_written, 12);
        mre_gfx_set_clip(&rt, 30, 30, 31, 31);    /* corners 30..31 = 2x2 */
        mre_gfx_fill(&rt, &disp, 25, 25, 20, 20, 0x1234);   /* 2x2 inside the clip */
        CHECK_EQ(rt.gfx.pixels_written, 16);
    }
    /* colour struct: the 888 word wins over the 565 word (vmgraph.h) */
    {
        const u8 raw[8] = { 0xFF, 0xFF, 0, 0, 0x58, 0xCE, 0xFF, 0xFF };
        mre_gfx_set_color(&rt, raw);
        CHECK_EQ(rt.gfx.color, (u16)(((255u >> 3) << 11) |
                                     ((206u >> 2) << 5) | (88u >> 3)));
    }
    /* key mapping uses the vmio.h codes */
    CHECK_EQ(mre_key_from_mos(MOS_KEY_OK), -5);
    CHECK_EQ(mre_key_from_mos(MOS_KEY_UP), -1);
    CHECK_EQ(mre_key_from_mos(MOS_KEY_DOWN), -2);
    CHECK_EQ(mre_key_from_mos(MOS_KEY_LEFT), -3);
    CHECK_EQ(mre_key_from_mos(MOS_KEY_RIGHT), -4);

    /* guest heap: 8-byte aligned, bounded, counts refusals */
    mre_mem_reset(&rt);
    {
        u32 a = mre_mem_alloc(&rt, 13);
        u32 b = mre_mem_alloc(&rt, 8);
        CHECK_EQ(a, MRE_HEAP_BASE);
        CHECK_EQ(b, MRE_HEAP_BASE + 16);
        CHECK_EQ(b & 7u, 0u);
        CHECK_EQ(mre_mem_alloc(&rt, MRE_HEAP_LIMIT * 2u), 0);
        CHECK_EQ(rt.mem.failures, 1);
    }

    /* input ring keeps order */
    mre_input_reset(&rt);
    mre_input_push(&rt, 5);
    mre_input_push(&rt, 7);
    CHECK_EQ(mre_input_pending(&rt), 2);
    CHECK_EQ(mre_input_pop(&rt), 5);
    CHECK_EQ(mre_input_pop(&rt), 7);
    CHECK_EQ(mre_input_pending(&rt), 0);

    /* timers: recorded, bounded, 1-based id */
    mre_timer_reset(&rt);
    CHECK_EQ(mre_timer_create(&rt, 50, 0x00110000u), 1);
    CHECK_EQ(rt.timer.interval_ms[0], 50);
    CHECK_EQ(rt.timer.callback[0], 0x00110000u);

    /* event registrations land in the right slot */
    mre_event_reset(&rt);
    mre_event_register(&rt, "vm_reg_keyboard_callback", 0x00120000u);
    CHECK_EQ(rt.ev.keyboard_cb, 0x00120000u);
    mre_event_register(&rt, "vm_reg_made_up", 1);
    CHECK_EQ(rt.ev.unknown_registrations, 1);

    /* registry: every row is complete, and the evidence labels are valid */
    count = mre_api_registry_count();
    CHECK(count > 10);
    for (i = 0; i < count; i++) {
        d = mre_api_registry_at(i);
        CHECK(d != MOS_NULL);
        CHECK(d->name[0] != '\0');
        CHECK(d->note != MOS_NULL && d->note[0] != '\0');
        CHECK(d->subsystem >= MRE_SUB_SYSTEM && d->subsystem <= MRE_SUB_FILE);
        CHECK(d->evidence >= MRE_EV_UNKNOWN && d->evidence <= MRE_EV_CONFIRMED);
    }
    CHECK(mre_api_registry_at(count) == MOS_NULL);
}

static void test_arm(void)
{
    mcr_arm cpu;

    /* 1. data processing: mov, add, shifted register */
    arm_setup(&cpu);
    put_insn(0, 0xE3A00001u);          /* mov r0, #1                 */
    put_insn(1, 0xE2801003u);          /* add r1, r0, #3             */
    put_insn(2, 0xE1A02100u);          /* mov r2, r0, lsl #2         */
    put_insn(3, 0xEAFFFFFEu);          /* b .                        */
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 32, CODE_BASE + 12), MCR_ARM_OK);
    CHECK_EQ(cpu.r[1], 4);
    CHECK_EQ(cpu.r[2], 4);
    CHECK_EQ(cpu.insns, 3);

    /* 2. compare + conditional moves */
    arm_setup(&cpu);
    put_insn(0, 0xE3A00000u);          /* mov r0, #0                 */
    put_insn(1, 0xE3500000u);          /* cmp r0, #0                 */
    put_insn(2, 0x03A01007u);          /* moveq r1, #7               */
    put_insn(3, 0x13A01009u);          /* movne r1, #9               */
    put_insn(4, 0xEAFFFFFEu);
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 32, CODE_BASE + 16), MCR_ARM_OK);
    CHECK_EQ(cpu.r[1], 7);

    /* 3. load/store, push/pop (ldm/stm with writeback) */
    arm_setup(&cpu);
    put_insn(0, 0xE3A00A01u);          /* mov r0, #0x1000            */
    put_insn(1, 0xE3A01A03u);          /* mov r1, #0x3000            */
    put_insn(2, 0xE5810000u);          /* str r0, [r1]               */
    put_insn(3, 0xE5912000u);          /* ldr r2, [r1]               */
    put_insn(4, 0xE92D0003u);          /* push {r0, r1}              */
    put_insn(5, 0xE8BD0018u);          /* pop {r3, r4}               */
    put_insn(6, 0xEAFFFFFEu);
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 64, CODE_BASE + 24), MCR_ARM_OK);
    CHECK_EQ(cpu.r[2], 0x1000);
    CHECK_EQ(cpu.r[3], 0x1000);
    CHECK_EQ(cpu.r[4], 0x3000);
    CHECK_EQ(cpu.r[13], STACK_BASE + sizeof(g_stack) - 8);

    /* 4. bl / bx lr */
    arm_setup(&cpu);
    put_insn(0, 0xEB000001u);          /* bl +12 -> instruction 3    */
    put_insn(1, 0xEAFFFFFEu);          /* b .  (the idle target)     */
    put_insn(2, 0xE1A00000u);          /* nop                        */
    put_insn(3, 0xE2800001u);          /* add r0, r0, #1             */
    put_insn(4, 0xE12FFF1Eu);          /* bx lr                      */
    cpu.r[0] = 5;
    cpu.r[15] = CODE_BASE;
    cpu.r[14] = CODE_BASE + 4;
    CHECK_EQ(mcr_arm_run(&cpu, 32, CODE_BASE + 4), MCR_ARM_OK);
    CHECK_EQ(cpu.r[0], 6);

    /* 5. SVC that returns to LR (the vm_* trampoline rule) */
    arm_setup(&cpu);
    put_insn(0, 0xEF800001u);          /* svc 0x800001               */
    put_insn(1, 0xE3A01001u);          /* mov r1, #1  (must not run) */
    put_insn(2, 0xEAFFFFFEu);
    cpu.r[15] = CODE_BASE;
    cpu.r[14] = CODE_BASE + 8;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 8), MCR_ARM_OK);
    CHECK_EQ(arm_svc_calls, 1);
    CHECK_EQ(arm_svc_last, 0x800001);
    CHECK_EQ(cpu.r[0], 0x42);
    CHECK_EQ(cpu.r[1], 0);

    /* 6. SVC that continues at pc + 4 */
    arm_setup(&cpu);
    put_insn(0, 0xEF800002u);
    put_insn(1, 0xE3A01005u);          /* mov r1, #5                  */
    put_insn(2, 0xEAFFFFFEu);
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 8), MCR_ARM_OK);
    CHECK_EQ(cpu.r[1], 5);

    /* 7. unknown SVC stops instead of guessing */
    arm_setup(&cpu);
    put_insn(0, 0xEF123456u);
    put_insn(1, 0xEAFFFFFEu);
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 4), MCR_ARM_ERR_SVC);
    CHECK_EQ(arm_svc_calls, 1);

    /* 8. unmapped access is a memory fault with the address kept */
    arm_setup(&cpu);
    put_insn(0, 0xE5900000u);          /* ldr r0, [r0] with r0 = 0    */
    put_insn(1, 0xEAFFFFFEu);
    cpu.r[0] = 0;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 4), MCR_ARM_ERR_MEMORY);
    CHECK_EQ(cpu.stop_addr, 0);

    /* 8b. a word that crosses the end of a region faults even when that
     * region is the cached one and the next region starts right after it
     * (stack ends at 0x3000 where data begins; regions never merge) */
    arm_setup(&cpu);
    put_insn(0, 0xE5912000u);          /* ldr r2, [r1]       (fills cache) */
    put_insn(1, 0xE591300Cu);          /* ldr r3, [r1, #12]  last word, ok */
    put_insn(2, 0xE591400Eu);          /* ldr r4, [r1, #14]  crosses end   */
    put_insn(3, 0xEAFFFFFEu);
    g_stack[sizeof(g_stack) - 4] = 0x5A;
    cpu.r[1] = STACK_BASE + sizeof(g_stack) - 16;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 12), MCR_ARM_ERR_MEMORY);
    CHECK_EQ(cpu.r[3], 0x5A);
    CHECK_EQ(cpu.stop_addr, STACK_BASE + sizeof(g_stack) - 2);
    CHECK_EQ(cpu.stop_pc, CODE_BASE + 8);
    /* the same through a store, and a halfword fetch at a region end */
    arm_setup(&cpu);
    put_insn(0, 0xE5812000u);          /* str r2, [r1]       (fills cache) */
    put_insn(1, 0xE581200Fu);          /* str r2, [r1, #15]  crosses end   */
    put_insn(2, 0xEAFFFFFEu);
    cpu.r[1] = STACK_BASE + sizeof(g_stack) - 16;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 8), MCR_ARM_ERR_MEMORY);
    CHECK_EQ(cpu.stop_addr, STACK_BASE + sizeof(g_stack) - 1);
    CHECK_EQ(g_data[0], 0);            /* nothing written past the region */

    /* 8c. null page: off by default (the load at [r0 + 12] faults); on, a
     * load below its size reads 0 and is counted, a store there still
     * faults, a load past it still faults, and host reads of 0 still fail. */
    arm_setup(&cpu);
    put_insn(0, 0xE590100Cu);          /* ldr r1, [r0, #12]  r0 = 0      */
    put_insn(1, 0xEAFFFFFEu);
    cpu.r[0] = 0;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 4), MCR_ARM_ERR_MEMORY);
    CHECK_EQ(cpu.stop_addr, 12);
    arm_setup(&cpu);
    cpu.null_page_size = 0x1000;
    put_insn(0, 0xE590100Cu);          /* ldr r1, [r0, #12]  -> 0        */
    put_insn(1, 0xE5D02FFFu);          /* ldrb r2, [r0, #0xfff] last byte */
    put_insn(2, 0xE3A03001u);          /* mov r3, #1  (runs)             */
    put_insn(3, 0xEAFFFFFEu);
    cpu.r[0] = 0;
    cpu.r[1] = 0x55;
    cpu.r[2] = 0x66;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 12), MCR_ARM_OK);
    CHECK_EQ(cpu.r[1], 0);
    CHECK_EQ(cpu.r[2], 0);
    CHECK_EQ(cpu.r[3], 1);
    CHECK_EQ(cpu.null_reads, 2);
    CHECK_EQ(cpu.null_first_addr, 12);
    CHECK_EQ(cpu.null_first_pc, CODE_BASE);
    {
        u8 b = 0;
        CHECK_EQ(mcr_arm_read_bytes(&cpu, 12, &b, 1), 0);  /* host: still refused */
        CHECK(mcr_arm_region_of(&cpu, 0, 4) == MOS_NULL);
    }
    arm_setup(&cpu);
    cpu.null_page_size = 0x1000;
    put_insn(0, 0xE580100Cu);          /* str r1, [r0, #12]: still a fault */
    put_insn(1, 0xEAFFFFFEu);
    cpu.r[0] = 0;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 4), MCR_ARM_ERR_MEMORY);
    CHECK_EQ(cpu.stop_addr, 12);
    arm_setup(&cpu);
    cpu.null_page_size = 0x1000;
    put_insn(0, 0xE5901FFEu);          /* ldr r1, [r0, #0xffe]: crosses the end */
    put_insn(1, 0xEAFFFFFEu);
    cpu.r[0] = 0;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 4), MCR_ARM_ERR_MEMORY);
    CHECK_EQ(cpu.stop_addr, 0xFFE);
    CHECK_EQ(cpu.null_reads, 0);

    /* 9. instruction MCR does not implement stops with the opcode */
    arm_setup(&cpu);
    put_insn(0, 0xEE000000u);          /* mcr p0, 0, r0, c0, c0, 0    */
    put_insn(1, 0xEAFFFFFEu);
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 4), MCR_ARM_ERR_OPCODE);
    CHECK_EQ(cpu.stop_pc, CODE_BASE);

    /* 10. bx to an odd address enters Thumb state and runs Thumb code
     * (this used to stop with MCR_ARM_ERR_THUMB; Thumb is now executed) */
    arm_setup(&cpu);
    put_insn(0, 0xE12FFF11u);          /* bx r1, r1 = CODE_BASE+0x11  */
    put_half(8, 0x2007u);              /* +0x10: movs r0, #7          */
    put_half(9, 0x4770u);              /*        bx lr                */
    cpu.r[1] = CODE_BASE + 0x11;
    cpu.r[14] = CODE_BASE + 0x40;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 0x40), MCR_ARM_OK);
    CHECK_EQ(cpu.r[0], 7);
    CHECK_EQ(cpu.cpsr & MCR_ARM_CPSR_T, 0);

    /* 11. region table refuses overlap and a full table */
    arm_setup(&cpu);
    CHECK_EQ(mcr_arm_map(&cpu, DATA_BASE + 0x800, 0x100, g_data, 1, 0), MCR_ARM_ERR_REGION);
    {
        /* Five free slots left after setup; the sixth must be refused. */
        u32 extra;
        int refused = 0;
        for (extra = 0; extra < 8; extra++) {
            const mcr_arm_status st = mcr_arm_map(&cpu, 0x50000000u + extra * 0x1000u,
                                                  0x100, g_data, 1, 0);
            if (st == MCR_ARM_ERR_REGION) {
                refused = 1;
                break;
            }
        }
        CHECK_EQ(refused, 1);
    }

    /* 12. reading a guest string stops at NUL */
    arm_setup(&cpu);
    g_data[0] = 'v';
    g_data[1] = 'm';
    g_data[2] = '_';
    g_data[3] = 'x';
    g_data[4] = 0;
    g_data[5] = 'z';
    {
        char name[8];
        CHECK_EQ(mcr_arm_read_cstr(&cpu, DATA_BASE, name, sizeof(name)), 1);
        CHECK(strcmp(name, "vm_x") == 0);
    }

    /* 13. blx <register> links and branches (MRE start-up uses it) */
    arm_setup(&cpu);
    put_insn(0, 0xE12FFF31u);          /* blx r1                     */
    put_insn(1, 0xE3A000FFu);          /* mov r0, #0xff (not run)    */
    put_insn(2, 0xEAFFFFFEu);
    cpu.r[1] = CODE_BASE + 8;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 8), MCR_ARM_OK);
    CHECK_EQ(cpu.r[14], CODE_BASE + 4);
    CHECK_EQ(cpu.r[0], 0);

    /* 14. sub with a shifted register operand is arithmetic, not a store */
    arm_setup(&cpu);
    put_insn(0, 0xE0400120u);          /* sub r0, r0, r0, lsr #2     */
    put_insn(1, 0xEAFFFFFEu);
    cpu.r[0] = 100;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 4), MCR_ARM_OK);
    CHECK_EQ(cpu.r[0], 75);

    /* 15. strh still reaches memory as a halfword */
    arm_setup(&cpu);
    put_insn(0, 0xE1C010B0u);          /* strh r1, [r0]              */
    put_insn(1, 0xE1D020B0u);          /* ldrh r2, [r0]              */
    put_insn(2, 0xEAFFFFFEu);
    cpu.r[0] = DATA_BASE;
    cpu.r[1] = 0x1234;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 8), MCR_ARM_OK);
    CHECK_EQ(g_data[0], 0x34);
    CHECK_EQ(g_data[1], 0x12);
    CHECK_EQ(cpu.r[2], 0x1234);

    /* 16. a branch to address 0 is a clean return, not a fetch fault */
    arm_setup(&cpu);
    put_insn(0, 0xE3A0F000u);          /* mov pc, #0                 */
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 4), MCR_ARM_OK);
    CHECK_EQ(cpu.r[15], 0);
}

/* ARMv5TE instructions that used to be mis-decoded. Each case names what the
 * old decoder did, so a regression is recognisable. Encodings from llvm-mc. */
static void test_arm_v5te(void)
{
    mcr_arm cpu;

    /* 1. blx <label> into Thumb and back (Avengers, 0x113c74..0x113c7c).
     * Old decoder: cond 1111 failed the condition check and the blx was
     * skipped, so r2 kept the pointer and became a memcpy length. */
    arm_setup(&cpu);
    put_insn(0, 0xE2810012u);          /* add r0, r1, #0x12          */
    put_insn(1, 0xFA000005u);          /* blx CODE_BASE+0x20 (Thumb) */
    put_insn(2, 0xE1A02000u);          /* mov r2, r0                 */
    put_insn(3, 0xEAFFFFFEu);          /* b .  (idle)                */
    put_half(16, 0x2007u);             /* movs r0, #7                */
    put_half(17, 0x4770u);             /* bx lr                      */
    cpu.r[1] = 0x04001670u;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 32, CODE_BASE + 12), MCR_ARM_OK);
    CHECK_EQ(cpu.r[2], 7);
    CHECK_EQ(cpu.r[14], CODE_BASE + 8);
    CHECK_EQ(cpu.cpsr & MCR_ARM_CPSR_T, 0);
    CHECK_EQ(cpu.insns, 5);

    /* 2. clz (old: ran as a data-processing op) */
    arm_setup(&cpu);
    put_insn(0, 0xE16F0F11u);          /* clz r0, r1                 */
    put_insn(1, 0xE16F2F13u);          /* clz r2, r3                 */
    put_insn(2, 0xEAFFFFFEu);
    cpu.r[1] = 0x00F00000u;
    cpu.r[3] = 0;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 8), MCR_ARM_OK);
    CHECK_EQ(cpu.r[0], 8);
    CHECK_EQ(cpu.r[2], 32);

    /* 3. long multiplies (old: ran as data processing, wrong registers) */
    arm_setup(&cpu);
    put_insn(0, 0xE0832190u);          /* umull r2, r3, r0, r1       */
    put_insn(1, 0xE0C54190u);          /* smull r4, r5, r0, r1       */
    put_insn(2, 0xE0A32190u);          /* umlal r2, r3, r0, r1       */
    put_insn(3, 0xE0F54190u);          /* smlals r4, r5, r0, r1      */
    put_insn(4, 0xE0060190u);          /* mul r6, r0, r1             */
    put_insn(5, 0xEAFFFFFEu);
    cpu.r[0] = 0xFFFFFFFFu;
    cpu.r[1] = 2;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 20), MCR_ARM_OK);
    CHECK_EQ(cpu.r[2], 0xFFFFFFFCu);
    CHECK_EQ(cpu.r[3], 3);
    CHECK_EQ(cpu.r[4], 0xFFFFFFFCu);
    CHECK_EQ(cpu.r[5], 0xFFFFFFFFu);
    CHECK((cpu.cpsr & MCR_ARM_CPSR_N) != 0);
    CHECK((cpu.cpsr & MCR_ARM_CPSR_Z) == 0);
    CHECK_EQ(cpu.r[6], 0xFFFFFFFEu);

    /* 4. swpb swaps one byte (old: only SWP matched; SWPB fell through) */
    arm_setup(&cpu);
    put_insn(0, 0xE1402091u);          /* swpb r2, r1, [r0]          */
    put_insn(1, 0xEAFFFFFEu);
    g_data[0] = 0xAB;
    g_data[1] = 0x77;
    cpu.r[0] = DATA_BASE;
    cpu.r[1] = 0x1CD;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 4), MCR_ARM_OK);
    CHECK_EQ(cpu.r[2], 0xAB);
    CHECK_EQ(g_data[0], 0xCD);
    CHECK_EQ(g_data[1], 0x77);

    /* 5. msr/mrs move the flags (old: mrs was a TST that wrote nothing) */
    arm_setup(&cpu);
    put_insn(0, 0xE328F20Fu);          /* msr APSR_nzcvq, #0xF0000000 */
    put_insn(1, 0xE10F0000u);          /* mrs r0, apsr               */
    put_insn(2, 0xEAFFFFFEu);
    cpu.r[0] = 0x1234;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 8), MCR_ARM_OK);
    CHECK_EQ(cpu.r[0], 0xF0000000u);

    /* 6. qadd saturates and sets Q; v5TE halfword multiplies */
    arm_setup(&cpu);
    put_insn(0, 0xE1012050u);          /* qadd r2, r0, r1            */
    put_insn(1, 0xEAFFFFFEu);
    cpu.r[0] = 0x7FFFFFF0u;
    cpu.r[1] = 0x100;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 4), MCR_ARM_OK);
    CHECK_EQ(cpu.r[2], 0x7FFFFFFFu);
    CHECK((cpu.cpsr & (1u << 27)) != 0);

    arm_setup(&cpu);
    put_insn(0, 0xE1620180u);          /* smulbb r2, r0, r1          */
    put_insn(1, 0xE10431E0u);          /* smlatt r4, r0, r1, r3      */
    put_insn(2, 0xE12501A0u);          /* smulwb r5, r0, r1          */
    put_insn(3, 0xEAFFFFFEu);
    cpu.r[0] = 0x0003FFFEu;            /* top 3, bottom -2           */
    cpu.r[1] = 0x00050007u;            /* top 5, bottom 7            */
    cpu.r[3] = 100;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 12), MCR_ARM_OK);
    CHECK_EQ((s32)cpu.r[2], -14);
    CHECK_EQ(cpu.r[4], 115);
    CHECK_EQ(cpu.r[5], 27);

    /* 7. ldrd / strd (old: refused as "LDRD/STRD not needed") */
    arm_setup(&cpu);
    put_insn(0, 0xE1C020D0u);          /* ldrd r2, r3, [r0]          */
    put_insn(1, 0xE1C020F8u);          /* strd r2, r3, [r0, #8]      */
    put_insn(2, 0xEAFFFFFEu);
    g_data[0] = 0x11; g_data[1] = 0x22; g_data[2] = 0x33; g_data[3] = 0x44;
    g_data[4] = 0x55; g_data[5] = 0x66; g_data[6] = 0x77; g_data[7] = 0x88;
    cpu.r[0] = DATA_BASE;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 8), MCR_ARM_OK);
    CHECK_EQ(cpu.r[2], 0x44332211u);
    CHECK_EQ(cpu.r[3], 0x88776655u);
    CHECK_EQ(g_data[8], 0x11);
    CHECK_EQ(g_data[15], 0x88);

    /* 8. ror by a register holding 0 is no shift, not RRX; by 32 keeps the
     * value and copies bit 31 to C */
    arm_setup(&cpu);
    put_insn(0, 0xE1B00271u);          /* movs r0, r1, ror r2        */
    put_insn(1, 0xEAFFFFFEu);
    cpu.r[1] = 0x80000001u;
    cpu.r[2] = 0;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 4), MCR_ARM_OK);
    CHECK_EQ(cpu.r[0], 0x80000001u);
    CHECK((cpu.cpsr & MCR_ARM_CPSR_C) == 0);
    arm_setup(&cpu);
    put_insn(0, 0xE1B03471u);          /* movs r3, r1, ror r4        */
    put_insn(1, 0xEAFFFFFEu);
    cpu.r[1] = 0x80000001u;
    cpu.r[4] = 32;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 4), MCR_ARM_OK);
    CHECK_EQ(cpu.r[3], 0x80000001u);
    CHECK((cpu.cpsr & MCR_ARM_CPSR_C) != 0);

    /* 9. pop {r4, pc} with bit 0 set returns into Thumb (ARMv5T) */
    arm_setup(&cpu);
    put_insn(0, 0xE8BD8010u);          /* pop {r4, pc}               */
    put_half(8, 0x2009u);              /* +0x10: movs r0, #9         */
    put_half(9, 0x4770u);              /*        bx lr               */
    cpu.r[13] = STACK_BASE + 0x100;
    g_stack[0x100] = 0x34; g_stack[0x101] = 0x12;
    g_stack[0x104] = 0x11; g_stack[0x105] = 0x10;    /* CODE_BASE + 0x11 */
    cpu.r[14] = CODE_BASE + 0x80;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 0x80), MCR_ARM_OK);
    CHECK_EQ(cpu.r[0], 9);
    CHECK_EQ(cpu.r[4], 0x1234);
    CHECK_EQ(cpu.r[13], STACK_BASE + 0x108);

    /* 10. an unknown cond-1111 instruction stops (old: silently skipped) */
    arm_setup(&cpu);
    put_insn(0, 0xF57FF01Fu);          /* clrex (ARMv6K)             */
    put_insn(1, 0xEAFFFFFEu);
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 4), MCR_ARM_ERR_OPCODE);
    CHECK_EQ(cpu.stop_pc, CODE_BASE);

    /* 11. pld is a hint; svcne with Z set does not call (old: the SVC
     * check ran before the condition check) */
    arm_setup(&cpu);
    put_insn(0, 0xF5D0F000u);          /* pld [r0]                   */
    put_insn(1, 0xE1500000u);          /* cmp r0, r0                 */
    put_insn(2, 0x1F800001u);          /* svcne #0x800001            */
    put_insn(3, 0xE3A01005u);          /* mov r1, #5                 */
    put_insn(4, 0xEAFFFFFEu);
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 16), MCR_ARM_OK);
    CHECK_EQ(arm_svc_calls, 0);
    CHECK_EQ(cpu.r[1], 5);

    /* 12. media space (bit 25 and bit 4 set in the load/store group) stops
     * (old: read as a register-offset LDR with a register shift) */
    arm_setup(&cpu);
    put_insn(0, 0xE6000010u);
    put_insn(1, 0xEAFFFFFEu);
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 4), MCR_ARM_ERR_OPCODE);
}

static void test_thumb(void)
{
    mcr_arm cpu;
    static const u16 prog[] = {
        0xB510u,           /* push {r4, lr}         */
        0x2405u,           /* movs r4, #5           */
        0xF000u, 0xF806u,  /* bl sub1               */
        0x1900u,           /* adds r0, r0, r4       */
        0x280Cu,           /* cmp r0, #12           */
        0xD000u,           /* beq good              */
        0x2163u,           /* movs r1, #99 (skipped) */
        0x2101u,           /* good: movs r1, #1     */
        0xBD10u,           /* pop {r4, pc}          */
        0x2007u,           /* sub1: movs r0, #7     */
        0x4770u            /* bx lr                 */
    };
    u32 i;

    /* 1. BL pair, push/pop {pc}, conditional branch, return to ARM idle */
    arm_setup(&cpu);
    for (i = 0; i < sizeof(prog) / sizeof(prog[0]); i++) {
        put_half(i, prog[i]);
    }
    cpu.r[4] = 0x1234;
    cpu.r[14] = CODE_BASE + 0x100;
    cpu.cpsr |= MCR_ARM_CPSR_T;
    cpu.r[15] = CODE_BASE;
    {
        const u32 sp0 = cpu.r[13];
        CHECK_EQ(mcr_arm_run(&cpu, 64, CODE_BASE + 0x100), MCR_ARM_OK);
        CHECK_EQ(cpu.r[0], 12);
        CHECK_EQ(cpu.r[1], 1);
        CHECK_EQ(cpu.r[4], 0x1234);
        CHECK_EQ(cpu.r[13], sp0);
        CHECK_EQ(cpu.cpsr & MCR_ARM_CPSR_T, 0);
    }

    /* 2. a 32-bit Thumb-2 instruction stops with the PC, not a guess */
    arm_setup(&cpu);
    put_half(0, 0xF8D0u);              /* ldr.w r0, [r0]             */
    put_half(1, 0x0000u);
    cpu.cpsr |= MCR_ARM_CPSR_T;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 0x100), MCR_ARM_ERR_THUMB);
    CHECK_EQ(cpu.stop_pc, CODE_BASE);

    /* 3. IT blocks are Thumb-2: refused */
    arm_setup(&cpu);
    put_half(0, 0xBF08u);              /* it eq                      */
    cpu.cpsr |= MCR_ARM_CPSR_T;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 0x100), MCR_ARM_ERR_THUMB);

    /* 4. lsrs/asrs #32 (imm5 = 0 encodes 32) */
    arm_setup(&cpu);
    put_half(0, 0x0808u);              /* lsrs r0, r1, #32           */
    put_half(1, 0x100Au);              /* asrs r2, r1, #32           */
    put_half(2, 0x4770u);              /* bx lr                      */
    cpu.r[0] = 0x1234;
    cpu.r[1] = 0x80000000u;
    cpu.r[14] = CODE_BASE + 0x100;
    cpu.cpsr |= MCR_ARM_CPSR_T;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 0x100), MCR_ARM_OK);
    CHECK_EQ(cpu.r[0], 0);
    CHECK_EQ(cpu.r[2], 0xFFFFFFFFu);
    CHECK((cpu.cpsr & MCR_ARM_CPSR_C) != 0);

    /* 5. ARM code calls a Thumb routine that ends in svc: the SVC return
     * goes back to the ARM caller (LR even), not on in Thumb state */
    arm_setup(&cpu);
    put_insn(0, 0xFA000002u);          /* blx CODE_BASE+0x10 (Thumb) */
    put_insn(1, 0xE1A02000u);          /* mov r2, r0                 */
    put_insn(2, 0xEAFFFFFEu);          /* b .  (idle)                */
    put_half(8, 0xDF01u);              /* +0x10: svc #1              */
    put_half(9, 0x2063u);              /* movs r0, #99 (never runs)  */
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 8), MCR_ARM_OK);
    CHECK_EQ(cpu.r[2], 0x44);
    CHECK_EQ(cpu.cpsr & MCR_ARM_CPSR_T, 0);

    /* 6. Thumb svc reaches the handler with its 8-bit number */
    arm_setup(&cpu);
    put_half(0, 0xDF05u);              /* svc #5                     */
    cpu.cpsr |= MCR_ARM_CPSR_T;
    cpu.r[15] = CODE_BASE;
    CHECK_EQ(mcr_arm_run(&cpu, 16, CODE_BASE + 0x100), MCR_ARM_ERR_SVC);
    CHECK_EQ(arm_svc_last, 5);
}

/* ------------------------------------------------- MRE runtime services -- */

/* 3x2 GIF89a (Pillow): red, green, [transparent] / blue, white, red. */
static const u8 k_gif[] = {
    0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x03, 0x00, 0x02, 0x00, 0x82, 0x00, 0x00, 0xff,
    0x00, 0x00, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21, 0xf9, 0x04, 0x01, 0x00,
    0x00, 0x02, 0x00, 0x2c, 0x00, 0x00, 0x00, 0x00, 0x03, 0x00, 0x02, 0x00, 0x00, 0x08,
    0x09, 0x00, 0x01, 0x04, 0x10, 0x30, 0x80, 0x00, 0x80, 0x80, 0x00, 0x3b};
/* 2x2 RGBA PNG (Pillow): red, alpha 0 / blue, green alpha 200. */
static const u8 k_png[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48,
    0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x08, 0x06, 0x00, 0x00,
    0x00, 0x72, 0xb6, 0x0d, 0x24, 0x00, 0x00, 0x00, 0x16, 0x49, 0x44, 0x41, 0x54, 0x78,
    0x5e, 0x63, 0xf8, 0xcf, 0xc0, 0xf0, 0x9f, 0x01, 0x02, 0xfe, 0xff, 0x67, 0xf8, 0xcf,
    0x70, 0x02, 0x00, 0x2d, 0xad, 0x05, 0xc4, 0x83, 0x37, 0xf0, 0x19, 0x00, 0x00, 0x00,
    0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};

static u16 guest16(mre_runtime *rt, u32 addr)
{
    u8 b[2] = {0, 0};
    mcr_arm_read_bytes(&rt->cpu, addr, b, 2);
    return (u16)(b[0] | (b[1] << 8));
}

static u32 guest32(mre_runtime *rt, u32 addr)
{
    u32 v = 0;
    mcr_arm_read_u32(&rt->cpu, addr, &v);
    return v;
}

static void put_wpath(mre_runtime *rt, u32 at, const char *s)
{
    u32 i = 0;
    for (;;) {
        u8 b[2];
        b[0] = (u8)s[i];
        b[1] = 0;
        mcr_arm_write_bytes(&rt->cpu, at + i * 2u, b, 2);
        if (s[i] == '\0') {
            break;
        }
        i++;
    }
}

/* Calls one import by name, the way the guest's trampoline would. */
static u32 call_api(mre_runtime *rt, const char *name, u32 r0, u32 r1, u32 r2, u32 r3)
{
    const u32 stub = mre_api_resolve(rt, name);
    u16 i;
    for (i = 0; i < rt->api.count; i++) {
        if (rt->api.imports[i].addr == stub) {
            rt->cpu.r[0] = r0;
            rt->cpu.r[1] = r1;
            rt->cpu.r[2] = r2;
            rt->cpu.r[3] = r3;
            return mre_api_dispatch(rt, i);
        }
    }
    return 0xDEADBEEFu;
}

static void test_mre_services(void)
{
    static mre_runtime rt;
    u32 a, b, c;

    CHECK_EQ(mre_runtime_init(&rt), MCR_OK);
    CHECK_EQ(mre_runtime_open(&rt, zf_pack, sizeof(zf_pack), g_backing, sizeof(g_backing)), MCR_OK);
    rt.cpu.r[13] = MRE_STACK_BASE + MRE_STACK_SZ - 64;

    /* heap: free blocks are reused, realloc keeps the bytes */
    a = mre_mem_alloc(&rt, 100);
    b = mre_mem_alloc(&rt, 100);
    CHECK(a != 0 && b != 0 && a != b);
    mre_mem_free(&rt, a);
    c = mre_mem_alloc(&rt, 64);
    CHECK_EQ(c, a);                               /* first fit reuses the hole */
    mcr_arm_write_u32(&rt.cpu, b, 0xCAFEBABEu);
    c = mre_mem_realloc(&rt, b, 4096);
    CHECK(c != 0);
    CHECK_EQ(guest32(&rt, c), 0xCAFEBABEu);
    CHECK_EQ(mre_mem_alloc(&rt, MRE_HEAP_LIMIT * 2u), 0);

    /* canvas: handle is the guest address, pixels at +32, frame_prop at +8 */
    a = mre_gfx_create_canvas(&rt, 5, 4);
    CHECK(a >= MRE_HEAP_BASE && a < MRE_HEAP_BASE + rt.heap_size);
    /* layout fits the app: small image window, the rest of the block is heap */
    CHECK(rt.image_window < MRE_IMAGE_MAX);
    CHECK_EQ(rt.image_window % 4096u, 0);
    CHECK(rt.heap_size >= MRE_HEAP_SZ);
    CHECK_EQ(call_api(&rt, "vm_graphic_get_canvas_buffer", a, 0, 0, 0), a + 32u);
    CHECK_EQ(call_api(&rt, "vm_graphic_get_img_property", a, 0, 0, 0), a + 8u);
    CHECK_EQ(guest16(&rt, a + 8u + 6u), 5);       /* frame_prop.width  */
    CHECK_EQ(guest16(&rt, a + 8u + 8u), 4);       /* frame_prop.height */

    /* layers: base layer is handle 0; flush composites and skips the
     * upper layer's transparent colour */
    {
        u32 handles;
        mre_surf l0, l1;
        CHECK_EQ(call_api(&rt, "vm_graphic_create_layer", 0, 0, 240, 320), 0);
        rt.cpu.r[13] -= 8;                      /* 5th argument: trans = 0xF81F */
        mcr_arm_write_u32(&rt.cpu, rt.cpu.r[13], 0xF81Fu);
        CHECK_EQ(call_api(&rt, "vm_graphic_create_layer", 0, 0, 240, 320), 1);
        rt.cpu.r[13] += 8;
        CHECK(mre_gfx_layer_surf(&rt, 0, &l0));
        CHECK(mre_gfx_layer_surf(&rt, 1, &l1));
        CHECK(l0.addr != l1.addr && l0.addr != MRE_FB_BASE);
        mre_gfx_fill(&rt, &l0, 0, 0, 240, 320, 0x001F);       /* blue */
        mre_gfx_fill(&rt, &l1, 0, 0, 240, 320, 0xF81F);       /* all transparent */
        mre_gfx_fill(&rt, &l1, 10, 10, 2, 2, 0xF800);         /* red square */
        handles = mre_mem_alloc(&rt, 8);
        mcr_arm_write_u32(&rt.cpu, handles, 0);
        mcr_arm_write_u32(&rt.cpu, handles + 4u, 1);
        CHECK_EQ(call_api(&rt, "vm_graphic_flush_layer", handles, 2, 0, 0), 0);
        CHECK_EQ(rt.gfx.screen[0], 0x001F);
        CHECK_EQ(rt.gfx.screen[10 * 240 + 10], 0xF800);
        CHECK_EQ(rt.gfx.screen[5 * 240 + 5], 0x001F);
        CHECK(mre_runtime_screen(&rt) == rt.gfx.screen);
        CHECK_EQ(call_api(&rt, "vm_graphic_clear_layer_bg", 1, 0, 0, 0), 0);
        CHECK_EQ(l1.px[10 * 240 + 10], 0xF81F);
        CHECK_EQ(call_api(&rt, "vm_graphic_active_layer", 7, 0, 0, 0), (u32)-1);
    }

    /* GIF: palette, transparency index -> key colour + canvas trans */
    {
        const u32 img = mre_mem_alloc(&rt, sizeof(k_gif));
        mcr_arm_write_bytes(&rt.cpu, img, k_gif, sizeof(k_gif));
        a = call_api(&rt, "vm_graphic_load_image", img, sizeof(k_gif), 0, 0);
        CHECK(a >= MRE_HEAP_BASE);
        b = a + 32u;
        CHECK_EQ(guest16(&rt, b), 0xF800);
        CHECK_EQ(guest16(&rt, b + 2u), 0x07E0);
        CHECK_EQ(guest16(&rt, b + 4u), 0xF81F);
        CHECK_EQ(guest16(&rt, b + 6u), 0x001F);
        CHECK_EQ(guest16(&rt, b + 8u), 0xFFFF);
        CHECK_EQ(guest16(&rt, b + 10u), 0xF800);
        CHECK_EQ(mre_gfx_canvas_by_handle(&rt, a)->trans, 0xF81F);
    }

    /* PNG with alpha: alpha < 128 becomes the key colour */
    {
        const u32 img = mre_mem_alloc(&rt, sizeof(k_png));
        mcr_arm_write_bytes(&rt.cpu, img, k_png, sizeof(k_png));
        a = call_api(&rt, "vm_graphic_load_image", img, sizeof(k_png), 0, 0);
        CHECK(a >= MRE_HEAP_BASE);
        b = a + 32u;
        CHECK_EQ(guest16(&rt, b), 0xF800);
        CHECK_EQ(guest16(&rt, b + 2u), 0xF81F);
        CHECK_EQ(guest16(&rt, b + 4u), 0x001F);
        CHECK_EQ(guest16(&rt, b + 6u), 0x07E0);
        /* blt skips the canvas's transparent pixel */
        {
            mre_surf l0;
            CHECK(mre_gfx_layer_surf(&rt, 0, &l0));
            mre_gfx_reset_clip(&rt);
            l0.px[0] = 0x1111;
            l0.px[1] = 0x2222;
            mre_gfx_blt(&rt, l0.addr, 0, 0, b, 0, 0, 2, 1, 255u, 0);
            CHECK_EQ(l0.px[0], 0xF800);
            CHECK_EQ(l0.px[1], 0x2222);
        }
        /* a JPEG is refused with an error code, not a fake canvas */
        mcr_arm_write_u32(&rt.cpu, img, 0xE0FFD8FFu);
        CHECK_EQ(call_api(&rt, "vm_graphic_load_image", img, sizeof(k_png), 0, 0), (u32)-8);
    }

    /* RAM files: create, write, reopen, read, seek; the app's own file */
    {
        const u32 path = mre_mem_alloc(&rt, 128);
        const u32 buf = mre_mem_alloc(&rt, 64);
        const u32 n = mre_mem_alloc(&rt, 4);
        s32 h;
        put_wpath(&rt, path, "E:/Game/Save.DAT");
        CHECK_EQ(call_api(&rt, "vm_file_open", path, 1, 1, 0), (u32)-2);   /* missing */
        h = (s32)call_api(&rt, "vm_file_open", path, 4, 1, 0);           /* create */
        CHECK(h > 0);
        mcr_arm_write_bytes(&rt.cpu, buf, "score=42", 8);
        CHECK_EQ(call_api(&rt, "vm_file_write", (u32)h, buf, 8, n), 8);
        CHECK_EQ(guest32(&rt, n), 8);
        call_api(&rt, "vm_file_close", (u32)h, 0, 0, 0);
        put_wpath(&rt, path, "e:\\\\game\\\\save.dat");
        h = (s32)call_api(&rt, "vm_file_open", path, 1, 1, 0);
        CHECK(h > 0);
        CHECK_EQ(call_api(&rt, "vm_file_seek", (u32)h, 6, 1, 0), 0);
        CHECK_EQ(call_api(&rt, "vm_file_read", (u32)h, buf, 10, n), 2);
        CHECK_EQ(guest16(&rt, buf), ('4' | ('2' << 8)));
        CHECK_EQ(call_api(&rt, "vm_file_is_eof", (u32)h, 0, 0, 0), 1);
        call_api(&rt, "vm_file_close", (u32)h, 0, 0, 0);
        CHECK_EQ(call_api(&rt, "vm_file_get_attributes", path, 0, 0, 0), 0x20);
        put_wpath(&rt, path, "e:\\\\app.vxp");
        h = (s32)call_api(&rt, "vm_file_open", path, 1, 1, 0);
        CHECK(h > 0);
        CHECK_EQ(call_api(&rt, "vm_file_read", (u32)h, buf, 4, n), 4);
        CHECK_EQ(guest32(&rt, buf), mre_rd32(zf_pack));
        call_api(&rt, "vm_file_close", (u32)h, 0, 0, 0);
        CHECK_EQ(call_api(&rt, "vm_file_open", path, 4, 1, 0), (u32)-2);   /* read-only */
    }

    /* timers: ids reuse freed slots */
    CHECK_EQ(call_api(&rt, "vm_create_timer", 100, 0x00100000u, 0, 0), 1);
    CHECK_EQ(call_api(&rt, "vm_create_timer", 100, 0x00100004u, 0, 0), 2);
    CHECK_EQ(call_api(&rt, "vm_delete_timer", 1, 0, 0, 0), 0);
    CHECK_EQ(call_api(&rt, "vm_delete_timer", 1, 0, 0, 0), (u32)-1);
    CHECK_EQ(call_api(&rt, "vm_create_timer", 50, 0x00100008u, 0, 0), 1);

    /* vm_get_time: the host clock plus the seconds the app has run */
    {
        const u32 t = mre_mem_alloc(&rt, 24);
        mre_runtime_set_time(&rt, 2026, 12, 31, 23, 59, 30);
        rt.now_ms = 45000;
        CHECK_EQ(call_api(&rt, "vm_get_time", t, 0, 0, 0), 0);
        CHECK_EQ(guest32(&rt, t), 2027);
        CHECK_EQ(guest32(&rt, t + 4u), 1);
        CHECK_EQ(guest32(&rt, t + 8u), 1);
        CHECK_EQ(guest32(&rt, t + 12u), 0);
        CHECK_EQ(guest32(&rt, t + 16u), 0);
        CHECK_EQ(guest32(&rt, t + 20u), 15);
    }

    /* vm_get_vm_tag reads this container's tags (tag 0x04 = app name) */
    {
        const u32 buf = mre_mem_alloc(&rt, 32);
        const u32 size = mre_mem_alloc(&rt, 4);
        char name[16];
        mcr_arm_write_u32(&rt.cpu, size, 32);
        CHECK_EQ(call_api(&rt, "vm_get_vm_tag", 0, 0x04, buf, size), 1);
        CHECK_EQ(guest32(&rt, size), 8);
        mcr_arm_read_cstr(&rt.cpu, buf, name, sizeof(name));
        CHECK(strcmp(name, "TestApp") == 0);
        CHECK_EQ(call_api(&rt, "vm_get_vm_tag", 0, 0x77, buf, size), (u32)-3);
    }

    /* resource names compare without case, like the phone's FAT card */
    CHECK(mcr_container_res(&rt.container, "1.dat") != MOS_NULL);
    CHECK(mcr_container_res(&rt.container, "1.DAT") == mcr_container_res(&rt.container, "1.dat"));
    CHECK(mcr_container_res(&rt.container, "2.dat") == MOS_NULL);

    /* no system callback registered: starting is not an error */
    CHECK_EQ(mre_runtime_start(&rt, 1000), MCR_OK);
    /* vm_exit_app asks to stop; ticks then do nothing */
    call_api(&rt, "vm_exit_app", 0, 0, 0, 0);
    CHECK_EQ(mre_runtime_exit_requested(&rt), 1);
    CHECK_EQ(mre_runtime_tick(&rt, 999999u, 1000), MCR_OK);
    mre_runtime_close(&rt);
}

/* Real compiled code: tests/mcr/armprog built for ARMv5TE as ARM, as Thumb,
 * and as an ARM->Thumb->ARM(SVC) mix (tools/mkarmprog.sh). The answers come
 * from the same C source compiled for this host. */
static u8 g_prog_img[0x4000];
static u8 g_prog_stack[0x2000];
static u8 g_prog_data[0x400];

#define PROG_IMG_BASE   0x00100000u
#define PROG_DATA_BASE  0x02000000u
#define PROG_STACK_BASE 0x02100000u
#define PROG_IDLE       0x0F000000u

unsigned int vm_import(unsigned int x)
{
    return x * 3u + 1u;
}

static int prog_svc(mcr_arm *cpu, u32 imm, void *user)
{
    (void)user;
    if (imm == 0x800001u) {            /* the vm_import trampoline */
        cpu->r[0] = vm_import(cpu->r[0]);
        return 1;
    }
    return -1;
}

static u32 prog_rd32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static void prog_wr32(u8 *p, u32 v)
{
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
    p[2] = (u8)(v >> 16);
    p[3] = (u8)(v >> 24);
}

static void run_prog(const char *name, const unsigned char *img, u32 size, u32 entry,
                     int is_mix, const u32 *in)
{
    mcr_arm cpu;
    u32 expect[PROG_OUT_WORDS];
    u32 expect_n;
    u32 i;
    int bad = -1;

    memset(expect, 0, sizeof(expect));
    expect_n = is_mix ? mix_main(expect, in) : prog_run(expect, in);

    mcr_arm_reset(&cpu);
    memset(g_prog_img, 0, sizeof(g_prog_img));
    memset(g_prog_stack, 0, sizeof(g_prog_stack));
    memset(g_prog_data, 0, sizeof(g_prog_data));
    CHECK(size <= sizeof(g_prog_img));
    memcpy(g_prog_img, img, size);
    CHECK_EQ(mcr_arm_map(&cpu, PROG_IMG_BASE, sizeof(g_prog_img), g_prog_img, 1, 1), MCR_ARM_OK);
    CHECK_EQ(mcr_arm_map(&cpu, PROG_DATA_BASE, sizeof(g_prog_data), g_prog_data, 1, 0), MCR_ARM_OK);
    CHECK_EQ(mcr_arm_map(&cpu, PROG_STACK_BASE, sizeof(g_prog_stack), g_prog_stack, 1, 0), MCR_ARM_OK);
    for (i = 0; i < PROG_IN_WORDS; i++) {
        prog_wr32(&g_prog_data[i * 4], in[i]);
    }
    cpu.svc = prog_svc;
    cpu.r[0] = PROG_DATA_BASE + 0x100;           /* out */
    cpu.r[1] = PROG_DATA_BASE;                   /* in  */
    cpu.r[13] = PROG_STACK_BASE + sizeof(g_prog_stack);
    cpu.r[14] = PROG_IDLE;
    if (entry & 1u) {
        cpu.cpsr |= MCR_ARM_CPSR_T;
    }
    cpu.r[15] = entry & ~1u;
    CHECK_EQ(mcr_arm_run(&cpu, 5000000u, PROG_IDLE), MCR_ARM_OK);
    if (cpu.status != MCR_ARM_OK) {
        printf("  %s: stop pc=0x%08x op=0x%08x addr=0x%08x\n", name,
               (unsigned)cpu.stop_pc, (unsigned)cpu.last_opcode, (unsigned)cpu.stop_addr);
    }
    CHECK_EQ(cpu.r[0], expect_n);
    for (i = 0; i < expect_n && i < PROG_OUT_WORDS; i++) {
        if (prog_rd32(&g_prog_data[0x100 + i * 4]) != expect[i]) {
            bad = (int)i;
            break;
        }
    }
    if (bad >= 0) {
        printf("  %s: out[%d] = 0x%08x, expected 0x%08x\n", name, bad,
               (unsigned)prog_rd32(&g_prog_data[0x100 + (u32)bad * 4]), (unsigned)expect[bad]);
    }
    CHECK_EQ(bad, -1);
}

static void test_armprog(void)
{
    static const u32 inputs[3][PROG_IN_WORDS] = {
        { 3, 17, 12345, 999, 20, 1000000, 0x00018000u, 0x00030000u,
          0xDEADBEEFu, 0x12345678u, 0x7FFF1234u, 0x0000ABCDu, 0x00F00000u, 0x87654321u, 13, 5 },
        { 0xFFFFFFFFu, 0, 0x80000000u, 1, 0, 0xFFFFFFFFu, 0xFFFF0000u, 0x7FFFFFFFu,
          0xFFFFFFFFu, 0xFFFFFFFFu, 0x80008000u, 0xFFFFFFFFu, 1, 0, 32, 0xFFFFFFF0u },
        { 77, 0xABCDEF01u, 0x0BADF00Du, 0x7FFFFFFFu, 24, 2, 0xFFFFFFF9u, 0x80000001u,
          10, 0x80000000u, 0x00000001u, 0x8000u, 0x0000FFFFu, 0xF0F0F0F0u, 31, 0x7FFFFFF9u },
    };
    u32 k;
    for (k = 0; k < 3; k++) {
        run_prog("arm", armprog_arm, sizeof(armprog_arm), ARMPROG_ARM_ENTRY, 0, inputs[k]);
        run_prog("thumb", armprog_thumb, sizeof(armprog_thumb), ARMPROG_THUMB_ENTRY, 0, inputs[k]);
        run_prog("mix", armprog_mix, sizeof(armprog_mix), ARMPROG_MIX_ENTRY, 1, inputs[k]);
    }
}

/* vm_midi_* go through the API table to the OS MIDI player (src/audio): the
 * file is read out of guest memory, sounds, reports its time back into guest
 * memory, and stops on vm_midi_stop and when the app closes. */
static u32 call_row(mre_runtime *rt, const char *name, u32 a0, u32 a1, u32 a2, u32 a3)
{
    const u32 a[4] = { a0, a1, a2, a3 };
    for (u16 i = 0; i < mre_rows_sys_count; i++) {
        if (strcmp(mre_rows_sys[i].desc.name, name) == 0 && mre_rows_sys[i].fn) {
            return mre_rows_sys[i].fn(rt, a);
        }
    }
    CHECK(0 && "row not found");
    return 0;
}

static int pcm_peak(int frames)
{
    static s16 buf[1024];
    int peak = 0;
    while (frames > 0) {
        const int n = frames < 1024 ? frames : 1024;
        mos_audio_render(buf, n);
        for (int i = 0; i < n; i++) {
            const int v = buf[i] < 0 ? -buf[i] : buf[i];
            peak = v > peak ? v : peak;
        }
        frames -= n;
    }
    return peak;
}

static void test_mre_audio(void)
{
    static mre_runtime rt;
    /* format 0, 96 ticks/quarter: A4 for 96 ticks (0.5 s), end at tick 192 */
    static const u8 smf[] = {
        'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96,
        'M', 'T', 'r', 'k', 0, 0, 0, 13,
        0x00, 0x90, 69, 100, 0x60, 0x80, 69, 0, 0x60, 0xFF, 0x2F, 0x00, 0x00,
    };
    mos_audio_init();
    CHECK_EQ(mre_runtime_init(&rt), MCR_OK);
    CHECK_EQ(mre_runtime_open(&rt, zf_pack, sizeof(zf_pack), g_backing, sizeof(g_backing)), MCR_OK);
    const u32 buf = mre_mem_alloc(&rt, sizeof(smf));
    const u32 out = mre_mem_alloc(&rt, 4);
    CHECK(buf != 0 && out != 0);
    mcr_arm_write_bytes(&rt.cpu, buf, smf, sizeof(smf));

    const u32 h = call_row(&rt, "vm_midi_play_by_bytes", buf, sizeof(smf), 1, 0);
    CHECK(h >= 1);
    CHECK(mos_audio_midi_playing(rt.snd.midi_os));
    CHECK(pcm_peak(4000) > 1000);                 /* 250 ms in: the note sounds */
    call_row(&rt, "vm_midi_get_time", h, out, 0, 0);
    CHECK_EQ(guest32(&rt, out), 250u);
    call_row(&rt, "vm_midi_stop", h, 0, 0, 0);
    pcm_peak(400);
    CHECK_EQ(pcm_peak(800), 0);
    CHECK_EQ(rt.snd.midi_os, 0);

    /* a bad pointer or a rejected file still returns a handle, silently */
    CHECK_EQ(call_row(&rt, "vm_midi_play_by_bytes", 0, sizeof(smf), 1, 0), h + 1u);
    CHECK_EQ(call_row(&rt, "vm_midi_play_by_bytes", buf, 4, 1, 0), h + 2u);
    CHECK_EQ(pcm_peak(800), 0);

    /* closing the app silences it */
    const u32 h2 = call_row(&rt, "vm_midi_play_by_bytes", buf, sizeof(smf), 1, 0);
    CHECK(pcm_peak(800) > 1000);
    mre_runtime_close(&rt);
    pcm_peak(400);
    CHECK_EQ(pcm_peak(800), 0);
    CHECK(h2 > h);
    CHECK(!mos_audio_midi_playing(rt.snd.midi_os));
}

/* A guest function in ARM code that notes its arguments: word 0 = r0, word 1 =
 * r1, word 2 = how often it was called. Returns its address. */
static u32 put_callback(mre_runtime *rt, u32 *notes)
{
    static const u32 k_code[] = {
        0xe59f2014u,    /* ldr r2, [pc, #20] */
        0xe5820000u,    /* str r0, [r2] */
        0xe5821004u,    /* str r1, [r2, #4] */
        0xe5923008u,    /* ldr r3, [r2, #8] */
        0xe2833001u,    /* add r3, r3, #1 */
        0xe5823008u,    /* str r3, [r2, #8] */
        0xe12fff1eu,    /* bx lr */
    };
    const u32 at = mre_mem_alloc(rt, sizeof(k_code) + 4u + 12u);
    *notes = at + (u32)sizeof(k_code) + 4u;
    for (u32 i = 0; i < 7u; i++) {
        mcr_arm_write_u32(&rt->cpu, at + i * 4u, k_code[i]);
    }
    mcr_arm_write_u32(&rt->cpu, at + 28u, *notes);
    for (u32 i = 0; i < 3u; i++) {
        mcr_arm_write_u32(&rt->cpu, *notes + i * 4u, 0);
    }
    return at;
}

/* A resource provider: whatever the number, len and ptr of one file. */
static u32 put_provider(mre_runtime *rt, u32 ptr, u32 len)
{
    const u32 k_code[] = {
        0xe59f2008u,    /* ldr r2, [pc, #8]   length */
        0xe5812000u,    /* str r2, [r1] */
        0xe59f0004u,    /* ldr r0, [pc, #4]   address */
        0xe12fff1eu,    /* bx lr */
        len, ptr};
    const u32 at = mre_mem_alloc(rt, sizeof(k_code));
    for (u32 i = 0; i < 6u; i++) {
        mcr_arm_write_u32(&rt->cpu, at + i * 4u, k_code[i]);
    }
    return at;
}

/* Six arguments: the last two on the guest stack, as AAPCS has it. */
static u32 call_row6(mre_runtime *rt, const char *name, const u32 a[6])
{
    const u32 sp = MRE_STACK_BASE + MRE_STACK_SZ - 64;
    rt->cpu.r[13] = sp;
    mcr_arm_write_u32(&rt->cpu, sp, a[4]);
    mcr_arm_write_u32(&rt->cpu, sp + 4, a[5]);
    for (u16 i = 0; i < mre_rows_sys_count; i++) {
        if (strcmp(mre_rows_sys[i].desc.name, name) == 0) {
            return mre_rows_sys[i].fn(rt, a);
        }
    }
    CHECK(0);
    return 0;
}

static void test_mre_sound(void)
{
    static mre_runtime rt;
    static const u8 smf[] = {
        'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96,
        'M', 'T', 'r', 'k', 0, 0, 0, 13,
        0x00, 0x90, 69, 100, 0x60, 0x80, 69, 0, 0x60, 0xFF, 0x2F, 0x00, 0x00,
    };
    u32 notes = 0, now = 0;
    mos_audio_init();
    mos_audio_set_level(MOS_AUDIO_LEVEL_MAX);
    CHECK_EQ(mre_runtime_init(&rt), MCR_OK);
    CHECK_EQ(mre_runtime_open(&rt, zf_pack, sizeof(zf_pack), g_backing, sizeof(g_backing)), MCR_OK);
    const u32 mp3 = mre_mem_alloc(&rt, sizeof(mp3_game));
    const u32 mid = mre_mem_alloc(&rt, sizeof(smf));
    CHECK(mp3 != 0 && mid != 0);
    mcr_arm_write_bytes(&rt.cpu, mp3, mp3_game, sizeof(mp3_game));
    mcr_arm_write_bytes(&rt.cpu, mid, smf, sizeof(smf));
    const u32 cb = put_callback(&rt, &notes);

    /* vm_audio_play_bytes, as the Mtone games call it: format 5, callback
     * sixth. It sounds, and the end is told once, from a tick. */
    const u32 play[6] = {mp3, sizeof(mp3_game), 5, 0, 5, cb};
    CHECK_EQ(call_row6(&rt, "vm_audio_play_bytes", play), 0u);
    CHECK(pcm_peak(8000) > 5000);
    CHECK_EQ(mre_runtime_tick(&rt, now += 10, 100000), MCR_OK);
    CHECK_EQ(guest32(&rt, notes + 8), 0u);
    const u32 t = call_row(&rt, "vm_audio_get_time", 0, 0, 0, 0);
    CHECK(t >= 450 && t <= 600);
    pcm_peak(16000);
    CHECK_EQ(guest32(&rt, notes + 8), 0u);          /* not from inside the mixer */
    CHECK_EQ(mre_runtime_tick(&rt, now += 10, 100000), MCR_OK);
    CHECK_EQ(guest32(&rt, notes + 8), 1u);
    CHECK_EQ(guest32(&rt, notes), 5u);              /* VM_AUDIO_RESULT_END_OF_FILE */
    CHECK_EQ(mre_runtime_tick(&rt, now += 10, 100000), MCR_OK);
    CHECK_EQ(guest32(&rt, notes + 8), 1u);
    CHECK_EQ(call_row(&rt, "vm_audio_bytes_duration", mp3, sizeof(mp3_game), 5, 0), 1368u);
    CHECK_EQ(call_row(&rt, "vm_audio_bytes_duration", mid, sizeof(smf), 5, 0), 0xffffffffu);

    /* pause, resume and stop answer through their own callback */
    CHECK_EQ(call_row6(&rt, "vm_audio_play_bytes", play), 0u);
    CHECK_EQ(call_row(&rt, "vm_audio_pause", cb, 0, 0, 0), 0u);
    CHECK_EQ(mre_runtime_tick(&rt, now += 10, 100000), MCR_OK);
    CHECK_EQ(guest32(&rt, notes), 2u);
    pcm_peak(1600);
    CHECK_EQ(pcm_peak(1600), 0);
    CHECK_EQ(call_row(&rt, "vm_audio_resume", cb, 0, 0, 0), 0u);
    CHECK_EQ(mre_runtime_tick(&rt, now += 10, 100000), MCR_OK);
    CHECK_EQ(guest32(&rt, notes), 3u);
    CHECK(pcm_peak(8000) > 5000);
    CHECK_EQ(call_row(&rt, "vm_audio_stop", cb, 0, 0, 0), 0u);
    CHECK_EQ(mre_runtime_tick(&rt, now += 10, 100000), MCR_OK);
    CHECK_EQ(guest32(&rt, notes), 1u);
    CHECK_EQ(guest32(&rt, notes + 8), 4u);
    pcm_peak(16000 + 8000);
    CHECK_EQ(mre_runtime_tick(&rt, now += 10, 100000), MCR_OK);
    CHECK_EQ(guest32(&rt, notes + 8), 4u);          /* a stopped file has no end */

    /* bad arguments fail; a format without a decoder is silent */
    const u32 far[6] = {0xf0000000u, 100, 5, 0, 5, cb};
    CHECK_EQ(call_row6(&rt, "vm_audio_play_bytes", far), 0xffffffffu);
    const u32 none[6] = {0, 100, 5, 0, 5, cb};
    CHECK_EQ(call_row6(&rt, "vm_audio_play_bytes", none), 0xffffffffu);
    const u32 amr[6] = {cb, 32, 3, 0, 5, cb};
    CHECK_EQ(call_row6(&rt, "vm_audio_play_bytes", amr), 0u);
    CHECK_EQ(pcm_peak(1600), 0);
    CHECK_EQ(mre_runtime_tick(&rt, now += 10, 100000), MCR_OK);
    CHECK_EQ(guest32(&rt, notes + 8), 4u);
    /* a MIDI file through the audio call ends with the audio code */
    const u32 as_clip[6] = {mid, sizeof(smf), 17, 0, 5, cb};
    CHECK_EQ(call_row6(&rt, "vm_audio_play_bytes", as_clip), 0u);
    CHECK(pcm_peak(4000) > 1000);
    pcm_peak(16000);
    CHECK_EQ(mre_runtime_tick(&rt, now += 10, 100000), MCR_OK);
    CHECK_EQ(guest32(&rt, notes + 8), 5u);
    CHECK_EQ(guest32(&rt, notes), 5u);

    /* vm_midi_play: the app's resource function is asked in the next tick;
     * the callback gets (handle, stopped). */
    CHECK(call_row(&rt, "vm_midi_play", 7, 0, cb, 0) >= 1u);
    CHECK_EQ(mre_runtime_tick(&rt, now += 10, 100000), MCR_OK);
    CHECK_EQ(pcm_peak(1600), 0);                    /* no provider: silence */
    mre_event_register(&rt, "vm_reg_res_provider", put_provider(&rt, mid, sizeof(smf)));
    const u32 h = call_row(&rt, "vm_midi_play", 7, 0, cb, 0);
    CHECK_EQ(pcm_peak(160), 0);
    CHECK_EQ(mre_runtime_tick(&rt, now += 10, 100000), MCR_OK);
    CHECK(pcm_peak(4000) > 1000);
    pcm_peak(16000);
    CHECK_EQ(mre_runtime_tick(&rt, now += 10, 100000), MCR_OK);
    CHECK_EQ(guest32(&rt, notes + 8), 6u);
    CHECK_EQ(guest32(&rt, notes), h);
    CHECK_EQ(guest32(&rt, notes + 4), 2u);          /* VM_STATE_MIDI_STOP */
    /* stopped before the tick came: the file is not played after all */
    const u32 h2 = call_row(&rt, "vm_midi_play", 7, 0, cb, 0);
    call_row(&rt, "vm_midi_stop", h2, 0, 0, 0);
    CHECK_EQ(mre_runtime_tick(&rt, now += 10, 100000), MCR_OK);
    CHECK_EQ(pcm_peak(1600), 0);
    /* repeat is the fourth argument of the _ex form */
    const u32 ex[6] = {mid, sizeof(smf), 0, 2, 5, 0};
    CHECK(call_row6(&rt, "vm_midi_play_by_bytes_ex", ex) > h2);
    pcm_peak(16000 + 1600);                         /* one pass is a second */
    CHECK(pcm_peak(1600) > 1000);                   /* the second pass */
    CHECK_EQ(call_row(&rt, "vm_midi_pause", h, 0, 0, 0), 0xffffffffu);  /* an old handle */
    call_row(&rt, "vm_midi_stop_all", 0, 0, 0, 0);

    /* the game's volume */
    CHECK_EQ(call_row(&rt, "vm_get_volume", 0, 0, 0, 0), 3u);
    int peak[7];
    for (u32 v = 0; v <= 6u; v++) {
        call_row(&rt, "vm_set_volume", v, 0, 0, 0);
        CHECK_EQ(call_row(&rt, "vm_get_volume", 0, 0, 0, 0), v);
        CHECK_EQ(call_row6(&rt, "vm_audio_play_bytes", play), 0u);
        pcm_peak(4000);
        peak[v] = pcm_peak(1600);
    }
    CHECK_EQ(peak[0], 0);
    CHECK(peak[1] > 0 && peak[1] < peak[2] && peak[2] < peak[3]);
    CHECK_EQ(peak[3], peak[6]);
    call_row(&rt, "vm_set_volume", 77, 0, 0, 0);
    CHECK_EQ(call_row(&rt, "vm_get_volume", 0, 0, 0, 0), 6u);
    call_row(&rt, "vm_set_volume", 0, 0, 0, 0);

    /* a file the game wrote; deleting it ends the sound */
    const u32 wname = mre_mem_alloc(&rt, 32), nout = mre_mem_alloc(&rt, 4);
    static const char k_name[] = "e:\\bg.mp3";
    for (u32 i = 0; i < sizeof(k_name); i++) {
        const u8 ch[2] = {(u8)k_name[i], 0};
        mcr_arm_write_bytes(&rt.cpu, wname + 2u * i, ch, 2);
    }
    call_row(&rt, "vm_set_volume", 5, 0, 0, 0);
    CHECK_EQ(call_row(&rt, "vm_audio_play_file", wname, cb, 0, 0), 0xffffffffu);
    const s32 fh = mre_fs_open(&rt, wname, 4, 1);
    CHECK(fh > 0);
    CHECK_EQ(mre_fs_write(&rt, fh, mp3, sizeof(mp3_game), nout), (s32)sizeof(mp3_game));
    mre_fs_close(&rt, fh);
    CHECK_EQ(call_row(&rt, "vm_audio_duration", wname, 0, 0, 0), 1368u);
    CHECK_EQ(call_row(&rt, "vm_audio_play_file", wname, cb, 0, 0), 0u);
    pcm_peak(4000);
    CHECK(pcm_peak(1600) > 5000);
    pcm_peak(20000);
    CHECK_EQ(mre_runtime_tick(&rt, now += 10, 100000), MCR_OK);
    CHECK_EQ(guest32(&rt, notes + 8), 7u);

    /* closing silences, and the next game starts at full volume */
    call_row(&rt, "vm_set_volume", 0, 0, 0, 0);
    CHECK_EQ(call_row6(&rt, "vm_audio_play_bytes", play), 0u);
    mre_runtime_close(&rt);
    CHECK_EQ(mos_clip_current(), 0);
    pcm_peak(1600);
    CHECK_EQ(mre_runtime_open(&rt, zf_pack, sizeof(zf_pack), g_backing, sizeof(g_backing)), MCR_OK);
    CHECK_EQ(call_row(&rt, "vm_get_volume", 0, 0, 0, 0), 3u);
    CHECK_EQ(rt.snd.provider, 0u);
    mre_runtime_close(&rt);
    mos_audio_init();
}

/* vm_sprintf / vm_vsprintf: guest arguments in AAPCS order (r2, r3, stack;
 * 64-bit values on an even slot) or behind a va_list pointer, compared with
 * the host's snprintf. Doubles avoid exact decimal ties, where libc rounds to
 * even and the integer formatter rounds half up. */
static void fmt_case(mre_runtime *rt, u32 fmt_buf, u32 out_buf, u32 va_buf, const char *fmt,
                     const u32 *w, int nw, const char *want)
{
    char got[256];
    u32 a[5];
    int i;
    u32 sp = MRE_STACK_BASE + MRE_STACK_SZ - 256;
    mcr_arm_write_bytes(&rt->cpu, fmt_buf, fmt, (u32)strlen(fmt) + 1);
    /* vm_sprintf: words 0,1 in r2,r3, the rest on the stack */
    rt->cpu.r[0] = out_buf;
    rt->cpu.r[1] = fmt_buf;
    rt->cpu.r[2] = nw > 0 ? w[0] : 0;
    rt->cpu.r[3] = nw > 1 ? w[1] : 0;
    rt->cpu.r[13] = sp;
    for (i = 2; i < nw; i++) {
        mcr_arm_write_u32(&rt->cpu, sp + (u32)(i - 2) * 4u, w[i]);
    }
    a[0] = out_buf; a[1] = fmt_buf; a[2] = rt->cpu.r[2]; a[3] = rt->cpu.r[3]; a[4] = 0;
    CHECK_EQ(mre_h_sprintf(rt, a), (u32)strlen(want));
    memset(got, 0, sizeof(got));
    mcr_arm_read_cstr(&rt->cpu, out_buf, got, sizeof(got));
    if (strcmp(got, want) != 0) {
        printf("  vm_sprintf(\"%s\") = \"%s\", want \"%s\"\n", fmt, got, want);
        CHECK(0);
    }
    /* vm_vsprintf: the same words behind a va_list pointer, shifted by two so
     * the 8-byte alignment of 64-bit values matches the register order */
    for (i = 0; i < nw; i++) {
        mcr_arm_write_u32(&rt->cpu, va_buf + 8u + (u32)i * 4u, w[i]);
    }
    a[0] = out_buf; a[1] = fmt_buf; a[2] = va_buf + 8u;
    CHECK_EQ(mre_h_vsprintf(rt, a), (u32)strlen(want));
    memset(got, 0, sizeof(got));
    mcr_arm_read_cstr(&rt->cpu, out_buf, got, sizeof(got));
    if (strcmp(got, want) != 0) {
        printf("  vm_vsprintf(\"%s\") = \"%s\", want \"%s\"\n", fmt, got, want);
        CHECK(0);
    }
}

static void dbl_words(double d, u32 *lo, u32 *hi)
{
    u64 b;
    memcpy(&b, &d, 8);
    *lo = (u32)b;
    *hi = (u32)(b >> 32);
}

static void test_mre_fmt(void)
{
    static mre_runtime rt;
    char want[256];
    u32 w[8];
    CHECK_EQ(mre_runtime_init(&rt), MCR_OK);
    CHECK_EQ(mre_runtime_open(&rt, zf_pack, sizeof(zf_pack), g_backing, sizeof(g_backing)), MCR_OK);
    const u32 fmtb = mre_mem_alloc(&rt, 128), outb = mre_mem_alloc(&rt, 256);
    const u32 vab = mre_mem_alloc(&rt, 64), strb = mre_mem_alloc(&rt, 32);
    CHECK(fmtb && outb && vab && strb);
    mcr_arm_write_bytes(&rt.cpu, strb, "hello", 6);

    w[0] = (u32)-42; w[1] = 7; w[2] = 0xBEEFu; w[3] = 'Z';
    snprintf(want, sizeof(want), "%d|%u|%x|%c", -42, 7u, 0xBEEFu, 'Z');
    fmt_case(&rt, fmtb, outb, vab, "%d|%u|%x|%c", w, 4, want);

    w[0] = 5; w[1] = (u32)-5; w[2] = 42; w[3] = 42; w[4] = 42; w[5] = 0x1F;
    snprintf(want, sizeof(want), "[%5d][%-5d][%05d][%+d][% d][%#X]", 5, -5, 42, 42, 42, 0x1F);
    fmt_case(&rt, fmtb, outb, vab, "[%5d][%-5d][%05d][%+d][% d][%#X]", w, 6, want);

    w[0] = strb; w[1] = strb; w[2] = 8; w[3] = strb;
    snprintf(want, sizeof(want), "%s/%.3s/%*s|%%", "hello", "hello", 8, "hello");
    fmt_case(&rt, fmtb, outb, vab, "%s/%.3s/%*s|%%", w, 4, want);

    /* 64-bit on an even slot: %d takes slot 0, the pad sits in slot 1 */
    w[0] = 9; w[1] = 0xDEAD; w[2] = 0x89ABCDEFu; w[3] = 0x01234567u;
    snprintf(want, sizeof(want), "%d %lld", 9, (long long)0x0123456789ABCDEFll);
    fmt_case(&rt, fmtb, outb, vab, "%d %lld", w, 4, want);

    w[0] = 0x8000; w[1] = 0x1FF; w[2] = 0777;
    snprintf(want, sizeof(want), "%hd %hhu %o %.0d|", (short)0x8000, (unsigned char)0x1FF, 0777, 0);
    w[3] = 0;
    fmt_case(&rt, fmtb, outb, vab, "%hd %hhu %o %.0d|", w, 4, want);

    {
        static const double vals[] = {3.14159, -2.718281, 0.5, 1234567.891, 0.000123, 100.0, -0.04};
        for (u32 k = 0; k < sizeof(vals) / sizeof(vals[0]); k++) {
            dbl_words(vals[k], &w[0], &w[1]);   /* r2:r3, even slot */
            snprintf(want, sizeof(want), "%f|", vals[k]);
            fmt_case(&rt, fmtb, outb, vab, "%f|", w, 2, want);
            snprintf(want, sizeof(want), "%.2f|", vals[k]);
            fmt_case(&rt, fmtb, outb, vab, "%.2f|", w, 2, want);
            snprintf(want, sizeof(want), "%10.3f|", vals[k]);
            fmt_case(&rt, fmtb, outb, vab, "%10.3f|", w, 2, want);
        }
    }

    /* vm_get_filename: UCS-2 part after the last '\\' or '/' */
    {
        static const char *paths[][2] = {{"e:\\mre\\game.vxp", "game.vxp"},
                                         {"c:/a/b/notes.txt", "notes.txt"},
                                         {"plain.vxp", "plain.vxp"},
                                         {"dir\\", ""}};
        for (u32 k = 0; k < 4; k++) {
            u8 wide[64];
            char back[32];
            u32 n = (u32)strlen(paths[k][0]), i;
            u32 a[5] = {strb + 0, outb, 0, 0, 0};
            const u32 src = vab; /* reuse: 64 bytes */
            memset(wide, 0, sizeof(wide));
            for (i = 0; i < n; i++) {
                wide[i * 2] = (u8)paths[k][0][i];
            }
            mcr_arm_write_bytes(&rt.cpu, src, wide, (n + 1u) * 2u);
            a[0] = src;
            mre_h_get_filename(&rt, a);
            memset(back, 0, sizeof(back));
            for (i = 0; i < sizeof(back) - 1; i++) {
                u8 ch[2];
                mcr_arm_read_bytes(&rt.cpu, outb + i * 2u, ch, 2);
                if (ch[0] == 0 && ch[1] == 0) {
                    break;
                }
                back[i] = (char)ch[0];
            }
            CHECK(strcmp(back, paths[k][1]) == 0);
        }
    }
    /* vm_graphic_get_layer_count follows the layer table */
    {
        u32 a[5] = {0, 0, 0, 0, 0};
        const u32 before = mre_h_layer_count(&rt, a);
        const s32 h = mre_gfx_create_layer(&rt, 0, 0, 16, 16, -1, 0u, 0u);
        CHECK(h >= 0);
        CHECK_EQ(mre_h_layer_count(&rt, a), before + 1u);
        mre_gfx_delete_layer(&rt, h);
        CHECK_EQ(mre_h_layer_count(&rt, a), before);
    }

    /* language: ENG by default, 1..3 accepted, others refused */
    {
        u32 a[5] = {0, 0, 0, 0, 0};
        CHECK_EQ(mre_h_lang_get(&rt, a), 1u);
        a[0] = 2;
        CHECK_EQ(mre_h_lang_set(&rt, a), 1u);
        CHECK_EQ(mre_h_lang_get(&rt, a), 2u);
        a[0] = 9;
        CHECK_EQ(mre_h_lang_set(&rt, a), 0u);
        CHECK_EQ(mre_h_lang_get(&rt, a), 2u);
    }
    mre_runtime_close(&rt);
}

/* GCC/RVCT-style VXP (an ARM ELF): container, resources, relocations, entry
 * ABI (r0 = vm_get_sym_entry) and a refused relocation type. The fixture is
 * our own app (tests/mcr/elfapp, tools/mkelfapp.sh). */
/* Baseline JPEG decoder (mre_jpeg.c) against Pillow's output. */
typedef struct {
    u8 rgb[24 * 16 * 3];
    u32 w, h;
    int out_of_range;
    int alpha_not_255;
} jpeg_out;

static void jpeg_sink(void *ctx, u32 x, u32 y, u8 r, u8 g, u8 b, u8 a)
{
    jpeg_out *o = ctx;
    if (x >= o->w || y >= o->h) {
        o->out_of_range++;
        return;
    }
    if (a != 255) {
        o->alpha_not_255++;
    }
    u8 *p = o->rgb + 3u * (y * o->w + x);
    p[0] = r;
    p[1] = g;
    p[2] = b;
}

static int jpeg_run(const u8 *jpg, u32 len, jpeg_out *o, const char **why)
{
    static u8 work[64 * 1024];
    memset(o, 0, sizeof(*o));
    if (!mre_jpeg_size(jpg, len, &o->w, &o->h)) {
        return -1;
    }
    const u32 need = mre_jpeg_work_bytes(jpg, len);
    if (need == 0 || need + 3 > sizeof(work)) {
        return -1;
    }
    /* deliberately misaligned: the decoder aligns its own state */
    return (int)mre_jpeg_decode(jpg, len, work + 3, need, jpeg_sink, o, why);
}

static int max_diff(const u8 *a, const u8 *b, u32 n)
{
    int m = 0;
    for (u32 i = 0; i < n; i++) {
        const int d = a[i] > b[i] ? a[i] - b[i] : b[i] - a[i];
        m = d > m ? d : m;
    }
    return m;
}

static void test_mre_jpeg(void)
{
    static jpeg_out o;
    const char *why = "";
    u32 w = 0, h = 0;

    /* Greyscale 9x7 (not a multiple of 8): every pixel within 2 of Pillow. */
    CHECK_EQ(jpeg_run(jpg_gray, sizeof(jpg_gray), &o, &why), MCR_OK);
    CHECK_EQ(o.w, 9);
    CHECK_EQ(o.h, 7);
    CHECK_EQ(o.out_of_range, 0);
    CHECK_EQ(o.alpha_not_255, 0);
    {
        u8 grey[9 * 7];
        int same = 1;
        for (u32 i = 0; i < 9 * 7; i++) {
            grey[i] = o.rgb[3 * i];
            same &= o.rgb[3 * i] == o.rgb[3 * i + 1] && o.rgb[3 * i] == o.rgb[3 * i + 2];
        }
        CHECK(same);
        CHECK(max_diff(grey, ref_gray, sizeof(ref_gray)) <= 2);
    }

    /* YCbCr 4:4:4, 13x10. */
    CHECK_EQ(jpeg_run(jpg_rgb444, sizeof(jpg_rgb444), &o, &why), MCR_OK);
    CHECK_EQ(o.w, 13);
    CHECK_EQ(o.h, 10);
    CHECK(max_diff(o.rgb, ref_rgb444, sizeof(ref_rgb444)) <= 2);

    /* 4:2:0, 24x16 (two MCUs wide), one colour: every pixel near it. */
    CHECK_EQ(jpeg_run(jpg_solid420, sizeof(jpg_solid420), &o, &why), MCR_OK);
    CHECK_EQ(o.w, 24);
    CHECK_EQ(o.h, 16);
    {
        int worst = 0;
        for (u32 i = 0; i < 24 * 16; i++) {
            const u8 want[3] = {200, 60, 120};
            const int d = max_diff(o.rgb + 3 * i, want, 3);
            worst = d > worst ? d : worst;
        }
        CHECK(worst <= 4);
    }

    /* Progressive: refused with a reason, size still readable. */
    CHECK(mre_jpeg_size(jpg_prog, sizeof(jpg_prog), &w, &h));
    CHECK_EQ(w, 13);
    CHECK_EQ(jpeg_run(jpg_prog, sizeof(jpg_prog), &o, &why), MCR_ERR_UNSUPPORTED);
    CHECK(strcmp(why, "JPEG: progressive not supported") == 0);

    /* Truncated or damaged data fails cleanly, never writes outside. */
    for (u32 cut = 4; cut < sizeof(jpg_rgb444); cut += 37) {
        const int st = jpeg_run(jpg_rgb444, cut, &o, &why);
        CHECK(st == MCR_OK || st == MCR_ERR_FORMAT || st == -1);
        CHECK_EQ(o.out_of_range, 0);
    }
    {
        static u8 bad[sizeof(jpg_rgb444)];
        memcpy(bad, jpg_rgb444, sizeof(bad));
        for (u32 i = sizeof(bad) / 2; i < sizeof(bad) - 2; i += 3) {
            bad[i] ^= 0x5A;
        }
        const int st = jpeg_run(bad, sizeof(bad), &o, &why);
        CHECK(st == MCR_OK || st == MCR_ERR_FORMAT);
        CHECK_EQ(o.out_of_range, 0);
    }

    /* Not a JPEG. */
    CHECK_EQ(mre_jpeg_size((const u8 *)"GIF89a....", 10, &w, &h), 0);
    CHECK_EQ(mre_jpeg_work_bytes((const u8 *)"GIF89a....", 10), 0);
}

/* Any API row by name, graphics or system. */
static u32 call_any(mre_runtime *rt, const char *name, u32 a0, u32 a1, u32 a2, u32 a3)
{
    const u32 a[4] = { a0, a1, a2, a3 };
    for (u16 i = 0; i < mre_rows_gfx_count; i++) {
        if (strcmp(mre_rows_gfx[i].desc.name, name) == 0 && mre_rows_gfx[i].fn) {
            return mre_rows_gfx[i].fn(rt, a);
        }
    }
    for (u16 i = 0; i < mre_rows_sys_count; i++) {
        if (strcmp(mre_rows_sys[i].desc.name, name) == 0 && mre_rows_sys[i].fn) {
            return mre_rows_sys[i].fn(rt, a);
        }
    }
    CHECK(0 && "row not found");
    return 0;
}

static u32 put_wstr(mre_runtime *rt, const char *ascii)
{
    const u32 n = (u32)strlen(ascii);
    const u32 at = mre_mem_alloc(rt, (n + 1u) * 2u);
    for (u32 i = 0; i <= n; i++) {
        const u8 c[2] = {(u8)ascii[i], 0};
        mcr_arm_write_bytes(&rt->cpu, at + i * 2u, c, 2);
    }
    return at;
}

/* APIs the 2026-12-18 game batch asked for, and the font sizes. */
static void test_mre_batch_apis(void)
{
    static mre_runtime rt;
    CHECK_EQ(mre_runtime_init(&rt), MCR_OK);
    CHECK_EQ(mre_runtime_open(&rt, zf_pack, sizeof(zf_pack), g_backing, sizeof(g_backing)), MCR_OK);

    /* MRE apps run with the null page on (mre_runtime.h MRE_NULL_PAGE). */
    CHECK_EQ(rt.cpu.null_page_size, MRE_NULL_PAGE);

    /* Fonts: medium by default; the three sizes differ (Gmobi checks that);
     * vm_font_set_font_style does not change the size. */
    const u32 hi = put_wstr(&rt, "Hi");
    const u32 h_med = call_any(&rt, "vm_graphic_get_string_height", hi, 0, 0, 0);
    call_any(&rt, "vm_graphic_set_font", 0, 0, 0, 0);
    const u32 h_small = call_any(&rt, "vm_graphic_get_string_height", hi, 0, 0, 0);
    const u32 w_small = call_any(&rt, "vm_graphic_get_string_width", hi, 0, 0, 0);
    call_any(&rt, "vm_graphic_set_font", 2, 0, 0, 0);
    const u32 h_large = call_any(&rt, "vm_graphic_get_string_height", hi, 0, 0, 0);
    const u32 w_large = call_any(&rt, "vm_graphic_get_string_width", hi, 0, 0, 0);
    CHECK_EQ(h_small, 14);
    CHECK_EQ(h_med, 18);
    CHECK_EQ(h_large, 24);
    CHECK(w_small < w_large);
    CHECK_EQ(w_large, call_any(&rt, "vm_graphic_get_character_width", 'H', 0, 0, 0) +
                          call_any(&rt, "vm_graphic_get_character_width", 'i', 0, 0, 0));
    CHECK_EQ(call_any(&rt, "vm_font_set_font_style", 1, 0, 0, 0), 0);
    CHECK_EQ(call_any(&rt, "vm_graphic_get_character_height", 0, 0, 0, 0), 24);
    CHECK_EQ(call_any(&rt, "vm_graphic_get_string_baseline", hi, 0, 0, 0), 19);
    call_any(&rt, "vm_graphic_set_font", 7, 0, 0, 0);       /* not a size: medium */
    CHECK_EQ(call_any(&rt, "vm_graphic_get_character_height", 0, 0, 0, 0), 18);

    /* Small answers. */
    CHECK_EQ(call_any(&rt, "vm_is_support_keyborad", 0, 0, 0, 0), 1);
    CHECK_EQ(call_any(&rt, "vm_graphic_get_bits_per_pixel", 0, 0, 0, 0), 2);
    {
        const u32 p = call_any(&rt, "vm_get_gmobi_language", 0, 0, 0, 0);
        char code[4] = {0};
        CHECK(p != 0 && mcr_arm_read_cstr(&rt.cpu, p, code, sizeof(code)));
        CHECK(strcmp(code, "en") == 0);
    }

    /* vm_ucs2_string: a UCS-2 copy; two results stay valid at once. */
    {
        const u32 a = mre_mem_alloc(&rt, 16);
        const u32 b = mre_mem_alloc(&rt, 16);
        mcr_arm_write_bytes(&rt.cpu, a, "e:\\mre", 7);
        mcr_arm_write_bytes(&rt.cpu, b, "C:\\x", 5);
        const u32 ua = call_any(&rt, "vm_ucs2_string", a, 0, 0, 0);
        const u32 ub = call_any(&rt, "vm_ucs2_string", b, 0, 0, 0);
        CHECK(ua != 0 && ub != 0 && ua != ub);
        CHECK_EQ(guest16(&rt, ua), 'e');
        CHECK_EQ(guest16(&rt, ua + 2), ':');
        CHECK_EQ(guest16(&rt, ua + 10), 'e');
        CHECK_EQ(guest16(&rt, ua + 12), 0);
        CHECK_EQ(guest16(&rt, ub), 'C');
        CHECK_EQ(guest16(&rt, ub + 8), 0);
        CHECK_EQ(call_any(&rt, "vm_ucs2_string", 0, 0, 0, 0), 0);
    }

    /* Rows with no known layout: 0, and the buffer untouched. */
    {
        const u32 buf = mre_mem_alloc(&rt, 128);
        const u8 fill[4] = {0xAB, 0xAB, 0xAB, 0xAB};
        mcr_arm_write_bytes(&rt.cpu, buf, fill, 4);
        CHECK_EQ(call_any(&rt, "vm_get_sysconf", buf, 0, 0, 0), 0);
        CHECK_EQ(call_any(&rt, "vm_get_app_state_list", buf, 0, 0, 0), 0);
        CHECK_EQ(guest32(&rt, buf), 0xABABABABu);
    }

    /* JPEG through both image calls; vm_dd_* reads it like the new API. */
    {
        const u32 j = mre_mem_alloc(&rt, sizeof(jpg_rgb444));
        mcr_arm_write_bytes(&rt.cpu, j, jpg_rgb444, sizeof(jpg_rgb444));
        const u32 c1 = call_any(&rt, "vm_graphic_load_image", j, sizeof(jpg_rgb444), 0, 0);
        const u32 c2 = call_any(&rt, "vm_dd_load_image", j, sizeof(jpg_rgb444), 0, 0);
        CHECK(c1 != 0 && (s32)c1 > 0);
        CHECK(c2 != 0 && (s32)c2 > 0);
        const u32 prop = call_any(&rt, "vm_dd_get_img_property", c2, 1, 0, 0);
        CHECK_EQ(prop, c2 + 8u);
        CHECK_EQ(guest16(&rt, prop + 6), 13);     /* width  */
        CHECK_EQ(guest16(&rt, prop + 8), 10);     /* height */
        CHECK_EQ(call_any(&rt, "vm_dd_get_frame_number", c2, 0, 0, 0), 1);
        /* first pixel near Pillow's (ref_rgb444[0..2]) */
        const u16 px = guest16(&rt, c2 + MRE_CANVAS_HDR);
        const int r = ((px >> 11) & 31) * 255 / 31, g = ((px >> 5) & 63) * 255 / 63;
        CHECK(r - ref_rgb444[0] < 12 && ref_rgb444[0] - r < 12);
        CHECK(g - ref_rgb444[1] < 12 && ref_rgb444[1] - g < 12);
        /* vm_dd_clean fills the whole canvas */
        call_any(&rt, "vm_dd_clean", c2 + MRE_CANVAS_HDR, 0x07E0, 0, 0);
        CHECK_EQ(guest16(&rt, c2 + MRE_CANVAS_HDR), 0x07E0);
        CHECK_EQ(guest16(&rt, c2 + MRE_CANVAS_HDR + (13u * 10u - 1u) * 2u), 0x07E0);
        call_any(&rt, "vm_graph_release_surface", c2, 0, 0, 0);
        CHECK_EQ(call_any(&rt, "vm_dd_get_frame_number", c2, 0, 0, 0), 0);
        /* a failed decode is NULL for vm_dd_load_image, an error code for the
         * new call */
        CHECK_EQ(call_any(&rt, "vm_dd_load_image", j, 8, 0, 0), 0);
        CHECK((s32)call_any(&rt, "vm_graphic_load_image", j, 8, 0, 0) < 0);
        /* progressive JPEG: refused cleanly */
        const u32 pj = mre_mem_alloc(&rt, sizeof(jpg_prog));
        mcr_arm_write_bytes(&rt.cpu, pj, jpg_prog, sizeof(jpg_prog));
        CHECK_EQ(call_any(&rt, "vm_dd_load_image", pj, sizeof(jpg_prog), 0, 0), 0);
    }
    mre_runtime_close(&rt);
}

static void test_mre_elf(void)
{
    static mre_runtime rt;
    static u8 file[sizeof(elfapp_vxp)];
    mcr_container c;
    const mcr_pk_res *r;
    u32 v;

    CHECK_EQ(mcr_container_parse(elfapp_vxp, sizeof(elfapp_vxp), &c), MCR_OK);
    CHECK_EQ(c.packed, 0);
    CHECK_EQ(c.elf, 1);
    CHECK(strcmp(c.name, "ElfTest") == 0);  /* UCS-2 tag folded to ASCII */
    CHECK(strcmp(c.developer, "Francis") == 0);
    CHECK_EQ(c.ram_kb, 512u);
    r = mcr_container_res(&c, "hello.txt");
    CHECK(r != NULL);
    if (r != NULL) {
        CHECK_EQ(r->size, 17u);
        CHECK(memcmp(elfapp_vxp + r->offset, "resource-bytes-OK", 17) == 0);
    }

    CHECK_EQ(mre_runtime_init(&rt), MCR_OK);
    CHECK_EQ(mre_runtime_open(&rt, elfapp_vxp, sizeof(elfapp_vxp), g_backing, sizeof(g_backing)), MCR_OK);
    CHECK_EQ(rt.cpu.r[0], MRE_STUB_PAGE);  /* vm_get_sym_entry in r0 */
    CHECK_EQ(mre_runtime_run(&rt, 100000u), MCR_OK);
    CHECK_EQ(rt.cpu.r[0], 0x1234u);
    {
        const u32 res = MRE_IMAGE_BASE + (ELFAPP_RESULT - ELFAPP_LINK_BASE);
        CHECK(mcr_arm_read_u32(&rt.cpu, res + 0, &v) && v == 0x600Du);  /* import resolved */
        CHECK(mcr_arm_read_u32(&rt.cpu, res + 8, &v) && v == 2u);       /* data pointer relocated */
        CHECK(mcr_arm_read_u32(&rt.cpu, res + 12, &v) && v == 'n');     /* string table relocated */
        CHECK(mcr_arm_read_u32(&rt.cpu, res + 16, &v) && v == MRE_STUB_PAGE);
        CHECK(mcr_arm_read_u32(&rt.cpu, res + 20, &v) && v == 0xC0FFEEu);
    }
    mre_runtime_close(&rt);

    /* An unknown relocation type stops the load and names the type. */
    memcpy(file, elfapp_vxp, sizeof(file));
    {
        u32 shoff, i;
        u16 shent, shnum;
        memcpy(&shoff, file + 32, 4);
        memcpy(&shent, file + 46, 2);
        memcpy(&shnum, file + 48, 2);
        for (i = 0; i < shnum; i++) {
            u32 type, off;
            memcpy(&type, file + shoff + i * shent + 4, 4);
            memcpy(&off, file + shoff + i * shent + 16, 4);
            if (type == 9u) {
                file[off + 4] = 99;   /* first REL entry: type 99 */
                break;
            }
        }
    }
    CHECK_EQ(mre_runtime_init(&rt), MCR_OK);
    CHECK(mre_runtime_open(&rt, file, sizeof(file), g_backing, sizeof(g_backing)) != MCR_OK);
    CHECK(strstr(mre_runtime_reason(&rt), "relocation type 99") != NULL);
    mre_runtime_close(&rt);

    /* A segment that points past the end of the file is refused, not read. */
    memcpy(file, elfapp_vxp, sizeof(file));
    {
        u32 phoff;
        memcpy(&phoff, file + 28, 4);
        file[phoff + 16 + 3] = 0x7F;  /* p_filesz of the first header: huge */
    }
    CHECK_EQ(mre_runtime_init(&rt), MCR_OK);
    CHECK(mre_runtime_open(&rt, file, sizeof(file), g_backing, sizeof(g_backing)) != MCR_OK);
    mre_runtime_close(&rt);
}

int main(void)
{
    /* One line per group: when a check fails, the last printed group is the
     * one to look at first. */
    struct { const char *name; void (*fn)(void); } groups[] = {
        { "parse", test_parse },
        { "parse-bad", test_parse_bad },
        { "validate-bad", test_validate_bad },
        { "memory", test_memory },
        { "graphics", test_gfx },
        { "input", test_input },
        { "timer", test_time },
        { "files", test_files_and_resources },
        { "lifecycle", test_runtime_lifecycle },
        { "api", test_api },
        { "diagnostics", test_diagnostics },
        { "mre-runtime", test_mre_runtime },
        { "arm-exec", test_arm },
        { "arm-v5te", test_arm_v5te },
        { "thumb", test_thumb },
        { "arm-programs", test_armprog },
        { "mre-services", test_mre_services },
        { "mre-audio", test_mre_audio },
        { "mre-sound", test_mre_sound },
        { "mre-fmt", test_mre_fmt },
        { "mre-elf", test_mre_elf },
        { "mre-jpeg", test_mre_jpeg },
        { "mre-batch-apis", test_mre_batch_apis },
        { "profiles", test_profiles }
    };
    int i;

    for (i = 0; i < (int)(sizeof(groups) / sizeof(groups[0])); i++) {
        int before = g_fails;
        printf("mcr test: %s\n", groups[i].name);
        fflush(stdout);
        groups[i].fn();
        if (g_fails != before) {
            printf("mcr test: %s had %d failure(s)\n", groups[i].name, g_fails - before);
        }
    }

    printf("mcr tests: %d checks, %d failure(s)\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
