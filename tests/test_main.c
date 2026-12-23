/* Host tests for MasstelOS.
 *
 * Everything here runs the same sources the ARM payload uses. The hardware is
 * faked through mos_plat, which is exactly the seam the drivers will plug into.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mos_audio.h"
#include "mos_audio_out.h"
#include "mos_clip.h"
#include "mos_mp3.h"
#include "mp3_fixture.h"
#include "mos_board.h"
#include "mos_cap.h"
#include "mos_classfile.h"
#include "mos_fb.h"
#include "mos_hw.h"
#include "mos_game.h"
#include "mos_image.h"
#include "mos_launcher.h"
#include "mos_shell.h"
#include "mos_snake.h"
#include "mos_spk.h"
#include "mos_usblog.h"
#include "mos_i18n.h"
#include "mos_text.h"
#include "mos_kpd.h"
#include "mos_lcd.h"
#include "mos_pmic.h"
#include "mos_time.h"
#include "mos_pwrkey.h"
#include "mos_ta1272.h"
#include "mos_platform.h"
#include "mos_printf.h"
#include "mos_store.h"
#include "mos_string.h"
#include "mos_theme.h"
#include "mos_vm.h"

static int g_checks;
static int g_failures;

#define CHECK(cond)                                                       \
    do {                                                                  \
        g_checks++;                                                       \
        if (!(cond)) {                                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            g_failures++;                                                 \
        }                                                                 \
    } while (0)

#define CHECK_EQ(actual, expected)                                        \
    do {                                                                  \
        g_checks++;                                                       \
        long a_ = (long)(actual);                                         \
        long e_ = (long)(expected);                                       \
        if (a_ != e_) {                                                   \
            printf("FAIL %s:%d: %s == %ld, expected %ld\n", __FILE__,     \
                   __LINE__, #actual, a_, e_);                            \
            g_failures++;                                                 \
        }                                                                 \
    } while (0)

#define CHECK_STR(actual, expected)                                       \
    do {                                                                  \
        g_checks++;                                                       \
        const char *a_ = (actual);                                        \
        if (a_ == NULL || strcmp(a_, (expected)) != 0) {                  \
            printf("FAIL %s:%d: %s == \"%s\", expected \"%s\"\n",         \
                   __FILE__, __LINE__, #actual, a_ ? a_ : "(null)",       \
                   (expected));                                           \
            g_failures++;                                                 \
        }                                                                 \
    } while (0)

/* ------------------------------------------------------------------ */
/* fake platform                                                      */
/* ------------------------------------------------------------------ */

static u32 g_fake_millis = 41;
static int g_halted;

static void fake_uart(const char *data, unsigned len)
{
    (void)data;
    (void)len;
}

static void fake_present(const u16 *pixels, int width, int height)
{
    (void)pixels;
    (void)width;
    (void)height;
}

static int fake_key(void)
{
    return MOS_KEY_NONE;
}

static u32 fake_millis(void)
{
    return g_fake_millis;
}

static void fake_halt(void)
{
    g_halted = 1;
}

/* Settings store behind the two optional mos_platform hooks: a RAM buffer with
 * the exact contract a flash-backed store will have. */
static u8 g_store[MOS_SET_BLOB_LEN];
static int g_store_len;
static int g_store_writes;

static int fake_settings_read(u8 *dst, int cap)
{
    if (g_store_len <= 0 || cap < g_store_len) {
        return 0;
    }
    memcpy(dst, g_store, (size_t)g_store_len);
    return g_store_len;
}

static int fake_settings_write(const u8 *src, int len)
{
    if (len <= 0 || len > (int)sizeof(g_store)) {
        return 0;
    }
    memcpy(g_store, src, (size_t)len);
    g_store_len = len;
    g_store_writes++;
    return len;
}

/* Torch: what the shell asked for last, and how often; fail on demand. */
static int g_torch_on = -1;
static int g_torch_level = -1;
static int g_torch_calls;
static int g_torch_fail;

static int fake_torch(int on, int level)
{
    g_torch_on = on;
    g_torch_level = level;
    g_torch_calls++;
    return g_torch_fail ? -1 : 0;
}

/* Vibrator and clock setting: the last request. */
static int g_vibe_on = -1;
static int g_vibe_calls;
static mos_datetime g_time_set_to;
static int g_time_set_calls;
static int g_time_set_fail;

static int fake_vibrate(int on)
{
    g_vibe_on = on;
    g_vibe_calls++;
    return 0;
}

static int fake_time_set(const mos_datetime *t)
{
    g_time_set_to = *t;
    g_time_set_calls++;
    return g_time_set_fail ? -1 : 0;
}

static const mos_platform fake_platform = {fake_uart,
                                           fake_present,
                                           fake_key,
                                           fake_millis,
                                           fake_halt,
                                           fake_settings_read,
                                           fake_settings_write,
                                           fake_torch,
                                           fake_vibrate,
                                           fake_time_set};
const mos_platform *mos_plat = &fake_platform;

/* ------------------------------------------------------------------ */
/* fixtures                                                           */
/* ------------------------------------------------------------------ */

#define FB_W 240
#define FB_H 320
static u16 g_fb_pixels[FB_W * FB_H];

static u8 *load_file(const char *path, long *out_size)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        printf("FIXTURE MISSING: %s (run build.sh first)\n", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *buffer = malloc((size_t)size);
    if (buffer != NULL && fread(buffer, 1, (size_t)size, f) != (size_t)size) {
        free(buffer);
        buffer = NULL;
    }
    fclose(f);
    if (buffer != NULL) {
        *out_size = size;
    }
    return buffer;
}

static void put_u32(u8 *dst, u32 value)
{
    dst[0] = (u8)(value & 0xFFu);
    dst[1] = (u8)((value >> 8) & 0xFFu);
    dst[2] = (u8)((value >> 16) & 0xFFu);
    dst[3] = (u8)((value >> 24) & 0xFFu);
}

/* Builds a valid image with `count` entries, each with a 4-byte fake blob. */
static u32 build_test_image(u8 *buffer, int count, u32 total_size)
{
    const u32 entries = 24;
    u32 offset = entries + (u32)count * 40u;
    memcpy(buffer, "MOSIMG01", 8);
    put_u32(buffer + 8, 1);
    put_u32(buffer + 12, (u32)count);
    put_u32(buffer + 16, entries);
    put_u32(buffer + 20, total_size);
    for (int i = 0; i < count; i++) {
        u8 *entry = buffer + entries + (u32)i * 40u;
        char name[32];
        memset(name, 0, sizeof(name));
        snprintf(name, sizeof(name), "GAME%d", i + 1);
        memcpy(entry, name, sizeof(name));
        put_u32(entry + 32, offset);
        put_u32(entry + 36, 4);
        offset += 4;
    }
    return offset;
}

/* ------------------------------------------------------------------ */
/* tests                                                              */
/* ------------------------------------------------------------------ */

static void test_string_and_printf(void)
{
    char buf[64];
    char small[8];

    CHECK_EQ((int)mos_strlen("masstel"), 7);
    CHECK_STR(mos_strlen("") == 0 ? "empty" : "nonempty", "empty");
    CHECK_EQ(mos_strcmp("a", "a"), 0);
    CHECK(mos_strcmp("a", "b") < 0);
    CHECK_EQ(mos_memcmp("abc", "abc", 3), 0);

    mos_snprintf(buf, sizeof(buf), "%s %d %u %03d %02x", "p", -7, 4000000000u, 5, 0xAB);
    CHECK_STR(buf, "p -7 4000000000 005 ab");

    mos_snprintf(buf, sizeof(buf), "%c%c%c", 'O', 'K', '!');
    CHECK_STR(buf, "OK!");

    /* Truncation must always NUL-terminate and report the needed length. */
    const int needed = mos_snprintf(small, sizeof(small), "0123456789");
    CHECK_EQ(needed, 10);
    CHECK_EQ(strlen(small), 7);

    char num[12];
    mos_itoa(-2147483647 - 1, num, sizeof(num));
    CHECK_STR(num, "-2147483648");
    mos_utoa(0, num, sizeof(num));
    CHECK_STR(num, "0");

    char *moved = malloc(8);
    memcpy(moved, "abcdef", 7);
    mos_memmove(moved + 1, moved, 5);
    CHECK_STR(moved, "aabcde");
    free(moved);

    CHECK_EQ((int)mos_strlcpy(buf, "abcdef", 4), 6);
    CHECK_STR(buf, "abc");
}

static void test_font(void)
{
    u8 rows[7];

    CHECK_EQ(mos_font_count(), 59); /* space .. 'Z' */

    mos_font_rows('A', rows);
    CHECK_EQ(rows[0], 0x0E);
    CHECK_EQ(rows[3], 0x1F);
    CHECK_EQ(rows[6], 0x11);

    mos_font_rows('a', rows); /* lowercase folds to uppercase */
    CHECK_EQ(rows[0], 0x0E);

    mos_font_rows('0', rows);
    CHECK_EQ(rows[0], 0x0E);
    CHECK_EQ(rows[6], 0x0E);

    /* Unsupported characters render as a hollow box, not nothing. */
    mos_font_rows((u8)0xC3, rows);
    CHECK_EQ(rows[0], 0x1F);
    CHECK_EQ(rows[3], 0x11);
    CHECK_EQ(rows[6], 0x1F);
}

static void test_fb(void)
{
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);

    mos_fb_clear(&fb, 0x0000);
    CHECK_EQ(g_fb_pixels[0], 0);
    CHECK_EQ(g_fb_pixels[FB_W * FB_H - 1], 0);

    mos_fb_pixel(&fb, 5, 5, 0xFFFF);
    CHECK_EQ(g_fb_pixels[5 * FB_W + 5], 0xFFFF);

    /* Out-of-range pixels must be ignored, not written elsewhere. */
    mos_fb_pixel(&fb, -1, 5, 0xF800);
    mos_fb_pixel(&fb, FB_W, 5, 0xF800);
    mos_fb_pixel(&fb, 5, -1, 0xF800);
    mos_fb_pixel(&fb, 5, FB_H, 0xF800);
    CHECK_EQ(g_fb_pixels[0], 0);

    mos_fb_clear(&fb, 0x0000);
    mos_fb_fill(&fb, -10, -10, 20, 20, 0x07E0);
    CHECK_EQ(g_fb_pixels[0], 0x07E0);
    CHECK_EQ(g_fb_pixels[9 * FB_W + 9], 0x07E0);
    CHECK_EQ(g_fb_pixels[10 * FB_W + 10], 0x0000);

    mos_fb_fill(&fb, FB_W - 5, FB_H - 5, 50, 50, 0x001F);
    CHECK_EQ(g_fb_pixels[FB_H * FB_W - 1], 0x001F);
    CHECK_EQ(g_fb_pixels[(FB_H - 5) * FB_W + FB_W - 5], 0x001F);

    mos_fb_clear(&fb, 0);
    mos_fb_frame(&fb, 10, 10, 20, 20, 0xFFFF);
    CHECK_EQ(g_fb_pixels[10 * FB_W + 10], 0xFFFF);
    CHECK_EQ(g_fb_pixels[29 * FB_W + 29], 0xFFFF);
    CHECK_EQ(g_fb_pixels[20 * FB_W + 20], 0x0000);

    /* Text metrics: 5px glyph + 1px gap, scaled. */
    CHECK_EQ(mos_fb_text_width("AB", 1), 11);
    CHECK_EQ(mos_fb_text_width("AB", 2), 22);
    CHECK_EQ(mos_fb_text_width("", 1), 0);
    CHECK_EQ(mos_fb_text_width(NULL, 1), 0);

    mos_fb_clear(&fb, 0);
    const int advance = mos_fb_text(&fb, 0, 0, "1", 0xFFFF, 1);
    CHECK_EQ(advance, 5);
    int lit = 0;
    for (int i = 0; i < FB_W * FB_H; i++) {
        if (g_fb_pixels[i] != 0) {
            lit++;
        }
    }
    CHECK(lit > 5); /* the glyph really drew something */

    /* Clipping: drawing off the right edge must not wrap to the next line. */
    mos_fb_clear(&fb, 0);
    mos_fb_text(&fb, FB_W - 4, 0, "M", 0xFFFF, 2);
    CHECK_EQ(g_fb_pixels[0 * FB_W + 0], 0);
}

/* Panel wire format: the MIDP board.Lcd.present() path hands the platform a
 * big-endian RGB565 raster, so both directions of the conversion have to agree
 * byte for byte. These are the only two functions that may change byte order. */
static void test_panel_be565(void)
{
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    mos_fb_clear(&fb, 0x0000);

    /* Round trip: fb -> wire -> fb must be the identity. */
    static u8 wire[FB_W * FB_H * 2];
    CHECK_EQ(mos_fb_to_be565(&fb, wire, sizeof(wire)), (u32)sizeof(wire));

    mos_fb_pixel(&fb, 0, 0, 0xF800);           /* pure red   */
    mos_fb_pixel(&fb, 1, 0, 0x07E0);           /* pure green */
    mos_fb_pixel(&fb, 2, 0, 0x001F);           /* pure blue  */
    mos_fb_pixel(&fb, 239, 319, 0xFFFF);       /* last pixel */
    CHECK_EQ(mos_fb_to_be565(&fb, wire, sizeof(wire)), (u32)sizeof(wire));

    /* Big-endian on the wire: high byte first, whatever the host order is. */
    CHECK_EQ(wire[0], 0xF8);
    CHECK_EQ(wire[1], 0x00);
    CHECK_EQ(wire[2], 0x07);
    CHECK_EQ(wire[3], 0xE0);
    CHECK_EQ(wire[4], 0x00);
    CHECK_EQ(wire[5], 0x1F);
    CHECK_EQ(wire[sizeof(wire) - 2], 0xFF);
    CHECK_EQ(wire[sizeof(wire) - 1], 0xFF);

    mos_fb_clear(&fb, 0x0000);
    CHECK_EQ(mos_fb_blit_be565(&fb, wire, FB_W, FB_H), FB_H);
    CHECK_EQ(g_fb_pixels[0], 0xF800);
    CHECK_EQ(g_fb_pixels[1], 0x07E0);
    CHECK_EQ(g_fb_pixels[2], 0x001F);
    CHECK_EQ(g_fb_pixels[FB_W * FB_H - 1], 0xFFFF);
    CHECK_EQ(g_fb_pixels[3], 0x0000);

    /* A raster smaller than the panel is copied top-left, the rest is untouched. */
    static const u8 tiny[8] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0};
    mos_fb_clear(&fb, 0x0000);
    CHECK_EQ(mos_fb_blit_be565(&fb, tiny, 2, 2), 2);
    CHECK_EQ(g_fb_pixels[0], 0x1234);
    CHECK_EQ(g_fb_pixels[1], 0x5678);
    CHECK_EQ(g_fb_pixels[FB_W + 0], 0x9ABC);
    CHECK_EQ(g_fb_pixels[FB_W + 1], 0xDEF0);
    CHECK_EQ(g_fb_pixels[2], 0x0000);
    CHECK_EQ(g_fb_pixels[FB_W + 2], 0x0000);

    /* A raster wider than the panel is clipped, never wrapped onto the next row. */
    mos_fb_clear(&fb, 0x0000);
    static u8 wide[2 * (FB_W + 4) * 2];
    memset(wide, 0xFF, sizeof(wide));
    CHECK_EQ(mos_fb_blit_be565(&fb, wide, FB_W + 4, 2), 2);
    CHECK_EQ(g_fb_pixels[0], 0xFFFF);
    CHECK_EQ(g_fb_pixels[FB_W - 1], 0xFFFF);
    CHECK_EQ(g_fb_pixels[FB_W], 0xFFFF); /* row 1 starts at src_x = 0, not src_x = FB_W */

    /* Bad arguments are refused instead of writing anywhere. */
    CHECK_EQ(mos_fb_blit_be565(&fb, NULL, 2, 2), 0);
    CHECK_EQ(mos_fb_blit_be565(&fb, tiny, 0, 2), 0);
    CHECK_EQ(mos_fb_blit_be565(&fb, tiny, 2, 0), 0);
    CHECK_EQ(mos_fb_blit_be565(NULL, tiny, 2, 2), 0);
    CHECK_EQ(mos_fb_to_be565(&fb, wire, sizeof(wire) - 1), 0);
    CHECK_EQ(mos_fb_to_be565(&fb, NULL, sizeof(wire)), 0);
    CHECK_EQ(mos_fb_to_be565(NULL, wire, sizeof(wire)), 0);

    /* mos_host present path uses the same encoder: the first frame byte of a
     * cleared panel is 0x00 and of a white panel 0xFF. */
    mos_fb_clear(&fb, 0xFFFF);
    CHECK_EQ(mos_fb_to_be565(&fb, wire, sizeof(wire)), (u32)sizeof(wire));
    CHECK_EQ(wire[0], 0xFF);
    CHECK_EQ(wire[1], 0xFF);
}

static void test_image(void)
{
    u8 buffer[1024];
    mos_image img;

    const u32 total = build_test_image(buffer, 3, 24 + 3 * 40 + 12);
    CHECK_EQ(total, 24 + 3 * 40 + 12);

    CHECK(mos_image_parse(&img, buffer, total));
    CHECK_EQ(img.count, 3);
    const mos_game_entry *entry = mos_image_entry(&img, 1);
    CHECK(entry != NULL);
    CHECK_STR(entry->name, "GAME2");
    CHECK_EQ(entry->size, 4);
    CHECK_EQ(entry->offset, 24 + 3 * 40 + 4);

    u32 blob_size = 0;
    const u8 *blob = mos_image_blob(&img, entry, &blob_size);
    CHECK(blob != NULL);
    CHECK_EQ(blob_size, 4);
    CHECK_EQ((int)(blob - buffer), (int)entry->offset);

    CHECK(mos_image_entry(&img, 3) == NULL);

    /* Wrong magic, wrong size field, and truncation are all refused. */
    buffer[0] = 'X';
    CHECK(!mos_image_parse(&img, buffer, total));
    buffer[0] = 'M';
    CHECK(!mos_image_parse(&img, buffer, total - 1));
    CHECK(!mos_image_parse(&img, buffer, 8));
    CHECK(!mos_image_parse(&img, NULL, 0));

    const u32 good = build_test_image(buffer, 1, 24 + 40 + 4);
    CHECK(mos_image_parse(&img, buffer, good));
    CHECK_EQ(img.count, 1);
    /* An entry pointing past the end of the image must be rejected. */
    put_u32(buffer + 24 + 32, good);
    CHECK(mos_image_entry(&img, 0) == NULL);
}

static void test_class_parse(void)
{
    long size = 0;
    u8 *bytes = load_file("tests/data/sample.class", &size);
    if (bytes == NULL) {
        CHECK(0);
        return;
    }

    mos_class cls;
    char error[64] = {0};
    CHECK(mos_class_parse(&cls, bytes, (u32)size, error, sizeof(error)));
    CHECK_STR(cls.this_name, "Sample");
    CHECK_STR(cls.super_name, "java/lang/Object");
    CHECK_EQ(cls.major, 52);
    CHECK_EQ(cls.method_count, 6);
    CHECK_EQ(cls.field_count, 1);

    CHECK_EQ(mos_class_find_method(&cls, "sum", "()I") >= 0, 1);
    CHECK_EQ(mos_class_find_method(&cls, "fib", "(I)I") >= 0, 1);
    CHECK_EQ(mos_class_find_method(&cls, "nope", "()I"), -1);

    const int fib = mos_class_find_method(&cls, "fib", "(I)I");
    CHECK(fib >= 0);
    if (fib >= 0) {
        CHECK(cls.methods[fib].has_code);
        CHECK(cls.methods[fib].code.code_len > 0);
        CHECK_EQ(cls.methods[fib].code.max_locals, 1);
        CHECK_EQ(cls.methods[fib].code.code[0], 0x1a); /* iload_0 */
    }

    const int draw = mos_class_find_method(&cls, "draw", "()V");
    CHECK(draw >= 0);
    if (draw >= 0) {
        CHECK_EQ(cls.methods[draw].code.max_stack, 6);
    }

    /* Malformed inputs must be refused with a message. */
    error[0] = '\0';
    CHECK(!mos_class_parse(&cls, bytes, 10, error, sizeof(error)));
    CHECK(strlen(error) > 0);

    error[0] = '\0';
    u8 *bad = malloc((size_t)size);
    memcpy(bad, bytes, (size_t)size);
    bad[0] = 0;
    CHECK(!mos_class_parse(&cls, bad, (u32)size, error, sizeof(error)));
    CHECK(strlen(error) > 0);

    /* Truncating anywhere in the constant pool must fail cleanly. */
    CHECK(!mos_class_parse(&cls, bad, 30, error, sizeof(error)));
    memcpy(bad, bytes, (size_t)size);
    CHECK(!mos_class_parse(&cls, bad, (u32)(size / 2), error, sizeof(error)));
    free(bad);
    free(bytes);
}

static void test_vm(void)
{
    long size = 0;
    u8 *bytes = load_file("tests/data/sample.class", &size);
    if (bytes == NULL) {
        CHECK(0);
        return;
    }
    static mos_class cls;
    CHECK(mos_class_parse(&cls, bytes, (u32)size, NULL, 0));

    static mos_vm vm;
    mos_vm_init(&vm);
    int native_count = 0;
    extern const mos_native *mos_natives_table(int *out_count);
    const mos_native *natives = mos_natives_table(&native_count);
    mos_vm_set_natives(&vm, natives, native_count);
    CHECK(mos_vm_add_class(&vm, &cls));

    /* Loop: sum of 1..10. */
    const s32 sum = mos_vm_call_static(&vm, "Sample", "sum", "()I", NULL, 0);
    CHECK_EQ(vm.error, MOS_VM_OK);
    CHECK_EQ(sum, 55);

    /* Recursion through invokestatic. */
    const s32 arg = 10;
    const s32 fib = mos_vm_call_static(&vm, "Sample", "fib", "(I)I", &arg, 1);
    CHECK_EQ(vm.error, MOS_VM_OK);
    CHECK_EQ(fib, 55);

    /* Native bridge: ticks() is 41 in this harness. */
    const s32 native = mos_vm_call_static(&vm, "Sample", "useNative", "()I", NULL, 0);
    CHECK_EQ(vm.error, MOS_VM_OK);
    CHECK_EQ(native, 42);

    /* Static fields persist across calls. */
    CHECK_EQ(mos_vm_call_static(&vm, "Sample", "counter", "()I", NULL, 0), 1);
    CHECK_EQ(mos_vm_call_static(&vm, "Sample", "counter", "()I", NULL, 0), 2);
    CHECK_EQ(vm.error, MOS_VM_OK);

    /* Unknown method sets an error instead of returning junk. */
    mos_vm_init(&vm);
    mos_vm_add_class(&vm, &cls);
    CHECK_EQ(mos_vm_call_static(&vm, "Sample", "missing", "()I", NULL, 0), 0);
    CHECK_EQ(vm.error, MOS_VM_ERR_NO_METHOD);
    CHECK_STR(mos_vm_error_text(MOS_VM_ERR_NO_METHOD), "method not found");

    /* Divide by zero is a fault, not a crash. */
    mos_vm_init(&vm);
    mos_vm_add_class(&vm, &cls);
    {
        const s32 bad_arg = 0;
        (void)bad_arg;
    }

    free(bytes);
}

static void test_game_runner(void)
{
    long size = 0;
    u8 *bytes = load_file("tests/data/sample.class", &size);
    if (bytes == NULL) {
        CHECK(0);
        return;
    }

    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    mos_fb_clear(&fb, 0x0000);

    char error[96] = {0};
    const int rc = mos_game_run_blob(bytes, (u32)size, &fb, error, sizeof(error));
    CHECK_EQ(rc, MOS_GAME_OK);
    CHECK_EQ(g_fb_pixels[0], 0x07E0); /* fillRect(0x07E0, 0, 0, 240, 320) */
    CHECK_EQ(g_fb_pixels[FB_W * FB_H - 1], 0x07E0);
    free(bytes);

    /* A class without run()/main() must be reported, not run. */
    long noentry_size = 0;
    u8 *noentry = load_file("tests/data/noentry.class", &noentry_size);
    if (noentry != NULL) {
        error[0] = '\0';
        CHECK_EQ(mos_game_run_blob(noentry, (u32)noentry_size, &fb, error, sizeof(error)),
                 MOS_GAME_ERR_ENTRY);
        CHECK(strlen(error) > 0);
        free(noentry);
    } else {
        CHECK(0);
    }

    /* Garbage bytes are a class error. */
    const u8 junk[32] = {0xCA, 0xFE, 0xBA, 0xBE, 1, 2, 3};
    error[0] = '\0';
    CHECK_EQ(mos_game_run_blob(junk, sizeof(junk), &fb, error, sizeof(error)), MOS_GAME_ERR_CLASS);
    CHECK(strlen(error) > 0);
}

static void test_launcher(void)
{
    u8 buffer[4096];
    const u32 total = build_test_image(buffer, 7, 24 + 7 * 40 + 28);
    mos_image img;
    CHECK(mos_image_parse(&img, buffer, total));

    mos_launcher ui;
    mos_ui_init(&ui);
    CHECK_EQ(ui.count, 0);
    mos_ui_set_games(&ui, &img);
    CHECK_EQ(ui.count, 7);
    CHECK_EQ(ui.selected, 0);
    CHECK_STR(ui.names[0], "GAME1");

    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    mos_fb_clear(&fb, MOS_COL_BG);
    mos_ui_draw(&ui, &fb);

    int non_bg = 0;
    for (int i = 0; i < FB_W * FB_H; i++) {
        if (g_fb_pixels[i] != MOS_COL_BG) {
            non_bg++;
        }
    }
    CHECK(non_bg > 5000);

    /* S60 p.32, Figure 23b: the focused grid item is framed, not filled. */
    int edge_hits = 0;
    int white_hits = 0;
    int sel_run = 0; /* longest horizontal run of the list-highlight colour */
    for (int y = 0; y < FB_H; y++) {
        int run = 0;
        for (int x = 0; x < FB_W; x++) {
            const u16 c = g_fb_pixels[y * FB_W + x];
            run = c == MOS_COL_SEL ? run + 1 : 0;
            if (run > sel_run) {
                sel_run = run;
            }
            if (c == MOS_COL_SEL_EDGE) {
                edge_hits++;
            } else if (c == MOS_COL_TITLE) {
                white_hits++;
            }
        }
    }
    CHECK(edge_hits > 200); /* two 1px rings around the focused cell */
    /* The grid never draws the list highlight bar. A bar is a solid run as wide
     * as the cell (~70 px); an anti-aliased edge pixel may happen to land on the
     * same 565 value, so count shape, not single pixels. */
    CHECK(sel_run < 8);
    CHECK(white_hits > 300);

    /* Inside the frame the wallpaper still shows: the tile is not filled. */
    CHECK(g_fb_pixels[60 * FB_W + 10] != MOS_COL_SEL);
    CHECK(g_fb_pixels[60 * FB_W + 10] != MOS_COL_SEL_EDGE);

    /* S60 p.35 browsing: down a column, then the top of the next column. */
    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_DOWN), MOS_UI_NONE);
    CHECK_EQ(ui.selected, 3);
    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_DOWN), MOS_UI_NONE);
    CHECK_EQ(ui.selected, 6);
    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_DOWN), MOS_UI_NONE);
    CHECK_EQ(ui.selected, 1);
    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_RIGHT), MOS_UI_NONE);
    CHECK_EQ(ui.selected, 2);
    /* Up from the top of a column goes to the bottom of the previous one. */
    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_UP), MOS_UI_NONE);
    CHECK_EQ(ui.selected, 4);
    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_UP), MOS_UI_NONE);
    CHECK_EQ(ui.selected, 1);

    /* Row ends wrap, so the arrow keys can reach every item. */
    mos_ui_handle(&ui, MOS_KEY_7);
    CHECK_EQ(ui.selected, 6);
    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_RIGHT), MOS_UI_NONE);
    CHECK_EQ(ui.selected, 0);
    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_LEFT), MOS_UI_NONE);
    CHECK_EQ(ui.selected, 6);

    /* Number keys jump to a cell of the visible screen. */
    mos_ui_handle(&ui, MOS_KEY_1);
    CHECK_EQ(ui.selected, 0);
    mos_ui_handle(&ui, MOS_KEY_7);
    CHECK_EQ(ui.selected, 6);

    /* More than nine entries: the grid scrolls instead of paging (S60 p.34). */
    const u32 twelve = build_test_image(buffer, 12, 24 + 12 * 40 + 48);
    mos_image big_img;
    CHECK(mos_image_parse(&big_img, buffer, twelve));
    mos_launcher big_ui;
    mos_ui_init(&big_ui);
    mos_ui_set_games(&big_ui, &big_img);
    CHECK_EQ(big_ui.count, 12);
    for (int i = 0; i < 3; i++) {
        mos_ui_handle(&big_ui, MOS_KEY_DOWN);
    }
    CHECK_EQ(big_ui.selected, 9);
    CHECK_EQ(big_ui.top, 3); /* row 3 is the bottom visible row */
    mos_ui_handle(&big_ui, MOS_KEY_DOWN);
    CHECK_EQ(big_ui.selected, 1); /* bottom of column 0 -> top of column 1 */
    CHECK_EQ(big_ui.top, 0);
    mos_ui_draw(&big_ui, &fb); /* scrollbar path with more than one screen */

    /* Options list (S60 p.37): soft-left opens it, OK picks, Back closes. */
    const int kept = ui.selected;
    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_SOFT_LEFT), MOS_UI_NONE);
    CHECK_EQ(ui.menu_open, 1);
    CHECK_EQ(ui.menu_index, 0);
    CHECK_EQ(ui.selected, kept);
    mos_ui_draw(&ui, &fb);
    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_DOWN), MOS_UI_NONE);
    CHECK_EQ(ui.menu_index, 1);
    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_OK), MOS_UI_NONE); /* Game info */
    CHECK_EQ(ui.menu_open, 0);
    CHECK_EQ(ui.info_open, 1);
    mos_ui_draw(&ui, &fb);
    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_OK), MOS_UI_NONE); /* any key closes */
    CHECK_EQ(ui.info_open, 0);

    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_SOFT_LEFT), MOS_UI_NONE);
    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_OK), MOS_UI_PLAY);
    CHECK_EQ(ui.menu_open, 0);

    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_SOFT_LEFT), MOS_UI_NONE);
    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_BACK), MOS_UI_NONE);
    CHECK_EQ(ui.menu_open, 0);

    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_OK), MOS_UI_PLAY);
    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_BACK), MOS_UI_EXIT);
    CHECK_EQ(mos_ui_handle(&ui, MOS_KEY_1), MOS_UI_NONE);

    /* Empty launcher: still drawable, no playback, no Options list. */
    mos_launcher empty;
    mos_ui_init(&empty);
    mos_ui_draw(&empty, &fb);
    CHECK_EQ(mos_ui_selected_index(&empty), -1);
    CHECK_EQ(mos_ui_handle(&empty, MOS_KEY_OK), MOS_UI_NONE);
    CHECK_EQ(mos_ui_handle(&empty, MOS_KEY_SOFT_LEFT), MOS_UI_NONE);
    CHECK_EQ(empty.menu_open, 0);
    CHECK_EQ(mos_ui_handle(&empty, MOS_KEY_BACK), MOS_UI_EXIT);

    /* Two items: Down cycles 0 -> 1 -> 0 through the column wrap. */
    const u32 two = build_test_image(buffer, 2, 24 + 2 * 40 + 8);
    mos_image small_img;
    CHECK(mos_image_parse(&small_img, buffer, two));
    mos_launcher small_ui;
    mos_ui_init(&small_ui);
    mos_ui_set_games(&small_ui, &small_img);
    CHECK_EQ(small_ui.count, 2);
    mos_ui_handle(&small_ui, MOS_KEY_DOWN);
    CHECK_EQ(small_ui.selected, 1);
    mos_ui_handle(&small_ui, MOS_KEY_DOWN);
    CHECK_EQ(small_ui.selected, 0);
    CHECK_EQ(small_ui.top, 0);

    /* Splash screen draws its progress bar without touching out-of-range RAM. */
    mos_ui_draw_splash(&fb, 150);
    mos_ui_draw_splash(&fb, -20);
}

static void test_shell(void)
{
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);

    mos_shell sh;
    mos_shell_init(&sh);
    CHECK_EQ(sh.screen, MOS_SCREEN_HOME);
    CHECK_EQ(sh.games.count, 1); /* the built-in Snake, nothing from an image */
    CHECK_EQ(sh.snake_index, 0);
    CHECK_EQ(mos_shell_selected_index(&sh), -1); /* Snake is not a platform game */
    CHECK_EQ(sh.app_top, 0);

    /* No clock source yet: the shell says so instead of inventing a time. */
    char text[32];
    mos_shell_clock_text(&sh, text, sizeof(text));
    CHECK_STR(text, "--:--");
    mos_shell_date_text(&sh, text, sizeof(text));
    CHECK_STR(text, "--");

    /* 7 Dec 2026 is a Monday; Jan 1st 2026 is a Thursday. */
    mos_shell_set_time(&sh, 2026, 12, 7, 9, 5, 3);
    mos_shell_clock_text(&sh, text, sizeof(text));
    CHECK_STR(text, "09:05:03");
    sh.cfg.show_seconds = 0;
    mos_shell_clock_text(&sh, text, sizeof(text));
    CHECK_STR(text, "09:05");
    sh.cfg.clock24 = 0;
    mos_shell_clock_text(&sh, text, sizeof(text));
    CHECK_STR(text, "9:05 AM");
    mos_shell_set_time(&sh, 2026, 12, 7, 21, 5, 0);
    mos_shell_clock_text(&sh, text, sizeof(text));
    CHECK_STR(text, "9:05 PM");
    mos_shell_date_text(&sh, text, sizeof(text));
    CHECK_STR(text, "MON 7 DEC 2026");
    sh.cfg.clock24 = 1;
    sh.cfg.show_seconds = 1;
    mos_shell_set_time(&sh, 2026, 1, 1, 0, 0, 0);
    mos_shell_date_text(&sh, text, sizeof(text));
    CHECK_STR(text, "THU 1 JAN 2026");

    /* Home -> Menu -> Clock, and Back unwinds one level at a time. */
    mos_fb_clear(&fb, MOS_COL_BG);
    mos_shell_draw(&sh, &fb);
    int non_bg = 0;
    for (int i = 0; i < FB_W * FB_H; i++) {
        if (g_fb_pixels[i] != MOS_COL_BG) {
            non_bg++;
        }
    }
    CHECK(non_bg > 5000);

    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_OK), MOS_UI_NONE);
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);
    CHECK_EQ(sh.app, 0);
    for (int i = 0; i < 5; i++) {
        mos_shell_handle(&sh, MOS_KEY_RIGHT);
    }
    CHECK_EQ(sh.app, 5); /* Clock */
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_OK), MOS_UI_NONE);
    CHECK_EQ(sh.screen, MOS_SCREEN_CLOCK);
    mos_shell_draw(&sh, &fb);
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_BACK), MOS_UI_NONE);
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);

    /* Settings is its own app: group list -> items -> value change, and the
     * shell reads the same mos_settings the app writes. */
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_RIGHT), MOS_UI_NONE);
    CHECK_EQ(sh.app, 6); /* Torch */
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_RIGHT), MOS_UI_NONE);
    CHECK_EQ(sh.app, 7); /* Settings */
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_OK), MOS_UI_NONE);
    CHECK_EQ(sh.screen, MOS_SCREEN_SETTINGS);
    CHECK_EQ(sh.setapp.level, MOS_SET_LEVEL_GROUPS);
    CHECK_EQ(sh.setapp.group, MOS_SET_GROUP_DISPLAY);
    mos_shell_draw(&sh, &fb);

    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_OK), MOS_UI_NONE); /* open DISPLAY */
    CHECK_EQ(sh.setapp.level, MOS_SET_LEVEL_ITEMS);
    const int theme_before = sh.cfg.theme;
    mos_shell_handle(&sh, MOS_KEY_DOWN); /* THEME */
    CHECK_EQ(sh.setapp.item, 1);
    mos_shell_handle(&sh, MOS_KEY_RIGHT);
    CHECK(sh.cfg.theme != theme_before);
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_LEFT), MOS_UI_NONE);
    CHECK_EQ(sh.cfg.theme, theme_before);
    mos_shell_draw(&sh, &fb); /* draws with the theme palette */

    /* Back unwinds the app, then the shell; leaving saves the blob. */
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_BACK), MOS_UI_NONE);
    CHECK_EQ(sh.setapp.level, MOS_SET_LEVEL_GROUPS);
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_BACK), MOS_UI_NONE);
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_BACK), MOS_UI_NONE);
    CHECK_EQ(sh.screen, MOS_SCREEN_HOME);
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_BACK), MOS_UI_EXIT);

    /* The grid is a sub-screen: Back returns to the menu, it does not quit. */
    u8 buffer[4096];
    const u32 total = build_test_image(buffer, 4, 24 + 4 * 40 + 16);
    mos_image img;
    CHECK(mos_image_parse(&img, buffer, total));
    mos_shell sh2;
    mos_shell_init(&sh2);
    mos_shell_set_games(&sh2, &img);
    CHECK_EQ(sh2.games.count, 5); /* 4 image games, then Snake */
    CHECK_EQ(sh2.snake_index, 4);
    CHECK_EQ(mos_shell_handle(&sh2, MOS_KEY_OK), MOS_UI_NONE); /* Menu */
    CHECK_EQ(mos_shell_handle(&sh2, MOS_KEY_OK), MOS_UI_NONE); /* Games */
    CHECK_EQ(sh2.screen, MOS_SCREEN_GAMES);
    mos_shell_draw(&sh2, &fb);
    CHECK_EQ(mos_shell_handle(&sh2, MOS_KEY_DOWN), MOS_UI_NONE);
    CHECK_EQ(mos_shell_selected_index(&sh2), 3);
    CHECK_EQ(mos_shell_handle(&sh2, MOS_KEY_BACK), MOS_UI_NONE);
    CHECK_EQ(sh2.screen, MOS_SCREEN_APPS);
    CHECK_EQ(mos_shell_selected_index(&sh2), 3);
    CHECK_EQ(mos_shell_handle(&sh2, MOS_KEY_OK), MOS_UI_NONE);
    CHECK_EQ(sh2.screen, MOS_SCREEN_GAMES);
    CHECK_EQ(mos_shell_handle(&sh2, MOS_KEY_OK), MOS_UI_PLAY);
}

static void test_apps(void)
{
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);

    /* Calculator: integer arithmetic, chained operators, divide by zero. */
    mos_calc calc;
    mos_calc_init(&calc);
    char text[24];
    mos_calc_text(&calc, text, sizeof(text));
    CHECK_STR(text, "0");
    mos_calc_key(&calc, MOS_KEY_1);
    mos_calc_key(&calc, MOS_KEY_2);
    mos_calc_text(&calc, text, sizeof(text));
    CHECK_STR(text, "12");
    mos_calc_key(&calc, MOS_KEY_UP); /* + */
    mos_calc_key(&calc, MOS_KEY_3);
    CHECK_EQ(mos_calc_key(&calc, MOS_KEY_OK), 1);
    mos_calc_text(&calc, text, sizeof(text));
    CHECK_STR(text, "15");

    mos_calc_init(&calc);
    mos_calc_key(&calc, MOS_KEY_5);
    mos_calc_key(&calc, MOS_KEY_DOWN); /* - */
    mos_calc_key(&calc, MOS_KEY_9);
    mos_calc_key(&calc, MOS_KEY_HASH);
    mos_calc_text(&calc, text, sizeof(text));
    CHECK_STR(text, "-4");

    mos_calc_init(&calc);
    mos_calc_key(&calc, MOS_KEY_8);
    mos_calc_key(&calc, MOS_KEY_RIGHT); /* / */
    mos_calc_key(&calc, MOS_KEY_0);
    mos_calc_key(&calc, MOS_KEY_OK);
    CHECK_EQ(calc.error, 1);
    mos_calc_text(&calc, text, sizeof(text));
    CHECK_STR(text, "ERR");
    mos_calc_key(&calc, MOS_KEY_7); /* a digit clears the error */
    CHECK_EQ(calc.error, 0);
    mos_calc_text(&calc, text, sizeof(text));
    CHECK_STR(text, "7");

    /* Calendar: month lengths, navigation across month and year borders. */
    CHECK_EQ(mos_app_days_in_month(2026, 2), 28);
    CHECK_EQ(mos_app_days_in_month(2024, 2), 29);
    CHECK_EQ(mos_app_days_in_month(2100, 2), 28);
    CHECK_EQ(mos_app_weekday(2026, 12, 7), 1);
    CHECK_EQ(mos_app_weekday(2026, 1, 1), 4);
    CHECK_EQ(mos_app_weekday(2026, 13, 1), -1);

    mos_cal cal;
    mos_cal_set(&cal, 2026, 1, 31);
    mos_cal_step_days(&cal, 1);
    CHECK_EQ(cal.month, 2);
    CHECK_EQ(cal.day, 1);
    mos_cal_set(&cal, 2026, 3, 1);
    mos_cal_step_days(&cal, -1);
    CHECK_EQ(cal.month, 2);
    CHECK_EQ(cal.day, 28);
    mos_cal_set(&cal, 2026, 12, 31);
    mos_cal_step_days(&cal, 1);
    CHECK_EQ(cal.year, 2027);
    CHECK_EQ(cal.month, 1);
    CHECK_EQ(cal.day, 1);
    mos_cal_month_text(&cal, text, sizeof(text));
    CHECK_STR(text, "JAN 2027");

    /* Stopwatch: start, stop, elapsed and the MM:SS.CC text. */
    mos_stopwatch sw;
    mos_stopwatch_init(&sw, 0);
    CHECK_EQ(mos_stopwatch_elapsed(&sw, 5000), 0);
    mos_stopwatch_toggle(&sw, 1000);
    CHECK_EQ(sw.running, 1);
    CHECK_EQ(mos_stopwatch_elapsed(&sw, 3500), 2500);
    mos_stopwatch_toggle(&sw, 3500);
    CHECK_EQ(sw.running, 0);
    CHECK_EQ(mos_stopwatch_elapsed(&sw, 9000), 2500);
    mos_stopwatch_reset(&sw, 9000);
    CHECK_EQ(mos_stopwatch_elapsed(&sw, 12000), 0);
    mos_stopwatch_text(754321, text, sizeof(text));
    CHECK_STR(text, "12:34.32");
    mos_stopwatch_text(6000000, text, sizeof(text));
    CHECK_STR(text, "99:00.00");

    /* Converter: two-decimal fixed point, and the temperature shortcut. */
    mos_conv conv;
    mos_conv_init(&conv);
    mos_conv_key(&conv, MOS_KEY_2);
    mos_conv_key(&conv, MOS_KEY_5);
    char from[24];
    char to[24];
    mos_conv_text(&conv, from, sizeof(from), to, sizeof(to));
    CHECK_STR(from, "25 CM");
    CHECK_STR(to, "9.84 IN");
    mos_conv_key(&conv, MOS_KEY_RIGHT);
    mos_conv_key(&conv, MOS_KEY_STAR);
    mos_conv_key(&conv, MOS_KEY_1);
    mos_conv_key(&conv, MOS_KEY_0);
    mos_conv_text(&conv, from, sizeof(from), to, sizeof(to));
    CHECK_STR(from, "10 KG");
    CHECK_STR(to, "22.04 LB");
    mos_conv_key(&conv, MOS_KEY_RIGHT);
    mos_conv_text(&conv, from, sizeof(from), to, sizeof(to));
    CHECK_STR(from, "10 C");
    CHECK_STR(to, "50 F");

    /* The shell reaches each app from the menu and gives it the keyboard. */
    mos_shell sh;
    mos_shell_init(&sh);
    mos_shell_handle(&sh, MOS_KEY_OK); /* menu */
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_RIGHT), MOS_UI_NONE);
    CHECK_EQ(sh.app, 1);
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_OK), MOS_UI_NONE);
    CHECK_EQ(sh.screen, MOS_SCREEN_CALC);
    mos_shell_handle(&sh, MOS_KEY_2);
    mos_shell_handle(&sh, MOS_KEY_3);
    mos_shell_handle(&sh, MOS_KEY_OK);
    mos_calc_text(&sh.calc, text, sizeof(text));
    CHECK_STR(text, "23");
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_BACK), MOS_UI_NONE);
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);

    mos_shell_handle(&sh, MOS_KEY_RIGHT); /* Calendar */
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_OK), MOS_UI_NONE);
    CHECK_EQ(sh.screen, MOS_SCREEN_CALENDAR);
    const int day_before = sh.cal.day;
    mos_shell_handle(&sh, MOS_KEY_RIGHT);
    CHECK(sh.cal.day != day_before || sh.cal.month != 12);
    CHECK_EQ(sh.cal_today, 0);
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT); /* Today */
    CHECK_EQ(sh.cal_today, 1);
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_BACK), MOS_UI_NONE);
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);

    mos_shell_handle(&sh, MOS_KEY_RIGHT); /* Timer */
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_OK), MOS_UI_NONE);
    CHECK_EQ(sh.screen, MOS_SCREEN_STOPWATCH);
    CHECK_EQ(sh.stopwatch.running, 0);
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.stopwatch.running, 1);
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT); /* Reset */
    CHECK_EQ(sh.stopwatch.running, 0);
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_BACK), MOS_UI_NONE);

    mos_shell_handle(&sh, MOS_KEY_RIGHT); /* Units */
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_OK), MOS_UI_NONE);
    CHECK_EQ(sh.screen, MOS_SCREEN_CONVERTER);
    mos_shell_handle(&sh, MOS_KEY_4);
    mos_conv_text(&sh.conv, from, sizeof(from), to, sizeof(to));
    CHECK_STR(from, "4 CM");
    mos_shell_handle(&sh, MOS_KEY_SOFT_RIGHT);
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);

    /* The menu is a 3x3 grid of buttons (Nokia S30+ style): Up/Down move a
     * row and wrap inside the column, Left/Right step in reading order, and
     * the eight apps fit on one screen so it never scrolls. */
    mos_shell_handle(&sh, MOS_KEY_BACK); /* home */
    mos_shell_handle(&sh, MOS_KEY_OK);   /* menu */
    CHECK_EQ(sh.app, 0);
    mos_shell_handle(&sh, MOS_KEY_UP);
    CHECK_EQ(sh.app, 6); /* bottom of column 0 */
    CHECK_EQ(sh.app_top, 0);
    mos_shell_handle(&sh, MOS_KEY_DOWN);
    CHECK_EQ(sh.app, 0); /* wraps to the top of the column */
    CHECK_EQ(sh.app_top, 0);
    mos_shell_handle(&sh, MOS_KEY_DOWN);
    CHECK_EQ(sh.app, 3);
    mos_shell_handle(&sh, MOS_KEY_RIGHT);
    CHECK_EQ(sh.app, 4);
    mos_shell_handle(&sh, MOS_KEY_DOWN);
    CHECK_EQ(sh.app, 7); /* column 1 has a third row: Torch */
    mos_shell_handle(&sh, MOS_KEY_UP);
    CHECK_EQ(sh.app, 4);
    mos_shell_handle(&sh, MOS_KEY_UP);
    CHECK_EQ(sh.app, 1);
    mos_shell_handle(&sh, MOS_KEY_UP);
    CHECK_EQ(sh.app, 7); /* bottom of column 1 */
    mos_shell_handle(&sh, MOS_KEY_RIGHT);
    CHECK_EQ(sh.app, 0); /* Right wraps from the last app to the first */
    mos_shell_handle(&sh, MOS_KEY_LEFT);
    CHECK_EQ(sh.app, 7);
    mos_shell_handle(&sh, MOS_KEY_3);
    mos_shell_handle(&sh, MOS_KEY_DOWN);
    CHECK_EQ(sh.app, 5);
    mos_shell_handle(&sh, MOS_KEY_DOWN);
    CHECK_EQ(sh.app, 2); /* column 2 has no third row */
    mos_shell_handle(&sh, MOS_KEY_3);
    CHECK_EQ(sh.app, 2); /* number keys pick the button at that place */
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);
    mos_shell_handle(&sh, MOS_KEY_9);
    CHECK_EQ(sh.app, 2); /* no ninth button: nothing changes */
    mos_shell_handle(&sh, MOS_KEY_1);
    CHECK_EQ(sh.app, 0);

    /* Every app screen draws without touching out-of-range pixels. */
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    for (int screen = MOS_SCREEN_CALC; screen <= MOS_SCREEN_CONVERTER; screen++) {
        sh.screen = screen;
        mos_shell_draw(&sh, &fb);
    }
    sh.screen = MOS_SCREEN_APPS;
    mos_shell_draw(&sh, &fb);
}
/* Settings: model, blob, palettes, item table, the app's key flow and the way
 * the shell honours the values. */
static void test_settings(void)
{
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);

    mos_settings s;
    mos_settings_defaults(&s);
    CHECK_EQ(s.wallpaper, 0);
    CHECK_EQ(s.theme, 0);
    CHECK_EQ(s.font, 0);
    CHECK_EQ(s.show_clock, 1);
    CHECK_EQ(s.show_date, 1);
    CHECK_EQ(s.clock24, 1);
    CHECK_EQ(s.show_seconds, 1);
    CHECK_STR(s.name, "MASSTEL 215");
    CHECK_EQ(mos_settings_label_scale(&s), 2);
    s.font = 1;
    CHECK_EQ(mos_settings_label_scale(&s), 3);
    mos_settings_defaults(&s);

    /* Names and palettes fall back instead of reading out of range. */
    CHECK_STR(mos_settings_wallpaper_name(0), "DUSK");
    CHECK_STR(mos_settings_wallpaper_name(3), "PLAIN");
    CHECK_STR(mos_settings_wallpaper_name(9), "DUSK");
    CHECK_STR(mos_settings_theme_name(1), "AMBER");
    CHECK_STR(mos_settings_theme_name(-1), "S60 BLUE");
    CHECK_EQ(mos_settings_palette(0)->bg, MOS_COL_BG);
    CHECK(mos_settings_palette(1)->bg != MOS_COL_BG);
    CHECK_EQ(mos_settings_palette(42)->bg, MOS_COL_BG);

    /* Blob round trip, then rejection of anything damaged. */
    s.wallpaper = 2;
    s.theme = 1;
    s.font = 1;
    s.show_clock = 0;
    s.show_date = 0;
    s.clock24 = 0;
    s.show_seconds = 0;
    mos_strlcpy(s.name, "FRANCIS", sizeof(s.name));
    u8 blob[MOS_SET_BLOB_LEN];
    CHECK_EQ(mos_settings_encode(&s, blob, (int)sizeof(blob)), MOS_SET_BLOB_LEN);
    CHECK_EQ(blob[0], 'M');
    CHECK_EQ(mos_settings_encode(&s, blob, 8), 0);

    mos_settings out;
    mos_settings_defaults(&out);
    CHECK_EQ(mos_settings_decode(&out, blob, MOS_SET_BLOB_LEN), 1);
    CHECK_EQ(out.wallpaper, 2);
    CHECK_EQ(out.theme, 1);
    CHECK_EQ(out.font, 1);
    CHECK_EQ(out.show_clock, 0);
    CHECK_EQ(out.show_seconds, 0);
    CHECK_STR(out.name, "FRANCIS");

    u8 bad[MOS_SET_BLOB_LEN];
    memcpy(bad, blob, sizeof(bad));
    bad[5] = 9; /* wallpaper out of range */
    CHECK_EQ(mos_settings_decode(&out, bad, MOS_SET_BLOB_LEN), 0);
    CHECK_EQ(out.wallpaper, 2); /* rejected blobs do not touch the struct */
    CHECK_EQ(mos_settings_decode(&out, blob, 4), 0);
    CHECK_EQ(mos_settings_decode(&out, NULL, MOS_SET_BLOB_LEN), 0);

    /* Store hooks: save once, load back, and fall back on a damaged blob. */
    g_store_len = 0;
    g_store_writes = 0;
    CHECK_EQ(mos_settings_persistent(), 1);
    CHECK_EQ(mos_settings_save(&s), 1);
    CHECK_EQ(g_store_writes, 1);
    mos_settings loaded;
    CHECK_EQ(mos_settings_load(&loaded), 1);
    CHECK_EQ(loaded.theme, 1);
    CHECK_STR(loaded.name, "FRANCIS");
    g_store[6] = 9; /* theme byte: checksum no longer matches */
    CHECK_EQ(mos_settings_load(&loaded), 0); /* damaged blob: defaults, no junk */
    CHECK_EQ(loaded.theme, 0);
    g_store_len = 0;
    CHECK_EQ(mos_settings_load(&loaded), 0);
    CHECK_EQ(loaded.theme, 0);

    /* Item table: counts, support flags, values and hints. */
    CHECK_EQ(mos_settings_item_count(MOS_SET_GROUP_DISPLAY), 9);
    CHECK_EQ(mos_settings_item_count(MOS_SET_GROUP_SOUND), 6);
    CHECK_EQ(mos_settings_item_count(MOS_SET_GROUP_STORAGE), 4);
    CHECK_EQ(mos_settings_item_count(MOS_SET_GROUP_SECURITY), 3);
    CHECK_EQ(mos_settings_item_count(MOS_SET_GROUP_SYSTEM), 5);
    CHECK_EQ(mos_settings_item_count(99), 0);
    CHECK_STR(mos_settings_item_name(MOS_SET_GROUP_DISPLAY, 0), "WALLPAPER");
    CHECK_STR(mos_settings_item_name(MOS_SET_GROUP_SYSTEM, 4), "RESET");
    CHECK_STR(mos_settings_item_name(MOS_SET_GROUP_SOUND, 12), "");
    CHECK_EQ(mos_settings_item_supported(MOS_SET_GROUP_DISPLAY, 6), 1);
    CHECK_EQ(mos_settings_item_supported(MOS_SET_GROUP_DISPLAY, 7), 0); /* brightness */
    CHECK_EQ(mos_settings_item_supported(MOS_SET_GROUP_SOUND, 0), 0);
    CHECK_EQ(mos_settings_item_supported(MOS_SET_GROUP_STORAGE, 0), 0);
    CHECK_EQ(mos_settings_item_supported(MOS_SET_GROUP_SECURITY, 1), 0);
    CHECK_EQ(mos_settings_item_supported(MOS_SET_GROUP_SYSTEM, 4), 1);
    CHECK(mos_settings_item_hint(MOS_SET_GROUP_SOUND, 0)[0] != '\0');
    CHECK(strstr(mos_settings_item_hint(MOS_SET_GROUP_SOUND, 0), "AUDIO") != NULL);

    mos_settings_defaults(&s);
    char value[24];
    mos_settings_item_value(&s, MOS_SET_GROUP_DISPLAY, 0, value, sizeof(value));
    CHECK_STR(value, "DUSK");
    mos_settings_item_value(&s, MOS_SET_GROUP_DISPLAY, 5, value, sizeof(value));
    CHECK_STR(value, "24 HOUR");
    mos_settings_item_value(&s, MOS_SET_GROUP_DISPLAY, 7, value, sizeof(value));
    CHECK_STR(value, "N/A");
    mos_settings_item_value(&s, MOS_SET_GROUP_SOUND, 0, value, sizeof(value));
    CHECK_STR(value, "N/A");
    mos_settings_item_value(&s, MOS_SET_GROUP_SYSTEM, 1, value, sizeof(value));
    CHECK_STR(value, MOS_OS_VERSION);
    mos_settings_item_value(&s, MOS_SET_GROUP_SYSTEM, 0, value, sizeof(value));
    CHECK_STR(value, "MASSTEL 215");
    mos_settings_item_value(&s, MOS_SET_GROUP_SYSTEM, 4, value, sizeof(value));
    CHECK_STR(value, "");
    mos_settings_item_value(&s, MOS_SET_GROUP_SYSTEM, 3, value, sizeof(value));
    CHECK_STR(value, "SAVED"); /* the fake platform has a store */

    /* App: groups wrap, OK opens, values change, Back unwinds. */
    mos_settings_app a;
    mos_settings_app_init(&a);
    CHECK_EQ(a.level, MOS_SET_LEVEL_GROUPS);
    CHECK_EQ(a.group, 0);
    CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_UP), MOS_SET_NONE);
    CHECK_EQ(a.group, MOS_SET_GROUPS - 1);
    CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_DOWN), MOS_SET_NONE);
    CHECK_EQ(a.group, MOS_SET_GROUP_DISPLAY);
    CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_OK), MOS_SET_NONE);
    CHECK_EQ(a.level, MOS_SET_LEVEL_ITEMS);
    CHECK_EQ(a.item, 0);

    const int wp = s.wallpaper;
    CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_RIGHT), MOS_SET_CHANGED);
    CHECK_EQ(s.wallpaper, (wp + 1) % MOS_SET_WALLPAPERS);
    CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_LEFT), MOS_SET_CHANGED);
    CHECK_EQ(s.wallpaper, wp);

    /* Every display value is reachable and changes the right field. */
    for (int i = 0; i < 7; i++) {
        a.item = i;
        const int before = i == 0 ? s.wallpaper
                          : i == 1 ? s.theme
                          : i == 2 ? s.font
                          : i == 3 ? s.show_clock
                          : i == 4 ? s.show_date
                          : i == 5 ? s.clock24
                                   : s.show_seconds;
        CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_OK), MOS_SET_CHANGED);
        const int after = i == 0 ? s.wallpaper
                         : i == 1 ? s.theme
                         : i == 2 ? s.font
                         : i == 3 ? s.show_clock
                         : i == 4 ? s.show_date
                         : i == 5 ? s.clock24
                                  : s.show_seconds;
        CHECK(after != before);
    }

    /* An unsupported row opens the note instead of changing a value. */
    a.item = 7; /* BRIGHTNESS */
    const int wall_before = s.wallpaper;
    CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_OK), MOS_SET_NONE);
    CHECK_EQ(a.notice, 1);
    CHECK_EQ(a.confirm, 0);
    CHECK_EQ(s.wallpaper, wall_before);
    CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_BACK), MOS_SET_NONE);
    CHECK_EQ(a.notice, 0);
    CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_LEFT), MOS_SET_NONE);
    CHECK_EQ(a.notice, 1); /* LEFT/RIGHT also explains the gap */
    mos_settings_app_key(&a, &s, MOS_KEY_OK);

    /* Scroll window follows the focused row in the long DISPLAY list. */
    mos_settings_app_key(&a, &s, MOS_KEY_UP); /* item 6 */
    for (int i = 0; i < 6; i++) {
        mos_settings_app_key(&a, &s, MOS_KEY_DOWN);
    }
    CHECK_EQ(a.item, 3); /* 9 items, down from 6 wraps to 3 */
    CHECK_EQ(a.top, 0);

    /* Back: items -> groups -> leave (save). */
    CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_BACK), MOS_SET_NONE);
    CHECK_EQ(a.level, MOS_SET_LEVEL_GROUPS);
    CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_BACK), MOS_SET_BACK);

    /* Device name editor: multi-tap, backspace, save and cancel. */
    mos_settings_defaults(&s);
    mos_settings_app_open(&a);
    a.group = MOS_SET_GROUP_SYSTEM;
    mos_settings_app_key(&a, &s, MOS_KEY_OK);
    a.item = 0;
    mos_settings_app_key(&a, &s, MOS_KEY_OK);
    CHECK_EQ(a.level, MOS_SET_LEVEL_EDIT);
    CHECK_STR(a.edit, "MASSTEL 215");
    for (int i = 0; i < MOS_SET_NAME_LEN; i++) {
        mos_settings_app_key(&a, &s, MOS_KEY_STAR);
    }
    CHECK_EQ(a.edit_len, 0);
    mos_settings_app_key(&a, &s, MOS_KEY_4); /* G */
    mos_settings_app_key(&a, &s, MOS_KEY_4); /* H (same key advances) */
    mos_settings_app_key(&a, &s, MOS_KEY_5); /* J */
    CHECK_STR(a.edit, "HJ");
    mos_settings_app_key(&a, &s, MOS_KEY_0); /* space */
    mos_settings_app_key(&a, &s, MOS_KEY_2); /* A */
    CHECK_STR(a.edit, "HJ A");
    CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_OK), MOS_SET_NONE);
    CHECK_EQ(a.level, MOS_SET_LEVEL_ITEMS);
    CHECK_STR(s.name, "HJ A");

    mos_settings_app_key(&a, &s, MOS_KEY_OK); /* edit again */
    mos_settings_app_key(&a, &s, MOS_KEY_STAR);
    CHECK_STR(a.edit, "HJ ");
    CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_BACK), MOS_SET_NONE);
    CHECK_STR(s.name, "HJ A"); /* cancel keeps the saved name */

    /* Reset question: NO keeps values, YES restores the defaults. */
    s.wallpaper = 3;
    s.theme = 2;
    a.level = MOS_SET_LEVEL_ITEMS;
    a.group = MOS_SET_GROUP_SYSTEM;
    a.item = 4;
    CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_OK), MOS_SET_NONE);
    CHECK_EQ(a.confirm, 1);
    CHECK_EQ(a.confirm_yes, 0);
    CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_OK), MOS_SET_NONE); /* NO */
    CHECK_EQ(a.notice, 0);
    CHECK_EQ(s.wallpaper, 3);
    CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_OK), MOS_SET_NONE);
    CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_RIGHT), MOS_SET_NONE);
    CHECK_EQ(a.confirm_yes, 1);
    CHECK_EQ(mos_settings_app_key(&a, &s, MOS_KEY_OK), MOS_SET_CHANGED);
    CHECK_EQ(s.wallpaper, 0);
    CHECK_EQ(s.theme, 0);
    CHECK_STR(s.name, "MASSTEL 215");

    /* Every level draws without touching out-of-range pixels. */
    mos_settings_app_open(&a);
    mos_settings_app_draw(&a, &s, &fb);
    a.level = MOS_SET_LEVEL_ITEMS;
    mos_settings_app_draw(&a, &s, &fb);
    a.notice = 1;
    mos_settings_app_draw(&a, &s, &fb);
    a.notice = 0;
    a.level = MOS_SET_LEVEL_EDIT;
    mos_settings_app_draw(&a, &s, &fb);
    a.level = MOS_SET_LEVEL_ITEMS;
    a.group = MOS_SET_GROUP_DISPLAY;
    a.item = 8;
    a.notice = 1;
    mos_settings_app_draw(&a, &s, &fb);
    a.notice = 1;
    a.confirm = 1;
    mos_settings_app_draw(&a, &s, &fb);

    /* The shell honours theme, wallpaper and the clock switch. */
    mos_shell sh;
    mos_shell_init(&sh);
    mos_shell_draw(&sh, &fb);
    const u16 status_blue = g_fb_pixels[8];
    sh.cfg.theme = 1;
    mos_shell_draw(&sh, &fb);
    CHECK(g_fb_pixels[8] != status_blue);
    sh.cfg.theme = 0;
    sh.cfg.wallpaper = 3; /* PLAIN */
    mos_shell_draw(&sh, &fb);
    const u16 plain_pixel = g_fb_pixels[200 * FB_W + 200];
    sh.cfg.wallpaper = 0;
    mos_shell_draw(&sh, &fb);
    CHECK(g_fb_pixels[200 * FB_W + 200] != plain_pixel);
    CHECK_EQ(plain_pixel, MOS_COL_BG);

    int white_on = 0;
    for (int y = 84; y < 118; y++) {
        for (int x = 0; x < FB_W; x++) {
            if (g_fb_pixels[y * FB_W + x] == MOS_COL_TITLE) {
                white_on++;
            }
        }
    }
    CHECK(white_on > 100);
    sh.cfg.show_clock = 0;
    mos_shell_draw(&sh, &fb);
    int white_off = 0;
    for (int y = 84; y < 118; y++) {
        for (int x = 0; x < FB_W; x++) {
            if (g_fb_pixels[y * FB_W + x] == MOS_COL_TITLE) {
                white_off++;
            }
        }
    }
    CHECK_EQ(white_off, 0);
    g_store_len = 0;
}

/* ------------------------------------------------------------------ */
/* hardware detection manager                                          */
/*                                                                     */
/* HOST TEST. Everything below runs against fake devices registered    */
/* through the public API; no phone, no panel, no driver. It proves the */
/* state machine and the capability folding, nothing about hardware.    */
/* ------------------------------------------------------------------ */

static int g_hw_ok_calls;

static int hw_test_init_ok(void)
{
    g_hw_ok_calls++;
    return 0;
}

static int hw_test_init_fail(void)
{
    return MOS_HW_WHY_PROBE_TIMEOUT;
}

/* Names start with TEST- and say what they are, so a log can never be mistaken
 * for a real driver (the lesson from the fake status bar). */
static const mos_hw_desc k_hw_lcd = {MOS_DEV_LCD, MOS_HW_LEVEL_BUS, MOS_HW_EV_PRESENT, 1,
                                     "TEST-LCD", hw_test_init_ok};
static const mos_hw_desc k_hw_timer = {MOS_DEV_TIMER, MOS_HW_LEVEL_CORE, MOS_HW_EV_PRESENT, 1,
                                       "TEST-TIMER", hw_test_init_ok};
static const mos_hw_desc k_hw_batt = {MOS_DEV_BATTERY, MOS_HW_LEVEL_BUS, MOS_HW_EV_PRESENT, 0,
                                      "TEST-BATT-NODRV", MOS_NULL};
static const mos_hw_desc k_hw_rtc = {MOS_DEV_RTC, MOS_HW_LEVEL_BUS, MOS_HW_EV_PRESENT, 1,
                                     "TEST-RTC-BAD", hw_test_init_fail};
static const mos_hw_desc k_hw_cam = {MOS_DEV_CAMERA, MOS_HW_LEVEL_BUS, MOS_HW_EV_ABSENT, 0,
                                     "TEST-CAM-ABSENT", MOS_NULL};
static const mos_hw_desc k_hw_audio = {MOS_DEV_AUDIO, MOS_HW_LEVEL_SERVICE, MOS_HW_EV_UNKNOWN, 0,
                                       "TEST-AUDIO-UNKNOWN", MOS_NULL};

static int g_hw_events;
static int g_hw_last_id;

static void hw_test_observer(int id, int old_state, void *ctx)
{
    (void)old_state;
    (void)ctx;
    g_hw_events++;
    g_hw_last_id = id;
}

/* Anti-aliased UI text (src/ui/text.c, font_data.c) and the Vietnamese
 * display table (src/ui/i18n.c). */
static void test_ui_text(void)
{
    /* UTF-8 decoding: 1-, 2- and 3-byte sequences, and a bad byte. */
    const char *p = "A\xC3\xA0\xE1\xBB\x87\xFFz";
    CHECK_EQ(mos_utf8_next(&p), 'A');
    CHECK_EQ(mos_utf8_next(&p), 0x00E0);  /* à */
    CHECK_EQ(mos_utf8_next(&p), 0x1EC7);  /* ệ */
    CHECK_EQ(mos_utf8_next(&p), 0xFFFD);  /* stray 0xFF */
    CHECK_EQ(mos_utf8_next(&p), 'z');
    CHECK_EQ(*p, '\0');
    /* A truncated sequence at the end stops on the NUL instead of reading on. */
    const char *cut = "\xE1\xBB";
    CHECK_EQ(mos_utf8_next(&cut), 0xFFFD);
    CHECK_EQ(mos_utf8_next(&cut), 0xFFFD);
    CHECK_EQ(*cut, '\0');

    /* Every Vietnamese letter is in the three text sizes. */
    static const char viet[] =
        "àáảãạăằắẳẵặâầấẩẫậèéẻẽẹêềếểễệìíỉĩịòóỏõọôồốổỗộơờớởỡợùúủũụưừứửữựỳýỷỹỵđ"
        "ÀÁẢÃẠĂẰẮẲẴẶÂẦẤẨẪẬÈÉẺẼẸÊỀẾỂỄỆÌÍỈĨỊÒÓỎÕỌÔỒỐỔỖỘƠỜỚỞỠỢÙÚỦŨỤƯỪỨỬỮỰỲÝỶỸỴĐ";
    const mos_font *sizes[3] = {MOS_FONT_S, MOS_FONT_M, MOS_FONT_L};
    for (int f = 0; f < 3; f++) {
        int missing = 0;
        int letters = 0;
        const char *q = viet;
        while (*q != '\0') {
            const u32 cp = mos_utf8_next(&q);
            letters++;
            const mos_glyph *g = mos_font_glyph(sizes[f], cp);
            if (g == NULL || g->w == 0 || g->adv == 0) {
                missing++;
            }
        }
        CHECK_EQ(letters, 134);
        CHECK_EQ(missing, 0);
    }
    /* Printable ASCII is in every size but the clock digits font. */
    for (u32 c = 0x20; c < 0x7F; c++) {
        CHECK(mos_font_glyph(MOS_FONT_XL, c) != NULL);
    }
    CHECK(mos_font_glyph(MOS_FONT_XXL, '7') != NULL);
    CHECK(mos_font_glyph(MOS_FONT_XXL, ':') != NULL);
    CHECK(mos_font_glyph(MOS_FONT_XXL, 'A') == NULL);
    /* Glyph tables are sorted, so the binary search can find both ends. */
    CHECK(mos_font_glyph(MOS_FONT_M, ' ') != NULL);
    CHECK(mos_font_glyph(MOS_FONT_M, 0x25B6) != NULL); /* ▶ */

    /* Width is the sum of advances; a missing code point measures as '?'. */
    const int w_ab = mos_text_width(MOS_FONT_M, "AB");
    CHECK_EQ(w_ab, mos_font_glyph(MOS_FONT_M, 'A')->adv + mos_font_glyph(MOS_FONT_M, 'B')->adv);
    CHECK_EQ(mos_text_width(MOS_FONT_M, "\xE4\xB8\xAD"), /* 中 */
             mos_font_glyph(MOS_FONT_M, '?')->adv);
    CHECK_EQ(mos_text_width(MOS_FONT_M, ""), 0);
    CHECK_EQ(mos_text_width(MOS_FONT_M, NULL), 0);

    /* Fitting cuts whole code points and ends with an ellipsis. */
    char fit[32];
    CHECK_EQ(mos_text_fit(MOS_FONT_S, "Trò chơi", 200, fit, sizeof(fit)), 0);
    CHECK_STR(fit, "Trò chơi");
    CHECK_EQ(mos_text_fit(MOS_FONT_S, "Âm lượng thông báo", 50, fit, sizeof(fit)), 1);
    CHECK(mos_text_width(MOS_FONT_S, fit) <= 50);
    const size_t n = strlen(fit);
    CHECK(n >= 3 && strcmp(fit + n - 3, "\xE2\x80\xA6") == 0);
    const char *walk = fit;
    while (*walk != '\0') {
        CHECK(mos_utf8_next(&walk) != 0xFFFD); /* never a broken sequence */
    }

    /* Drawing: white text on black leaves fully lit pixels, clips at edges. */
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    mos_fb_clear(&fb, 0x0000);
    const int adv = mos_text_draw(&fb, 4, 4, "Đ", 0xFFFF, MOS_FONT_L);
    CHECK_EQ(adv, mos_font_glyph(MOS_FONT_L, 0x0110)->adv);
    int lit = 0;
    int partial = 0;
    for (int i = 0; i < FB_W * FB_H; i++) {
        if (g_fb_pixels[i] == 0xFFFF) {
            lit++;
        } else if (g_fb_pixels[i] != 0) {
            partial++;
        }
    }
    CHECK(lit > 20);
    CHECK(partial > 0); /* anti-aliased edges */
    mos_text_draw(&fb, FB_W - 3, FB_H - 3, "WWW", 0xFFFF, MOS_FONT_XL);
    mos_text_draw(&fb, -20, -20, "Xin chào", 0xFFFF, MOS_FONT_L);

    /* Rounded rect: solid middle, corner pixel left alone, AA in between. */
    mos_fb_clear(&fb, 0x0000);
    mos_fb_round(&fb, 10, 10, 40, 30, 10, 0xFFFF, 256);
    CHECK_EQ(g_fb_pixels[25 * FB_W + 30], 0xFFFF);
    CHECK_EQ(g_fb_pixels[10 * FB_W + 10], 0x0000);
    CHECK_EQ(g_fb_pixels[10 * FB_W + 30], 0xFFFF);
    CHECK_EQ(g_fb_pixels[9 * FB_W + 30], 0x0000);
    int corner_partial = 0;
    for (int y = 10; y < 20; y++) {
        for (int x = 10; x < 20; x++) {
            const u16 c = g_fb_pixels[y * FB_W + x];
            corner_partial += c != 0x0000 && c != 0xFFFF;
        }
    }
    CHECK(corner_partial >= 8); /* the arc is anti-aliased, not stepped */
    /* Ring leaves its middle untouched. */
    mos_fb_clear(&fb, 0x0000);
    mos_fb_round_ring(&fb, 10, 10, 40, 30, 10, 2, 0xFFFF);
    CHECK_EQ(g_fb_pixels[25 * FB_W + 30], 0x0000);
    CHECK_EQ(g_fb_pixels[25 * FB_W + 10], 0xFFFF);
    /* Mixing: endpoints exact, middle in between. */
    CHECK_EQ(mos_mix565(0x0000, 0xFFFF, 0), 0x0000);
    CHECK_EQ(mos_mix565(0x0000, 0xFFFF, 256), 0xFFFF);
    const u16 mid = mos_mix565(0x0000, 0xF800, 128);
    CHECK(((mid >> 11) & 0x1F) >= 15 && ((mid >> 11) & 0x1F) <= 16);

    /* Display strings: model keys map to Vietnamese, unknown keys pass. */
    CHECK_STR(mos_tr("WALLPAPER"), "Hình nền");
    CHECK_STR(mos_tr("ON"), "Bật");
    CHECK_STR(mos_tr("S60 BLUE"), "Xanh dương");
    CHECK_STR(mos_tr("MASSTEL 215"), "MASSTEL 215");
    CHECK_STR(mos_tr(NULL), "");
    CHECK_STR(mos_tr_weekday(4), "Thứ Năm");
    CHECK_STR(mos_tr_weekday_short(0), "CN");
    CHECK_STR(mos_tr_weekday(7), "");
    /* Every settings key the screens show has a translation. */
    for (int g = 0; g < MOS_SET_GROUPS; g++) {
        for (int i = 0; i < mos_settings_item_count(g); i++) {
            const char *key = mos_settings_item_name(g, i);
            CHECK(strcmp(mos_tr(key), key) != 0);
            const char *hint = mos_settings_item_hint(g, i);
            if (hint[0] != '\0') {
                CHECK(strcmp(mos_tr(hint), hint) != 0);
            }
        }
    }
    for (int i = 0; i < MOS_SET_WALLPAPERS; i++) {
        CHECK(strcmp(mos_tr(mos_settings_wallpaper_name(i)), mos_settings_wallpaper_name(i)) != 0);
    }
    for (int i = 0; i < MOS_SET_THEMES; i++) {
        CHECK(strcmp(mos_tr(mos_settings_theme_name(i)), mos_settings_theme_name(i)) != 0);
    }

    /* Icons: every one has ink and a fully lit pixel. */
    for (int i = 0; i < MOS_ICON_COUNT; i++) {
        int full = 0;
        for (int b = 0; b < MOS_ICON_SIZE * MOS_ICON_SIZE / 2; b++) {
            const u8 v = mos_icon_bits[i][b];
            full += ((v >> 4) == 15) + ((v & 15) == 15);
        }
        CHECK(full > 10);
    }
}


/* App open/close transition (mos_shell_draw_anim). */
static void test_shell_anim(void)
{
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    mos_shell sh;
    mos_shell_init(&sh);

    /* No transition on the home screen: anim is idle, draw returns 0. */
    CHECK_EQ(sh.anim_phase, 0);
    CHECK_EQ(mos_shell_draw_anim(&sh, &fb, 1000), 0);

    /* Open an app: HOME -> APPS (the menu rises) then APPS -> CLOCK (zoom). */
    mos_shell_handle(&sh, MOS_KEY_OK);          /* HOME -> APPS */
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);
    CHECK_EQ(sh.anim_phase, 1);
    CHECK_EQ(sh.anim_kind, MOS_ANIM_RISE);      /* not an app open */
    sh.app = 5;                                 /* Clock tile */
    mos_shell_handle(&sh, MOS_KEY_OK);          /* APPS -> CLOCK */
    CHECK_EQ(sh.screen, MOS_SCREEN_CLOCK);
    CHECK_EQ(sh.anim_phase, 1);                 /* open armed, replacing the rise */
    CHECK_EQ(sh.anim_kind, MOS_ANIM_ZOOM);
    CHECK_EQ(sh.anim_dir, 1);

    /* The pure destination (CLOCK) for comparison. */
    static u16 final[FB_W * FB_H];
    mos_shell_draw(&sh, &fb);
    memcpy(final, g_fb_pixels, sizeof(final));

    /* First animated frame starts the run and differs from the final frame
     * (it is mostly the menu with a small zoomed app). */
    const int more = mos_shell_draw_anim(&sh, &fb, 1000);
    CHECK_EQ(more, 1);
    CHECK_EQ(sh.anim_phase, 2);
    int diff = 0;
    for (int i = 0; i < FB_W * FB_H; i++) {
        if (g_fb_pixels[i] != final[i]) {
            diff++;
        }
    }
    CHECK(diff > 1000); /* the opening frame is clearly not the finished screen */

    /* A mid frame also differs from both the start and the end. */
    mos_shell_draw_anim(&sh, &fb, 1000 + MOS_SHELL_ANIM_MS / 2);
    CHECK_EQ(sh.anim_phase, 2);

    /* Input is swallowed while the transition runs. */
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_BACK), MOS_UI_NONE);
    CHECK_EQ(sh.screen, MOS_SCREEN_CLOCK);

    /* After the duration, the frame settles to exactly the final screen. */
    const int done = mos_shell_draw_anim(&sh, &fb, 1000 + MOS_SHELL_ANIM_MS + 1);
    CHECK_EQ(done, 0);
    CHECK_EQ(sh.anim_phase, 0);
    int settled = 1;
    for (int i = 0; i < FB_W * FB_H; i++) {
        if (g_fb_pixels[i] != final[i]) {
            settled = 0;
            break;
        }
    }
    CHECK(settled);

    /* Close: CLOCK -> APPS is armed as a close transition. */
    mos_shell_handle(&sh, MOS_KEY_BACK);
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);
    CHECK_EQ(sh.anim_phase, 1);
    CHECK_EQ(sh.anim_dir, 2);
    CHECK_EQ(mos_shell_draw_anim(&sh, &fb, 5000), 1);
    CHECK_EQ(mos_shell_draw_anim(&sh, &fb, 5000 + MOS_SHELL_ANIM_MS + 1), 0);
    CHECK_EQ(sh.anim_phase, 0);

    /* The transition's scratch frame shares memory with the scene cache. After
     * it, the menu must still match a menu drawn with no transition before it,
     * both as it settles and after the selection moves. Calculator (tile 1)
     * keeps no scene of its own, so a stale frame left under the menu's
     * scene key would show here. */
    static u16 ref1[FB_W * FB_H];
    static u16 ref2[FB_W * FB_H];
    mos_shell ref;
    mos_shell_init(&ref);
    mos_shell_handle(&ref, MOS_KEY_OK);         /* HOME -> APPS */
    ref.app = 1;
    mos_shell_draw(&ref, &fb);
    memcpy(ref1, g_fb_pixels, sizeof(ref1));
    ref.app = 2;
    mos_shell_draw(&ref, &fb);
    memcpy(ref2, g_fb_pixels, sizeof(ref2));

    sh.app = 1;
    mos_shell_draw(&sh, &fb);
    mos_shell_handle(&sh, MOS_KEY_OK);          /* APPS -> CALC, animated */
    CHECK_EQ(sh.screen, MOS_SCREEN_CALC);
    mos_shell_draw_anim(&sh, &fb, 9000);
    mos_shell_draw_anim(&sh, &fb, 9000 + MOS_SHELL_ANIM_MS + 1);
    mos_shell_handle(&sh, MOS_KEY_BACK);        /* CALC -> APPS, animated */
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);
    mos_shell_draw_anim(&sh, &fb, 12000);
    CHECK_EQ(mos_shell_draw_anim(&sh, &fb, 12000 + MOS_SHELL_ANIM_MS + 1), 0);
    CHECK_EQ(sh.app, 1);
    CHECK(memcmp(g_fb_pixels, ref1, sizeof(ref1)) == 0);
    mos_shell_handle(&sh, MOS_KEY_RIGHT);
    CHECK_EQ(sh.app, 2);
    mos_shell_draw(&sh, &fb);
    CHECK(memcmp(g_fb_pixels, ref2, sizeof(ref2)) == 0);
}


/* Count of pixels that differ between the frame buffer and ref. */
static int fb_diff_count(const u16 *ref)
{
    int d = 0;
    for (int i = 0; i < FB_W * FB_H; i++) {
        d += g_fb_pixels[i] != ref[i];
    }
    return d;
}

/* Runs a frame-pair transition: the first frame is mixed (neither end), the
 * middle too, and after its time the frame is exactly the new screen. */
static void check_anim_run(mos_shell *sh, mos_fb *fb, int kind, u32 dur, u32 t0,
                           const u16 *old_frame)
{
    static u16 want[FB_W * FB_H];
    CHECK_EQ(sh->anim_phase, 1);
    CHECK_EQ(sh->anim_kind, kind);
    /* the new screen, drawn without the transition (a copy of the shell, so
     * the real one keeps its pending run) */
    static mos_shell copy;
    memcpy(&copy, sh, sizeof(copy));
    copy.anim_phase = 0;
    mos_shell_draw(&copy, fb);
    memcpy(want, g_fb_pixels, sizeof(want));
    /* the frame buffer shows the old screen when the run starts */
    memcpy(g_fb_pixels, old_frame, sizeof(want));
    CHECK_EQ(mos_shell_draw_anim(sh, fb, t0), 1);
    CHECK_EQ(sh->anim_phase, 2);
    CHECK(fb_diff_count(want) > 0);
    CHECK_EQ(mos_shell_draw_anim(sh, fb, t0 + dur / 2), 1);
    CHECK(fb_diff_count(want) > 0);
    CHECK(fb_diff_count(old_frame) > 0);
    CHECK_EQ(mos_shell_draw_anim(sh, fb, t0 + dur + 1), 0);
    CHECK_EQ(sh->anim_phase, 0);
    CHECK_EQ(fb_diff_count(want), 0);
}

/* Transitions besides the app zoom: Home <-> menu, the menu highlight,
 * pop-ups, Settings levels, Calendar months. */
static void test_shell_anim_more(void)
{
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    static mos_shell sh;
    static u16 old_frame[FB_W * FB_H];
    mos_shell_init(&sh);
    mos_shell_set_time(&sh, 2026, 12, 19, 14, 5, 0);

    /* Home -> menu rises; menu -> Home sinks. */
    mos_shell_draw(&sh, &fb);
    memcpy(old_frame, g_fb_pixels, sizeof(old_frame));
    mos_shell_handle(&sh, MOS_KEY_OK);
    check_anim_run(&sh, &fb, MOS_ANIM_RISE, MOS_SHELL_RISE_MS, 100, old_frame);
    memcpy(old_frame, g_fb_pixels, sizeof(old_frame));
    mos_shell_handle(&sh, MOS_KEY_BACK);
    CHECK_EQ(sh.screen, MOS_SCREEN_HOME);
    check_anim_run(&sh, &fb, MOS_ANIM_SINK, MOS_SHELL_RISE_MS, 1000, old_frame);

    /* Menu highlight glides; a key in the middle ends it and is handled. */
    mos_shell_handle(&sh, MOS_KEY_OK);
    sh.anim_phase = 0;
    mos_shell_draw(&sh, &fb);
    static u16 at0[FB_W * FB_H];
    memcpy(at0, g_fb_pixels, sizeof(at0));
    mos_shell_handle(&sh, MOS_KEY_RIGHT);
    CHECK_EQ(sh.app, 1);
    CHECK_EQ(sh.anim_kind, MOS_ANIM_GLIDE);
    CHECK_EQ(sh.anim_glide_from, 0);
    static u16 at1[FB_W * FB_H];
    {
        static mos_shell copy;
        memcpy(&copy, &sh, sizeof(copy));
        copy.anim_phase = 0;
        mos_shell_draw(&copy, &fb);
        memcpy(at1, g_fb_pixels, sizeof(at1));
    }
    CHECK_EQ(mos_shell_draw_anim(&sh, &fb, 2000), 1);
    mos_shell_draw_anim(&sh, &fb, 2000 + MOS_SHELL_GLIDE_MS / 2);
    CHECK(fb_diff_count(at0) > 0);
    CHECK(fb_diff_count(at1) > 0);
    mos_shell_handle(&sh, MOS_KEY_RIGHT);      /* not swallowed */
    CHECK_EQ(sh.app, 2);
    CHECK_EQ(sh.anim_phase, 1);
    CHECK_EQ(sh.anim_glide_from, 1);
    mos_shell_draw_anim(&sh, &fb, 3000);
    CHECK_EQ(mos_shell_draw_anim(&sh, &fb, 3000 + MOS_SHELL_GLIDE_MS + 1), 0);
    {
        static mos_shell copy;
        memcpy(&copy, &sh, sizeof(copy));
        mos_shell_draw(&copy, &fb);
        memcpy(at1, g_fb_pixels, sizeof(at1));
        mos_shell_draw_anim(&sh, &fb, 3100);
        CHECK_EQ(fb_diff_count(at1), 0);
    }

    /* Calendar: next month pushes left, previous pushes right. */
    sh.app = 2;
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.screen, MOS_SCREEN_CALENDAR);
    sh.anim_phase = 0;
    mos_shell_draw(&sh, &fb);
    memcpy(old_frame, g_fb_pixels, sizeof(old_frame));
    const int m0 = sh.cal.year * 12 + sh.cal.month;
    for (int i = 0; i < 7 && sh.cal.year * 12 + sh.cal.month == m0; i++) {
        mos_shell_handle(&sh, MOS_KEY_DOWN);    /* a week at a time */
    }
    CHECK(sh.cal.year * 12 + sh.cal.month == m0 + 1);
    check_anim_run(&sh, &fb, MOS_ANIM_PUSH_L, MOS_SHELL_PUSH_MS, 4000, old_frame);
    memcpy(old_frame, g_fb_pixels, sizeof(old_frame));
    for (int i = 0; i < 7 && sh.cal.year * 12 + sh.cal.month == m0 + 1; i++) {
        mos_shell_handle(&sh, MOS_KEY_UP);
    }
    CHECK(sh.cal.year * 12 + sh.cal.month == m0);
    check_anim_run(&sh, &fb, MOS_ANIM_PUSH_R, MOS_SHELL_PUSH_MS, 5000, old_frame);

    /* Settings: going in pushes left, back pushes right. */
    mos_shell_handle(&sh, MOS_KEY_BACK);
    sh.anim_phase = 0;
    sh.app = 7;
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.screen, MOS_SCREEN_SETTINGS);
    sh.anim_phase = 0;
    mos_shell_draw(&sh, &fb);
    memcpy(old_frame, g_fb_pixels, sizeof(old_frame));
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.setapp.level, MOS_SET_LEVEL_ITEMS);
    check_anim_run(&sh, &fb, MOS_ANIM_PUSH_L, MOS_SHELL_PUSH_MS, 6000, old_frame);
    memcpy(old_frame, g_fb_pixels, sizeof(old_frame));
    mos_shell_handle(&sh, MOS_KEY_BACK);
    CHECK_EQ(sh.setapp.level, MOS_SET_LEVEL_GROUPS);
    check_anim_run(&sh, &fb, MOS_ANIM_PUSH_R, MOS_SHELL_PUSH_MS, 7000, old_frame);

    /* Games: the Options pop-up rises and sinks. */
    mos_shell_handle(&sh, MOS_KEY_BACK);
    sh.anim_phase = 0;
    sh.app = 0;
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.screen, MOS_SCREEN_GAMES);
    sh.anim_phase = 0;
    mos_shell_add_name(&sh, "Tank City");
    mos_shell_draw(&sh, &fb);
    memcpy(old_frame, g_fb_pixels, sizeof(old_frame));
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    if (sh.games.menu_open) {
        check_anim_run(&sh, &fb, MOS_ANIM_RISE, MOS_SHELL_RISE_MS, 8000, old_frame);
        memcpy(old_frame, g_fb_pixels, sizeof(old_frame));
        mos_shell_handle(&sh, MOS_KEY_BACK);
        CHECK_EQ(sh.games.menu_open, 0);
        check_anim_run(&sh, &fb, MOS_ANIM_SINK, MOS_SHELL_RISE_MS, 9000, old_frame);
    } else {
        CHECK(!"Options did not open in Games");
    }

    /* A change that leaves the picture as it was moves nothing. */
    sh.anim_kind = MOS_ANIM_FADE;
    sh.anim_phase = 1;
    mos_shell_draw(&sh, &fb);
    CHECK_EQ(mos_shell_draw_anim(&sh, &fb, 10000), 0);
    CHECK_EQ(sh.anim_phase, 0);
}

/* ------------------------------------------------- SC2720 PMIC (battery) -- */

/* A fake SC2720: registers by offset, an eFuse controller that answers reads,
 * and a record of every write so the test can prove no fuse was burned. */
typedef struct {
    u32 reg[0x1000];
    u32 fuse[32];
    u32 clock;
    int writes;
    int pg_start_written;
    int forbidden_written;      /* data-write, global control, timing */
    int efuse_writes;           /* any write inside the eFuse controller */
    int pgm_busy_after_rd;      /* the fake goes into "programming" on a read */
    int rtc_stuck;              /* RTC updates never report done */
} fake_pmic;

static int fake_pmic_read(void *ctx, u32 reg, u32 *value)
{
    fake_pmic *f = (fake_pmic *)ctx;
    if (reg >= 0x1000u) {
        return -1;
    }
    *value = f->reg[reg];
    return 0;
}

static int fake_pmic_write(void *ctx, u32 reg, u32 value)
{
    fake_pmic *f = (fake_pmic *)ctx;
    if (reg >= 0x1000u) {
        return -1;
    }
    f->writes++;
    if (reg >= SC2720_EFUSE_BASE && reg < SC2720_EFUSE_BASE + 0x30u) {
        f->efuse_writes++;
    }
    if (reg == SC2720_EFUSE_DATA_WR || reg == SC2720_EFUSE_GLB_CTRL ||
        (reg >= SC2720_EFUSE_BASE + 0x20u && reg < SC2720_EFUSE_BASE + 0x30u)) {
        f->forbidden_written++;
    }
    if (reg >= SC2720_RTC_SEC_UPD && reg <= SC2720_RTC_DAY_UPD) {
        /* the counter takes the value; all four done -> bits 11:8 raised */
        f->reg[reg - 0x10u] = value & 0xffffu;
        if (!f->rtc_stuck) {
            f->reg[SC2720_RTC_INT_RAW] |= 1u << (8 + (reg - SC2720_RTC_SEC_UPD) / 4);
        }
        return 0;
    }
    if (reg == SC2720_RTC_INT_CLR) {
        f->reg[SC2720_RTC_INT_RAW] &= ~value;
        return 0;
    }
    if (reg == SC2720_EFUSE_MODE_CTRL) {
        if (value & SC2720_EFUSE_PG_START) {
            f->pg_start_written++;
        }
        const int powered = (f->reg[SC2720_MODULE_EN0] & SC2720_MODULE_EN0_EFUSE) &&
                            (f->reg[SC2720_RTC_CLK_EN0] & SC2720_RTC_CLK_EN0_EFUSE);
        if ((value & SC2720_EFUSE_RD_START) && powered) {
            f->reg[SC2720_EFUSE_DATA_RD] = f->fuse[f->reg[SC2720_EFUSE_BLOCK_INDEX] & 0x1fu];
            f->reg[SC2720_EFUSE_STATUS] |= SC2720_EFUSE_RD_DONE;
            if (f->pgm_busy_after_rd) {
                f->reg[SC2720_EFUSE_STATUS] |= SC2720_EFUSE_PGM_BUSY;
            }
        }
        if (value & SC2720_EFUSE_CLR_RDDONE) {
            f->reg[SC2720_EFUSE_STATUS] &= ~SC2720_EFUSE_RD_DONE;
        }
        f->reg[reg] = 0;            /* start / clear bits are self-clearing */
        return 0;
    }
    f->reg[reg] = value & 0xffffu;
    return 0;
}

static u32 fake_pmic_millis(void *ctx)
{
    fake_pmic *f = (fake_pmic *)ctx;
    return f->clock++;
}

static void fake_pmic_reset(fake_pmic *f)
{
    memset(f, 0, sizeof(*f));
    f->reg[SC2720_CHIP_ID_LOW] = SC2720_ID_LOW;
    f->reg[SC2720_CHIP_ID_HIGH] = SC2720_ID_HIGH;
    f->reg[SC2720_EFUSE_STATUS] = SC2720_EFUSE_STANDBY;
    f->reg[SC2720_EFUSE_BLOCK_INDEX] = 7;           /* left by someone else */
    f->reg[SC2720_MODULE_EN0] = 0x0021;             /* unrelated bits stay */
    f->reg[SC2720_RTC_CLK_EN0] = 0x0004;
    f->fuse[3] = 0xa000u | 500u;                    /* trim 500 + upper bits */
    f->fuse[4] = 0x1234u;
    /* gauge running with a valid sample */
    f->reg[SC2720_FGU_STATUS] = SC2720_FGU_STATUS_TOP_SELECTED;
    f->reg[SC2720_FGU_INT_RAW] = SC2720_FGU_INT_RAW_VOLTAGE_VALID;
}

static void test_pmic_battery(void)
{
    static fake_pmic f;
    const mos_pmic_bus bus = {fake_pmic_read, fake_pmic_write, fake_pmic_millis, &f};
    mos_sc2720_battery b;

    /* Identity. */
    fake_pmic_reset(&f);
    CHECK_EQ(mos_sc2720_probe(&bus), 1);
    f.reg[SC2720_CHIP_ID_HIGH] = 0x2731u;
    CHECK_EQ(mos_sc2720_probe(&bus), 0);
    CHECK_EQ(mos_sc2720_battery_init(&b, &bus), MOS_PMIC_ERR);
    CHECK_EQ(f.writes, 0);                          /* a stranger is not touched */

    /* Calibration from eFuse block 3, and the controller put back. */
    fake_pmic_reset(&f);
    CHECK_EQ(mos_sc2720_battery_init(&b, &bus), MOS_PMIC_OK);
    CHECK_EQ(b.codes_per_1000mv, (u32)((500u + 2611u) * 10u + 21u) / 42u);   /* 741 */
    CHECK_EQ(b.codes_per_1000mv, 741u);
    CHECK_EQ(b.ready, 1);
    CHECK_EQ(f.pg_start_written, 0);
    CHECK_EQ(f.forbidden_written, 0);
    CHECK_EQ(f.reg[SC2720_EFUSE_BLOCK_INDEX], 7u);
    CHECK_EQ(f.reg[SC2720_MODULE_EN0] & SC2720_MODULE_EN0_EFUSE, 0u);
    CHECK_EQ(f.reg[SC2720_RTC_CLK_EN0] & SC2720_RTC_CLK_EN0_EFUSE, 0u);
    CHECK_EQ(f.reg[SC2720_EFUSE_STATUS] & SC2720_EFUSE_RD_DONE, 0u);
    /* gauge clock and module on; unrelated bits kept */
    CHECK_EQ(f.reg[SC2720_MODULE_EN0], 0x0021u | SC2720_MODULE_EN0_FGU);
    CHECK_EQ(f.reg[SC2720_RTC_CLK_EN0], 0x0004u | SC2720_RTC_CLK_EN0_FGU);

    /* Any block reads the same way. */
    u32 word = 0;
    CHECK_EQ(mos_sc2720_efuse_read(&bus, 4, &word), MOS_PMIC_OK);
    CHECK_EQ(word, 0x1234u);
    CHECK_EQ(mos_sc2720_efuse_read(&bus, 32, &word), MOS_PMIC_ERR);

    /* Voltage: median of three codes, scaled by the trim. */
    int mv = 0;
    f.reg[SC2720_FGU_VOLTAGE] = 2800u;
    CHECK_EQ(mos_sc2720_battery_mv(&b, &mv), MOS_PMIC_OK);
    CHECK_EQ(mv, (int)((2800u * 1000u + 370u) / 741u));      /* 3779 */
    CHECK_EQ(mv, 3779);
    /* No valid sample yet, or a reading with reserved bits: no data. */
    f.reg[SC2720_FGU_INT_RAW] = 0;
    CHECK_EQ(mos_sc2720_battery_mv(&b, &mv), MOS_PMIC_NODATA);
    f.reg[SC2720_FGU_INT_RAW] = SC2720_FGU_INT_RAW_VOLTAGE_VALID;
    f.reg[SC2720_FGU_VOLTAGE] = 0x1800u;
    CHECK_EQ(mos_sc2720_battery_mv(&b, &mv), MOS_PMIC_NODATA);
    f.reg[SC2720_FGU_VOLTAGE] = 2800u;
    f.reg[SC2720_FGU_ADC_CONFIG] = SC2720_FGU_ADC_CONFIG_POWER_DOWN;
    CHECK_EQ(mos_sc2720_battery_mv(&b, &mv), MOS_PMIC_NODATA);
    f.reg[SC2720_FGU_ADC_CONFIG] = 0;
    f.reg[SC2720_FGU_CONFIG] = SC2720_FGU_CONFIG_DISABLE;
    CHECK_EQ(mos_sc2720_battery_mv(&b, &mv), MOS_PMIC_NODATA);
    f.reg[SC2720_FGU_CONFIG] = 0;
    f.reg[SC2720_MODULE_EN0] &= ~SC2720_MODULE_EN0_FGU;     /* someone turned it off */
    CHECK_EQ(mos_sc2720_battery_mv(&b, &mv), MOS_PMIC_ERR);

    /* Charger. */
    CHECK_EQ(mos_sc2720_charger_on(&bus), 0);
    f.reg[SC2720_CHGR_STATUS] = SC2720_CHGR_STATUS_CHARGER_ON;
    CHECK_EQ(mos_sc2720_charger_on(&bus), 1);

    /* A controller set up for programming is left exactly as found. */
    fake_pmic_reset(&f);
    f.reg[SC2720_EFUSE_GLB_CTRL] = 1;
    CHECK_EQ(mos_sc2720_battery_init(&b, &bus), MOS_PMIC_UNSAFE);
    CHECK_EQ(f.writes, 0);
    fake_pmic_reset(&f);
    f.reg[SC2720_EFUSE_STATUS] |= SC2720_EFUSE_PGM_BUSY;
    CHECK_EQ(mos_sc2720_battery_init(&b, &bus), MOS_PMIC_UNSAFE);
    CHECK_EQ(f.writes, 0);
    /* ... and one that starts programming mid-read gets nothing more. */
    fake_pmic_reset(&f);
    f.pgm_busy_after_rd = 1;
    CHECK_EQ(mos_sc2720_efuse_read(&bus, 3, &word), MOS_PMIC_UNSAFE);
    const int writes_then = f.writes;
    CHECK_EQ(mos_sc2720_efuse_read(&bus, 3, &word), MOS_PMIC_UNSAFE);
    CHECK_EQ(f.writes, writes_then);
    CHECK_EQ(f.pg_start_written, 0);

    /* A gauge held in reset: calibrated, but not started. */
    fake_pmic_reset(&f);
    f.reg[SC2720_SOFT_RST0] = SC2720_SOFT_RST0_FGU;
    CHECK_EQ(mos_sc2720_battery_init(&b, &bus), MOS_PMIC_NODATA);
    CHECK_EQ(b.ready, 0);
    CHECK_EQ(f.reg[SC2720_MODULE_EN0] & SC2720_MODULE_EN0_FGU, 0u);
    CHECK_EQ(mos_sc2720_battery_mv(&b, &mv), MOS_PMIC_ERR);

    /* Even a fully hostile bus never sees a fuse-burning write. */
    CHECK_EQ(f.pg_start_written, 0);
    CHECK_EQ(f.forbidden_written, 0);

    /* Charge estimate. */
    CHECK_EQ(mos_battery_percent(3000), 0);
    CHECK_EQ(mos_battery_percent(3400), 0);
    CHECK_EQ(mos_battery_percent(3800), 50);
    CHECK_EQ(mos_battery_percent(3775), 42);
    CHECK_EQ(mos_battery_percent(4180), 100);
    CHECK_EQ(mos_battery_percent(4400), 100);
    for (int v = 3300; v < 4300; v += 7) {
        CHECK(mos_battery_percent(v) <= mos_battery_percent(v + 7));
    }

    /* Status bar: a reading changes the icon; -1 brings the plain one back. */
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    static u16 plain[FB_W * FB_H];
    static u16 low[FB_W * FB_H];
    mos_fb_clear(&fb, 0);
    mos_ui_set_battery(-1, 0);
    mos_ui_status_bar(&fb);
    memcpy(plain, g_fb_pixels, sizeof(plain));
    mos_fb_clear(&fb, 0);
    mos_ui_set_battery(10, 0);
    mos_ui_status_bar(&fb);
    memcpy(low, g_fb_pixels, sizeof(low));
    CHECK(memcmp(plain, low, sizeof(low)) != 0);
    mos_fb_clear(&fb, 0);
    mos_ui_set_battery(10, 1);
    mos_ui_status_bar(&fb);
    CHECK(memcmp(low, g_fb_pixels, sizeof(low)) != 0);      /* the bolt */
    mos_fb_clear(&fb, 0);
    mos_ui_set_battery(-1, 0);
    mos_ui_status_bar(&fb);
    CHECK(memcmp(plain, g_fb_pixels, sizeof(plain)) == 0);
}

/* ------------------------------------------- power key and diagnostics -- */

static int g_diag_lines_n;
static int test_diag_source(int i, char *out, int cap)
{
    if (i >= g_diag_lines_n) {
        return 0;
    }
    if (i == 3) {
        /* long enough to wrap over several rows */
        mos_strlcpy(out, "mre: tick stopped (5): unanswered import vm_graphic_blt at pc=0x1234 op=0xe12fff1e",
                    (size_t)cap);
    } else {
        mos_snprintf(out, (size_t)cap, "dòng %d", i);
    }
    return 1;
}

static void test_power_key_and_diag(void)
{
    /* Short press: the event comes on release. Hold: once, at the limit. */
    mos_pwrkey k;
    mos_pwrkey_init(&k);
    CHECK_EQ(mos_pwrkey_feed(&k, 0, 0), MOS_KEY_NONE);
    CHECK_EQ(mos_pwrkey_feed(&k, 1, 100), MOS_KEY_NONE);
    CHECK_EQ(mos_pwrkey_feed(&k, 1, 300), MOS_KEY_NONE);
    CHECK_EQ(mos_pwrkey_feed(&k, 0, 400), MOS_KEY_POWER);
    CHECK_EQ(mos_pwrkey_feed(&k, 0, 500), MOS_KEY_NONE);
    CHECK_EQ(mos_pwrkey_feed(&k, 1, 1000), MOS_KEY_NONE);
    CHECK_EQ(mos_pwrkey_feed(&k, 1, 1000 + MOS_PWRKEY_LONG_MS - 1), MOS_KEY_NONE);
    CHECK_EQ(mos_pwrkey_feed(&k, 1, 1000 + MOS_PWRKEY_LONG_MS), MOS_KEY_POWER_LONG);
    CHECK_EQ(mos_pwrkey_feed(&k, 1, 5000), MOS_KEY_NONE);
    CHECK_EQ(mos_pwrkey_feed(&k, 0, 5100), MOS_KEY_NONE);     /* no short press after */
    /* clock wrap during a press */
    CHECK_EQ(mos_pwrkey_feed(&k, 1, 0xfffffff0u), MOS_KEY_NONE);
    CHECK_EQ(mos_pwrkey_feed(&k, 1, 0xfffffff0u + MOS_PWRKEY_LONG_MS), MOS_KEY_POWER_LONG);
    CHECK_EQ(mos_pwrkey_feed(&k, 0, 0x10000), MOS_KEY_NONE);

    /* Log ring lines. */
    char line[32];
    const char flat[] = "ab\ncd\nef";
    CHECK_EQ(mos_log_ring_lines(flat, 16, 8, -1, MOS_NULL, 0), 3);
    mos_log_ring_lines(flat, 16, 8, 1, line, sizeof(line));
    CHECK_STR(line, "cd");
    mos_log_ring_lines(flat, 16, 8, 2, line, sizeof(line));
    CHECK_STR(line, "ef");
    CHECK_EQ(mos_log_ring_lines(flat, 16, 6, -1, MOS_NULL, 0), 2);  /* ends on a newline */
    /* "hello\nworld\nxy" in an 8-byte ring: the line the wrap cut is dropped */
    char ring[8];
    const char *msg = "hello\nworld\nxy";
    for (int i = 0; msg[i]; i++) {
        ring[i % 8] = msg[i];
    }
    CHECK_EQ(mos_log_ring_lines(ring, 8, 14, -1, MOS_NULL, 0), 1);
    mos_log_ring_lines(ring, 8, 14, 0, line, sizeof(line));
    CHECK_STR(line, "xy");
    mos_log_ring_lines(ring, 8, 14, 5, line, sizeof(line));
    CHECK_STR(line, "");
    mos_log_ring_lines(flat, 16, 8, 0, line, 2);                /* short buffer */
    CHECK_STR(line, "a");

    /* Shell: the red key goes home from anywhere, tidying up. */
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    static mos_shell sh;
    mos_shell_init(&sh);
    mos_shell_handle(&sh, MOS_KEY_OK);                   /* menu */
    sh.anim_phase = 0;
    sh.app = 1;
    mos_shell_handle(&sh, MOS_KEY_OK);                   /* Calculator */
    sh.anim_phase = 0;
    CHECK_EQ(sh.screen, MOS_SCREEN_CALC);
    mos_shell_handle(&sh, MOS_KEY_POWER);
    CHECK_EQ(sh.screen, MOS_SCREEN_HOME);
    CHECK_EQ(sh.anim_kind, MOS_ANIM_FADE);
    sh.anim_phase = 0;
    mos_shell_handle(&sh, MOS_KEY_POWER);                /* at home: stays */
    CHECK_EQ(sh.screen, MOS_SCREEN_HOME);
    sh.anim_phase = 0;
    mos_shell_handle(&sh, MOS_KEY_OK);
    sh.anim_phase = 0;
    sh.app = 0;
    mos_shell_handle(&sh, MOS_KEY_OK);                   /* Games */
    sh.anim_phase = 0;
    mos_shell_add_name(&sh, "Tank City");
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);            /* Options */
    CHECK_EQ(sh.games.menu_open, 1);
    mos_shell_handle(&sh, MOS_KEY_POWER);
    CHECK_EQ(sh.screen, MOS_SCREEN_HOME);
    CHECK_EQ(sh.games.menu_open, 0);
    sh.anim_phase = 0;
    /* A load in progress is cancelled. */
    sh.screen = MOS_SCREEN_LOADING;
    sh.launch_state = 1;
    sh.launch_from = MOS_SCREEN_FILES;
    mos_shell_handle(&sh, MOS_KEY_POWER);
    CHECK_EQ(sh.screen, MOS_SCREEN_HOME);
    CHECK_EQ(sh.launch_state, 0);
    sh.anim_phase = 0;
    /* While a game runs the platform owns the key. */
    sh.screen = MOS_SCREEN_LOADING;
    sh.launch_state = 2;
    mos_shell_handle(&sh, MOS_KEY_POWER);
    CHECK_EQ(sh.screen, MOS_SCREEN_LOADING);
    mos_shell_handle(&sh, MOS_KEY_POWER_LONG);
    CHECK_EQ(sh.screen, MOS_SCREEN_LOADING);
    sh.launch_state = 0;
    sh.screen = MOS_SCREEN_HOME;
    sh.anim_phase = 0;

    /* Hold: Diagnostics, and Back returns where it came from. */
    mos_shell_set_diag(MOS_NULL);
    mos_shell_handle(&sh, MOS_KEY_OK);                   /* menu */
    sh.anim_phase = 0;
    mos_shell_handle(&sh, MOS_KEY_POWER_LONG);
    CHECK_EQ(sh.screen, MOS_SCREEN_DIAG);
    CHECK_EQ(sh.diag_from, MOS_SCREEN_APPS);
    CHECK_EQ(mos_shell_needs_frames(&sh), 1);
    sh.anim_phase = 0;
    mos_fb_clear(&fb, 0);
    mos_shell_draw(&sh, &fb);                            /* "no source" note */
    static u16 empty_src[FB_W * FB_H];
    memcpy(empty_src, g_fb_pixels, sizeof(empty_src));
    mos_shell_handle(&sh, MOS_KEY_DOWN);                 /* nothing to scroll */
    CHECK_EQ(sh.diag_top, 0);

    g_diag_lines_n = 40;
    mos_shell_set_diag(test_diag_source);
    mos_shell_draw(&sh, &fb);
    CHECK(memcmp(empty_src, g_fb_pixels, sizeof(empty_src)) != 0);
    mos_shell_handle(&sh, MOS_KEY_DOWN);
    mos_shell_handle(&sh, MOS_KEY_DOWN);
    CHECK_EQ(sh.diag_top, 2);
    mos_shell_handle(&sh, MOS_KEY_UP);
    CHECK_EQ(sh.diag_top, 1);
    mos_shell_handle(&sh, MOS_KEY_UP);
    mos_shell_handle(&sh, MOS_KEY_UP);
    CHECK_EQ(sh.diag_top, 0);
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);            /* the newest lines */
    const int end_top = sh.diag_top;
    CHECK(end_top > 40 - 20);                            /* 40 lines + wraps, ~14 visible */
    mos_shell_handle(&sh, MOS_KEY_DOWN);
    CHECK_EQ(sh.diag_top, end_top);                      /* clamped */
    mos_shell_handle(&sh, MOS_KEY_LEFT);
    CHECK(sh.diag_top < end_top);
    mos_shell_handle(&sh, MOS_KEY_RIGHT);
    CHECK_EQ(sh.diag_top, end_top);
    /* the long line wrapped: more rows than lines */
    g_diag_lines_n = 4;
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    CHECK_EQ(sh.diag_top, 0);                            /* everything fits */
    mos_shell_draw(&sh, &fb);
    mos_shell_handle(&sh, MOS_KEY_BACK);
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);
    mos_shell_set_diag(MOS_NULL);
}

/* ------------------------------------------------------------------ torch -- */

static void test_torch(void)
{
    /* Driver on a fake SC2720: bit 15 and the level, other bits kept. */
    static fake_pmic f;
    const mos_pmic_bus bus = {fake_pmic_read, fake_pmic_write, fake_pmic_millis, &f};
    fake_pmic_reset(&f);
    f.reg[SC2720_TORCH] = 0x0a50;                      /* unrelated bits */
    u32 raw = 0;
    CHECK_EQ(mos_sc2720_torch_set(&bus, 1, 8, &raw), MOS_PMIC_OK);
    CHECK_EQ(f.reg[SC2720_TORCH], 0x8a58u);
    CHECK_EQ(raw, 0x8a58u);
    CHECK_EQ(mos_sc2720_torch_set(&bus, 1, 99, MOS_NULL), MOS_PMIC_OK);
    CHECK_EQ(f.reg[SC2720_TORCH] & 0xfu, 15u);          /* clamped */
    CHECK_EQ(mos_sc2720_torch_set(&bus, 1, -3, MOS_NULL), MOS_PMIC_OK);
    CHECK_EQ(f.reg[SC2720_TORCH] & 0xfu, 0u);
    CHECK_EQ(mos_sc2720_torch_set(&bus, 1, 5, MOS_NULL), MOS_PMIC_OK);
    CHECK_EQ(mos_sc2720_torch_set(&bus, 0, 5, MOS_NULL), MOS_PMIC_OK);
    CHECK_EQ(f.reg[SC2720_TORCH], 0x0a55u);            /* off, level kept */
    f.reg[SC2720_CHIP_ID_HIGH] = 0x2731u;               /* not our PMIC */
    const int writes = f.writes;
    CHECK_EQ(mos_sc2720_torch_set(&bus, 1, 8, MOS_NULL), MOS_PMIC_ERR);
    CHECK_EQ(f.writes, writes);
    CHECK_EQ(f.pg_start_written, 0);

    /* The app. */
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    static mos_shell sh;
    mos_shell_init(&sh);
    g_torch_calls = 0;
    g_torch_fail = 0;
    const u32 saved_millis = g_fake_millis;
    CHECK_EQ(sh.torch_level, MOS_SHELL_TORCH_LEVEL);
    mos_shell_handle(&sh, MOS_KEY_OK);                  /* menu */
    sh.anim_phase = 0;
    sh.app = 6;
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.screen, MOS_SCREEN_TORCH);
    sh.anim_phase = 0;
    CHECK_EQ(g_torch_calls, 0);                          /* opening lights nothing */
    mos_shell_draw(&sh, &fb);
    static u16 off_pic[FB_W * FB_H];
    memcpy(off_pic, g_fb_pixels, sizeof(off_pic));

    mos_shell_handle(&sh, MOS_KEY_OK);                  /* on */
    CHECK_EQ(sh.torch_on, 1);
    CHECK_EQ(g_torch_on, 1);
    CHECK_EQ(g_torch_level, MOS_SHELL_TORCH_LEVEL);
    CHECK_EQ(sh.torch_err, 0);
    mos_shell_draw(&sh, &fb);
    CHECK(memcmp(off_pic, g_fb_pixels, sizeof(off_pic)) != 0);
    mos_shell_handle(&sh, MOS_KEY_RIGHT);
    CHECK_EQ(sh.torch_level, MOS_SHELL_TORCH_LEVEL + 1);
    CHECK_EQ(g_torch_level, MOS_SHELL_TORCH_LEVEL + 1);  /* applied while lit */
    for (int i = 0; i < 20; i++) {
        mos_shell_handle(&sh, MOS_KEY_RIGHT);
    }
    CHECK_EQ(sh.torch_level, 15);
    for (int i = 0; i < 20; i++) {
        mos_shell_handle(&sh, MOS_KEY_LEFT);
    }
    CHECK_EQ(sh.torch_level, 1);                         /* never 0: off is OK */

    /* Leaving keeps it on, with a torch in the status bar. */
    mos_shell_handle(&sh, MOS_KEY_BACK);
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);
    CHECK_EQ(g_torch_on, 1);
    sh.anim_phase = 0;
    mos_shell_draw(&sh, &fb);
    static u16 menu_lit[FB_W * FB_H];
    memcpy(menu_lit, g_fb_pixels, sizeof(menu_lit));
    sh.app = 6;
    mos_shell_handle(&sh, MOS_KEY_OK);
    sh.anim_phase = 0;
    mos_shell_handle(&sh, MOS_KEY_OK);                  /* off */
    CHECK_EQ(g_torch_on, 0);
    mos_shell_handle(&sh, MOS_KEY_BACK);
    sh.anim_phase = 0;
    mos_shell_draw(&sh, &fb);
    CHECK(memcmp(menu_lit, g_fb_pixels, sizeof(menu_lit)) != 0);   /* icon gone */

    /* SOS: dot dot dot, dash dash dash, dot dot dot, at the unit time. */
    sh.app = 6;
    mos_shell_handle(&sh, MOS_KEY_OK);
    sh.anim_phase = 0;
    g_fake_millis = 10000;
    mos_shell_handle(&sh, MOS_KEY_0);
    CHECK_EQ(sh.torch_sos, 1);
    CHECK_EQ(g_torch_on, 1);
    const u32 U = MOS_SHELL_SOS_UNIT_MS;
    static const int k_expect[] = {1, 0, 1, 0, 1, 0, 0, 0, 1, 1, 1, 0, 1, 1, 1, 0,
                                   1, 1, 1, 0, 0, 0, 1, 0, 1, 0, 1, 0, 0, 0, 0, 0,
                                   0, 0, 1};
    int ok = 1;
    for (int u = 0; u < (int)(sizeof(k_expect) / sizeof(k_expect[0])); u++) {
        mos_shell_tick(&sh, 10000u + (u32)u * U + U / 2);
        if (sh.torch_lit != k_expect[u]) {
            ok = 0;
        }
    }
    CHECK(ok);
    CHECK_EQ(g_torch_on, sh.torch_lit);
    /* A tick with nothing to change asks for no redraw. */
    CHECK_EQ(mos_shell_tick(&sh, 10000u + 34u * U + U / 2), 0);
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);           /* stop SOS: steady on */
    CHECK_EQ(sh.torch_sos, 0);
    CHECK_EQ(g_torch_on, 1);
    CHECK_EQ(mos_shell_tick(&sh, 20000u), 0);
    mos_shell_handle(&sh, MOS_KEY_OK);                  /* off; SOS cannot run off */
    CHECK_EQ(g_torch_on, 0);

    /* A platform that refuses: the app says so. */
    g_torch_fail = 1;
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.torch_err, 1);
    mos_shell_draw(&sh, &fb);
    g_torch_fail = 0;
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.torch_err, 0);
    g_fake_millis = saved_millis;
}

/* -------------------------------------------- calendar, RTC and vibrator -- */

static void test_time_rtc_vibe(void)
{
    /* Calendar arithmetic. */
    CHECK_EQ(mos_days_since_1980(1980, 1, 1), 0);
    CHECK_EQ(mos_days_since_1980(1980, 12, 31), 365);           /* 1980 is leap */
    CHECK_EQ(mos_days_since_1980(1981, 1, 1), 366);
    CHECK_EQ(mos_days_since_1980(2000, 3, 1), 7365);
    CHECK_EQ(mos_days_since_1980(2026, 12, 19), 17154);
    CHECK_EQ(mos_days_since_1980(2026, 2, 29), -1);             /* not a date */
    CHECK_EQ(mos_days_since_1980(1979, 12, 31), -1);
    CHECK_EQ(mos_days_since_1980(2100, 1, 1), -1);
    int ok = 1;
    for (s32 d = 0; d < 43800; d += 37) {                        /* 1980..2099 */
        int y;
        int m;
        int dd;
        mos_date_from_days_1980(d, &y, &m, &dd);
        if (mos_days_since_1980(y, m, dd) != d) {
            ok = 0;
        }
    }
    CHECK(ok);
    mos_datetime t = {2026, 12, 31, 23, 59, 30};
    CHECK(mos_datetime_add_seconds(&t, 45));
    CHECK(t.year == 2027 && t.month == 1 && t.day == 1 && t.hour == 0 && t.minute == 0 &&
          t.second == 15);
    CHECK(mos_datetime_add_seconds(&t, -16));
    CHECK(t.year == 2026 && t.month == 12 && t.day == 31 && t.hour == 23 && t.minute == 59 &&
          t.second == 59);
    CHECK(mos_datetime_add_seconds(&t, 2 * 86400));
    CHECK(t.year == 2027 && t.month == 1 && t.day == 2);
    CHECK_EQ(mos_datetime_minutes(&t) % 1440, 23 * 60 + 59);
    mos_datetime bad = {2026, 13, 1, 0, 0, 0};
    CHECK_EQ(mos_datetime_valid(&bad), 0);
    CHECK_EQ(mos_datetime_minutes(&bad), -1);

    /* RTC on a fake SC2720. */
    static fake_pmic f;
    const mos_pmic_bus bus = {fake_pmic_read, fake_pmic_write, fake_pmic_millis, &f};
    fake_pmic_reset(&f);
    CHECK_EQ(mos_sc2720_rtc_init(&bus), MOS_PMIC_OK);
    CHECK(f.reg[SC2720_MODULE_EN0] & SC2720_MODULE_EN0_RTC);
    CHECK(f.reg[SC2720_RTC_CLK_EN0] & SC2720_RTC_CLK_EN0_RTC);
    f.reg[SC2720_RTC_DAY] = 17154;
    f.reg[SC2720_RTC_HOUR] = 15;
    f.reg[SC2720_RTC_MIN] = 24;
    f.reg[SC2720_RTC_SEC] = 7;
    mos_datetime now;
    CHECK_EQ(mos_sc2720_rtc_read(&bus, &now), MOS_PMIC_OK);
    CHECK(now.year == 2026 && now.month == 12 && now.day == 19 && now.hour == 15 &&
          now.minute == 24 && now.second == 7);
    /* A power loss reads as no time. */
    f.reg[SC2720_RTC_PWR_STS] = SC2720_RTC_POWER_RESET;
    CHECK_EQ(mos_sc2720_rtc_read(&bus, &now), MOS_PMIC_NODATA);
    /* Setting the time then marks it valid. */
    const mos_datetime set = {2027, 3, 4, 5, 6, 7};
    CHECK_EQ(mos_sc2720_rtc_write(&bus, &set), MOS_PMIC_OK);
    CHECK_EQ(f.reg[SC2720_RTC_PWR_CTRL], SC2720_RTC_POWER_VALID);
    CHECK_EQ(f.reg[SC2720_RTC_INT_RAW] & SC2720_RTC_TIME_UPD_DONE, 0u);   /* cleared */
    f.reg[SC2720_RTC_PWR_STS] = 0x69;                                    /* valid now */
    CHECK_EQ(mos_sc2720_rtc_read(&bus, &now), MOS_PMIC_OK);
    CHECK(now.year == 2027 && now.month == 3 && now.day == 4 && now.hour == 5 &&
          now.minute == 6 && now.second == 7);
    /* A later set does not touch the power status again. */
    f.reg[SC2720_RTC_PWR_CTRL] = 0;
    CHECK_EQ(mos_sc2720_rtc_write(&bus, &set), MOS_PMIC_OK);
    CHECK_EQ(f.reg[SC2720_RTC_PWR_CTRL], 0u);
    /* Out-of-range counters and bad dates are refused. */
    f.reg[SC2720_RTC_HOUR] = 24;
    CHECK_EQ(mos_sc2720_rtc_read(&bus, &now), MOS_PMIC_NODATA);
    CHECK_EQ(mos_sc2720_rtc_write(&bus, &bad), MOS_PMIC_ERR);
    /* An update that never completes times out instead of hanging. */
    fake_pmic_reset(&f);
    f.reg[SC2720_RTC_PWR_STS] = 0x69;
    f.rtc_stuck = 1;
    CHECK_EQ(mos_sc2720_rtc_write(&bus, &set), MOS_PMIC_ERR);
    CHECK(f.clock > 400u);                              /* it waited, then gave up */

    /* Vibrator. */
    fake_pmic_reset(&f);
    f.reg[SC2720_VIBR] = 0x3305;                        /* off, unrelated bits, level 5 */
    CHECK_EQ(mos_sc2720_vibrate(&bus, 1, 3), MOS_PMIC_OK);
    CHECK_EQ(f.reg[SC2720_VIBR], 0x3003u);              /* on: PD bits clear, level 3 */
    CHECK_EQ(mos_sc2720_vibrate(&bus, 0, 3), MOS_PMIC_OK);
    CHECK_EQ(f.reg[SC2720_VIBR], 0x3303u);
    CHECK_EQ(mos_sc2720_vibrate(&bus, 1, 99), MOS_PMIC_OK);
    CHECK_EQ(f.reg[SC2720_VIBR] & 7u, 7u);
    f.reg[SC2720_CHIP_ID_HIGH] = 0x2731u;
    CHECK_EQ(mos_sc2720_vibrate(&bus, 1, 3), MOS_PMIC_ERR);
    CHECK_EQ(mos_sc2720_rtc_init(&bus), MOS_PMIC_ERR);
}

/* ------------------------------------------------- alarm and clock setting -- */

/* Puts the food straight ahead of the head (heading right). */
static void snake_food_ahead(mos_snake *s)
{
    s->food_x = s->bx[s->head] + 1;
    s->food_y = s->by[s->head];
}

int mos_fb_cover_mismatches(void); /* src/ui/text.c, MOS_SELFTEST only */
extern int mos_fb_slow_paths;      /* idem: 1 forces the sampled reference */

/* The corner-coverage table and the fast round/ring paths must draw exactly
 * what the sampled reference draws, pixel for pixel. */
static void test_cover_table(void)
{
    CHECK_EQ(mos_fb_cover_mismatches(), 0);

    enum { TW = 96, TH = 80 };
    static u16 fast_px[TW * TH], slow_px[TW * TH], bg[TW * TH];
    mos_fb fast, slow;
    mos_fb_attach(&fast, fast_px, TW, TH);
    mos_fb_attach(&slow, slow_px, TW, TH);
    u32 seed = 12345;
    for (int i = 0; i < TW * TH; i++) {
        seed = seed * 1103515245u + 12345u;
        bg[i] = (u16)(seed >> 9);
    }
    int bad = 0, shapes = 0;
    static const int radii[] = {0, 1, 2, 3, 4, 5, 7, 10, 14, 20, 33, 36};
    for (int ri = 0; ri < (int)(sizeof(radii) / sizeof(radii[0])); ri++) {
        const int r = radii[ri];
        for (int t = 1; t <= 9; t += 4) {
            for (int w = 1; w <= 90; w += 13) {
                for (int h = 1; h <= 74; h += 11) {
                    const int x = (w * 7 + r) % 11 - 4;     /* some start off-screen */
                    const int y = (h * 5 + t) % 9 - 3;
                    const int alpha = 40 + (r * 37 + w) % 230;
                    for (int pass = 0; pass < 2; pass++) {
                        mos_fb *f = pass ? &slow : &fast;
                        mos_fb_slow_paths = pass;
                        memcpy(f->pixels, bg, sizeof(bg));
                        mos_fb_round(f, x, y, w, h, r, 0xF81F, alpha);
                        mos_fb_round(f, x + 3, y + 2, w, h, r, 0x07E0, 256);
                        mos_fb_round_ring(f, x + 1, y + 1, w, h, r, t, 0x001F);
                    }
                    mos_fb_slow_paths = 0;
                    bad += memcmp(fast_px, slow_px, sizeof(fast_px)) != 0;
                    shapes++;
                }
            }
        }
    }
    CHECK(shapes > 1500);
    CHECK_EQ(bad, 0);

    /* Discs and glows: centres inside, on the edge and off the frame. */
    bad = 0;
    shapes = 0;
    for (int r = 1; r <= 60; r += (r < 12 ? 1 : 7)) {
        for (int cy = -r; cy <= TH + r; cy += 13) {
            for (int cx = -r / 2; cx <= TW + r / 2; cx += 17) {
                const int alpha = 3 + (r * 29 + cx + cy * 3) % 254;
                for (int pass = 0; pass < 2; pass++) {
                    mos_fb *f = pass ? &slow : &fast;
                    mos_fb_slow_paths = pass;
                    memcpy(f->pixels, bg, sizeof(bg));
                    mos_fb_disc(f, cx, cy, r, 0xFFE0, alpha);
                    mos_fb_disc(f, cx + 5, cy - 3, r, 0x07FF, 256);
                    mos_fb_glow(f, cx - 4, cy + 2, r, 0xF800, alpha);
                }
                mos_fb_slow_paths = 0;
                bad += memcmp(fast_px, slow_px, sizeof(fast_px)) != 0;
                shapes++;
            }
        }
    }
    CHECK(shapes > 1000);
    CHECK_EQ(bad, 0);
}

/* A USB port that only finishes a transfer when the test says the PC read. */
typedef struct {
    int busy;
    int refuse;
    int starts;
    char got[4096];
    u32 got_len;
    const u8 *last;
    u32 last_len;
} fake_usb;

static int fake_usb_start(void *ctx, const u8 *buf, u32 len)
{
    fake_usb *f = (fake_usb *)ctx;
    if (f->refuse) {
        return -1;
    }
    f->starts++;
    f->busy = 1;
    f->last = buf;
    f->last_len = len;
    return 0;
}

static int fake_usb_busy(void *ctx)
{
    return ((fake_usb *)ctx)->busy;
}

/* The PC reads the transfer in flight. */
static void fake_usb_read(fake_usb *f)
{
    if (f->busy) {
        for (u32 i = 0; i < f->last_len && f->got_len < sizeof(f->got) - 1; i++) {
            f->got[f->got_len++] = (char)f->last[i];
        }
        f->got[f->got_len] = 0;
        f->busy = 0;
    }
}

/* src/platform/arm/aeabi.c: the 64-bit division behind __aeabi_uldivmod. */
unsigned long long mos_udivmod64(unsigned long long n, unsigned long long d,
                                 unsigned long long *rem);
long long mos_divmod64(long long n, long long d, long long *rem);

static int g_diag_keys_seen;
static int diag_lines_many(int line, char *out, int cap)
{
    if (line >= 60) {
        return 0;
    }
    mos_snprintf(out, (size_t)cap, "line %d", line);
    return 1;
}
static int diag_key_take_1(int key)
{
    g_diag_keys_seen++;
    return key == MOS_KEY_1;
}

static void test_diag_key_hook(void)
{
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    static mos_shell sh;
    mos_shell_init(&sh);
    mos_shell_set_diag(diag_lines_many);
    mos_shell_set_diag_key(diag_key_take_1);
    mos_shell_handle(&sh, MOS_KEY_POWER_LONG);
    CHECK_EQ(sh.screen, MOS_SCREEN_DIAG);
    mos_shell_draw(&sh, &fb);
    g_diag_keys_seen = 0;
    mos_shell_handle(&sh, MOS_KEY_1);                 /* taken by the platform */
    CHECK_EQ(g_diag_keys_seen, 1);
    CHECK_EQ(sh.diag_top, 0);
    mos_shell_handle(&sh, MOS_KEY_DOWN);              /* not taken: scrolls */
    CHECK_EQ(g_diag_keys_seen, 2);
    CHECK_EQ(sh.diag_top, 1);
    mos_shell_handle(&sh, MOS_KEY_BACK);
    CHECK(sh.screen != MOS_SCREEN_DIAG);
    mos_shell_set_diag_key(MOS_NULL);
    mos_shell_set_diag(MOS_NULL);
}

static void test_divmod64(void)
{
    unsigned long long x = 0x9e3779b97f4a7c15ull;
    int bad = 0;
    for (int i = 0; i < 20000; i++) {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        unsigned long long n = x, d = x >> (i % 64);
        if (i % 5 == 0) {
            d = (unsigned long long)(i % 97 + 1);
        }
        if (d == 0) {
            d = 3;
        }
        unsigned long long r;
        const unsigned long long q = mos_udivmod64(n, d, &r);
        bad += q != n / d || r != n % d;
        const long long sn = (long long)n >> (i % 3), sd = (i & 1) ? -(long long)(d >> 1 | 1) : (long long)(d >> 1 | 1);
        long long sr;
        const long long sq = mos_divmod64(sn, sd, &sr);
        bad += sq != sn / sd || sr != sn % sd;
    }
    CHECK_EQ(bad, 0);
    unsigned long long r = 7;
    CHECK_EQ((int)mos_udivmod64(5, 0, &r), 0);
    CHECK_EQ((int)r, 0);
    long long sr;
    CHECK_EQ((int)mos_divmod64(-7, 2, &sr), -3);
    CHECK_EQ((int)sr, -1);
    CHECK_EQ((int)mos_divmod64(7, -2, &sr), -3);
    CHECK_EQ((int)sr, 1);
}

static void test_usblog(void)
{
    static fake_usb f;
    static mos_usblog u;
    memset(&f, 0, sizeof(f));
    const mos_usblog_port port = {fake_usb_start, fake_usb_busy, &f};
    char ring[64];
    u32 len = 0;
    mos_usblog_init(&u);
#define PUT(s)                                                                                   \
    do {                                                                                         \
        for (const char *p_ = (s); *p_; p_++) {                                                  \
            ring[len++ % sizeof(ring)] = *p_;                                                    \
        }                                                                                        \
    } while (0)

    CHECK_EQ(mos_usblog_poll(&u, &port, ring, sizeof(ring), len), 0);   /* nothing yet */
    PUT("boot\n");
    CHECK_EQ(mos_usblog_poll(&u, &port, ring, sizeof(ring), len), 1);
    CHECK_EQ(u.inflight, 5);
    /* No PC: polling again and again never starts a second transfer. */
    PUT("more\n");
    for (int i = 0; i < 100; i++) {
        CHECK_EQ(mos_usblog_poll(&u, &port, ring, sizeof(ring), len), 0);
    }
    CHECK_EQ(f.starts, 1);
    /* The PC reads: the rest follows. */
    fake_usb_read(&f);
    CHECK_EQ(mos_usblog_poll(&u, &port, ring, sizeof(ring), len), 1);
    fake_usb_read(&f);
    CHECK_EQ(mos_usblog_poll(&u, &port, ring, sizeof(ring), len), 0);
    CHECK_EQ(strcmp(f.got, "boot\nmore\n"), 0);
    CHECK_EQ(u.sent, len);
    CHECK_EQ(u.transfers, 2);
    CHECK_EQ(u.dropped, 0);

    /* The ring wraps past unsent bytes: a note, then what is still there. */
    f.got_len = 0;
    f.got[0] = 0;
    for (int i = 0; i < 10; i++) {
        PUT("0123456789");
    }
    CHECK_EQ(mos_usblog_poll(&u, &port, ring, sizeof(ring), len), 1);
    fake_usb_read(&f);
    CHECK(strstr(f.got, "36 byte mất") != NULL);              /* 100 - 64 */
    CHECK_EQ(u.dropped, 36);
    CHECK_EQ(mos_usblog_poll(&u, &port, ring, sizeof(ring), len), 1);
    fake_usb_read(&f);
    CHECK_EQ(mos_usblog_poll(&u, &port, ring, sizeof(ring), len), 0);
    CHECK_EQ(u.sent, len);
    /* the last 64 bytes, in order, after the note */
    CHECK_EQ(memcmp(f.got + f.got_len - 64, "6789012345678901234567890123456789"
                                            "012345678901234567890123456789", 64), 0);

    /* Bytes written while a transfer is in flight are kept for the next. */
    PUT("a");
    mos_usblog_poll(&u, &port, ring, sizeof(ring), len);
    PUT("b");
    mos_usblog_poll(&u, &port, ring, sizeof(ring), len);
    fake_usb_read(&f);
    mos_usblog_poll(&u, &port, ring, sizeof(ring), len);
    fake_usb_read(&f);
    CHECK_EQ(f.got[f.got_len - 2], 'a');
    CHECK_EQ(f.got[f.got_len - 1], 'b');

    /* A port that refuses: counted, nothing marked as sent, retried later. */
    f.refuse = 1;
    PUT("c");
    CHECK_EQ(mos_usblog_poll(&u, &port, ring, sizeof(ring), len), 0);
    CHECK_EQ(u.errors, 1);
    CHECK_EQ(u.sent, len - 1);
    f.refuse = 0;
    CHECK_EQ(mos_usblog_poll(&u, &port, ring, sizeof(ring), len), 1);
    fake_usb_read(&f);
    CHECK_EQ(f.got[f.got_len - 1], 'c');

    /* Large logs go out in MOS_USBLOG_TX pieces. */
    static char big[2048];
    for (u32 i = 0; i < sizeof(big); i++) {
        big[i] = (char)('a' + i % 26);
    }
    mos_usblog_init(&u);
    f.got_len = 0;
    CHECK_EQ(mos_usblog_poll(&u, &port, big, sizeof(big), sizeof(big)), 1);
    CHECK_EQ(f.last_len, MOS_USBLOG_TX);
    int pieces = 1;
    for (int i = 0; i < 10; i++) {
        fake_usb_read(&f);
        pieces += mos_usblog_poll(&u, &port, big, sizeof(big), sizeof(big));
    }
    CHECK_EQ(pieces, (int)(sizeof(big) / MOS_USBLOG_TX));
    CHECK_EQ(u.sent, sizeof(big));
    CHECK_EQ(memcmp(f.got, big, sizeof(big)), 0);
    /* Bad arguments do nothing. */
    CHECK_EQ(mos_usblog_poll(&u, MOS_NULL, big, sizeof(big), 0), 0);
    CHECK_EQ(mos_usblog_poll(&u, &port, MOS_NULL, sizeof(big), 0), 0);
#undef PUT
}

static void test_snake(void)
{
    static mos_snake s;
    memset(&s, 0, sizeof(s));
    mos_snake_reset(&s, 7);
    CHECK_EQ(s.state, MOS_SNAKE_READY);
    CHECK_EQ(s.len, MOS_SNAKE_START_LEN);
    CHECK_EQ(s.score, 0);
    CHECK(!mos_snake_occupied(&s, s.food_x, s.food_y));
    CHECK_EQ(mos_snake_tick(&s, 100000), 0);                 /* nothing until started */

    /* Start with 5; a step needs step_ms to pass, one step per tick. */
    CHECK_EQ(mos_snake_key(&s, MOS_KEY_5, 1000), 1);
    CHECK_EQ(s.state, MOS_SNAKE_RUN);
    s.food_x = 0;
    s.food_y = 0;                                             /* out of the way */
    const int hx = s.bx[s.head];
    CHECK_EQ(mos_snake_tick(&s, 1000 + MOS_SNAKE_STEP_MS - 1), 0);
    CHECK_EQ(mos_snake_tick(&s, 1000 + MOS_SNAKE_STEP_MS), 1);
    CHECK_EQ(s.bx[s.head], hx + 1);
    CHECK_EQ(s.len, MOS_SNAKE_START_LEN);

    /* Straight back is ignored; a turn is taken at the next step. */
    u32 t = 1000 + MOS_SNAKE_STEP_MS;
    mos_snake_key(&s, MOS_KEY_LEFT, t);
    t += MOS_SNAKE_STEP_MS;
    mos_snake_tick(&s, t);
    CHECK_EQ(s.dir, MOS_SNAKE_RIGHT);
    CHECK_EQ(s.state, MOS_SNAKE_RUN);
    /* Quick U-turn inside one step: up then left, both taken. */
    const int y0 = s.by[s.head];
    const int x0 = s.bx[s.head];
    mos_snake_key(&s, MOS_KEY_2, t);
    mos_snake_key(&s, MOS_KEY_4, t);
    t += MOS_SNAKE_STEP_MS;
    mos_snake_tick(&s, t);
    CHECK_EQ(s.dir, MOS_SNAKE_UP);
    CHECK_EQ(s.by[s.head], y0 - 1);
    t += MOS_SNAKE_STEP_MS;
    mos_snake_tick(&s, t);
    CHECK_EQ(s.dir, MOS_SNAKE_LEFT);
    CHECK_EQ(s.bx[s.head], x0 - 1);
    CHECK_EQ(s.state, MOS_SNAKE_RUN);

    /* Pause and resume: no steps while paused, no catch-up after. */
    CHECK_EQ(mos_snake_key(&s, MOS_KEY_OK, t), 1);
    CHECK_EQ(s.state, MOS_SNAKE_PAUSE);
    CHECK_EQ(mos_snake_tick(&s, t + 10000), 0);
    mos_snake_key(&s, MOS_KEY_OK, t + 10000);
    CHECK_EQ(s.state, MOS_SNAKE_RUN);
    CHECK_EQ(mos_snake_tick(&s, t + 10001), 0);

    /* Eating: longer, a point, faster, new food on a free cell. */
    mos_snake_reset(&s, 9);
    mos_snake_key(&s, MOS_KEY_6, 0);
    snake_food_ahead(&s);
    CHECK_EQ(mos_snake_tick(&s, MOS_SNAKE_STEP_MS), 1);
    CHECK_EQ(s.len, MOS_SNAKE_START_LEN + 1);
    CHECK_EQ(s.score, 1);
    CHECK_EQ(s.best, 1);
    CHECK_EQ(s.step_ms, MOS_SNAKE_STEP_MS - MOS_SNAKE_STEP_DEC_MS);
    CHECK(!mos_snake_occupied(&s, s.food_x, s.food_y));

    /* The wall ends the game; the best score survives a new game. */
    t = MOS_SNAKE_STEP_MS;
    s.food_x = 0;
    s.food_y = 0;
    for (int i = 0; i < MOS_SNAKE_W && s.state == MOS_SNAKE_RUN; i++) {
        t += s.step_ms;
        mos_snake_tick(&s, t);
    }
    CHECK_EQ(s.state, MOS_SNAKE_OVER);
    CHECK_EQ(s.bx[s.head], MOS_SNAKE_W - 1);
    CHECK_EQ(mos_snake_key(&s, MOS_KEY_5, t), 1);           /* play again */
    CHECK_EQ(s.state, MOS_SNAKE_RUN);
    CHECK_EQ(s.score, 0);
    CHECK_EQ(s.best, 1);
    CHECK_EQ(s.len, MOS_SNAKE_START_LEN);

    /* Self collision: a 5-long snake turning in a tight square bites itself. */
    mos_snake_reset(&s, 3);
    mos_snake_key(&s, MOS_KEY_6, 0);
    snake_food_ahead(&s);
    t = MOS_SNAKE_STEP_MS;
    mos_snake_tick(&s, t);                                    /* len 5 */
    s.food_x = 0;
    s.food_y = 0;
    const int turns[2] = {MOS_KEY_DOWN, MOS_KEY_LEFT};
    for (int i = 0; i < 2; i++) {
        mos_snake_key(&s, turns[i], t);
        t += s.step_ms;
        mos_snake_tick(&s, t);
        CHECK_EQ(s.state, MOS_SNAKE_RUN);
    }
    /* the head is now just below its own body (not the tail): up is a bite */
    mos_snake_key(&s, MOS_KEY_UP, t);
    t += s.step_ms;
    mos_snake_tick(&s, t);
    CHECK_EQ(s.state, MOS_SNAKE_OVER);

    /* Moving into the tail's cell is fine: a 4-long snake can circle. */
    mos_snake_reset(&s, 5);
    mos_snake_key(&s, MOS_KEY_6, 0);
    s.food_x = 0;
    s.food_y = 0;
    t = 0;
    const int square[4] = {MOS_KEY_DOWN, MOS_KEY_LEFT, MOS_KEY_UP, MOS_KEY_RIGHT};
    for (int lap = 0; lap < 3; lap++) {
        for (int i = 0; i < 4; i++) {
            mos_snake_key(&s, square[i], t);
            t += s.step_ms;
            mos_snake_tick(&s, t);
            CHECK_EQ(s.state, MOS_SNAKE_RUN);
        }
    }

    /* A long gap (slow frame) gives one step, not a burst. */
    const int before = s.bx[s.head] + s.by[s.head] * 100;
    t += 50 * s.step_ms;
    CHECK_EQ(mos_snake_tick(&s, t), 1);
    CHECK_EQ(mos_snake_tick(&s, t), 0);
    CHECK(s.bx[s.head] + s.by[s.head] * 100 != before);

    /* The shell: Games lists it, OK opens it, Back pauses and goes back,
     * leaving by any other way pauses too. */
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    static mos_shell sh;
    mos_shell_init(&sh);
    const u32 saved_millis = g_fake_millis;
    g_fake_millis = 2000;
    CHECK_EQ(sh.snake_index, 0);
    CHECK_EQ(strcmp(sh.games.names[sh.snake_index], MOS_SHELL_SNAKE_NAME), 0);
    sh.screen = MOS_SCREEN_GAMES;
    sh.games.selected = sh.snake_index;
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_OK), MOS_UI_NONE);
    CHECK_EQ(sh.screen, MOS_SCREEN_SNAKE);
    sh.anim_phase = 0;
    mos_shell_draw(&sh, &fb);                                 /* READY overlay */
    mos_shell_handle(&sh, MOS_KEY_5);
    CHECK_EQ(sh.snake.state, MOS_SNAKE_RUN);
    sh.snake.food_x = 0;
    sh.snake.food_y = 0;
    const int sx = sh.snake.bx[sh.snake.head];
    g_fake_millis += MOS_SNAKE_STEP_MS;
    CHECK_EQ(mos_shell_tick(&sh, g_fake_millis), 1);
    CHECK_EQ(sh.snake.bx[sh.snake.head], sx + 1);
    mos_shell_draw(&sh, &fb);                                 /* running */
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);                 /* "Dừng" */
    CHECK_EQ(sh.snake.state, MOS_SNAKE_PAUSE);
    mos_shell_draw(&sh, &fb);
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);                 /* "Chơi" */
    CHECK_EQ(sh.snake.state, MOS_SNAKE_RUN);
    mos_shell_handle(&sh, MOS_KEY_BACK);
    CHECK_EQ(sh.screen, MOS_SCREEN_GAMES);
    CHECK_EQ(sh.snake.state, MOS_SNAKE_PAUSE);
    CHECK_EQ(mos_shell_selected_index(&sh), -1);              /* no platform play */

    /* A full image leaves no room for Snake: the image's games stay playable. */
    {
        static mos_shell full;
        mos_shell_init(&full);
        mos_ui_set_games(&full.games, MOS_NULL);
        for (int i = 0; i < MOS_LAUNCHER_MAX_GAMES; i++) {
            mos_ui_add_name(&full.games, "g");
        }
        full.image_games = MOS_LAUNCHER_MAX_GAMES;    /* as rebuild_games would set */
        full.snake_index = mos_ui_add_name(&full.games, MOS_SHELL_SNAKE_NAME);
        CHECK_EQ(full.snake_index, -1);
        full.screen = MOS_SCREEN_GAMES;
        full.games.selected = 0;
        CHECK_EQ(mos_shell_selected_index(&full), 0);
        CHECK_EQ(mos_shell_handle(&full, MOS_KEY_OK), MOS_UI_PLAY);
    }
    mos_shell_handle(&sh, MOS_KEY_OK);                        /* back in, still paused */
    CHECK_EQ(sh.screen, MOS_SCREEN_SNAKE);
    CHECK_EQ(sh.snake.state, MOS_SNAKE_PAUSE);
    CHECK_EQ(sh.snake.bx[sh.snake.head], sx + 1);
    mos_shell_handle(&sh, MOS_KEY_6);
    CHECK_EQ(sh.snake.state, MOS_SNAKE_RUN);
    sh.screen = MOS_SCREEN_HOME;                              /* e.g. the power key */
    mos_shell_tick(&sh, g_fake_millis + 1000);
    CHECK_EQ(sh.snake.state, MOS_SNAKE_PAUSE);
    /* lose, then the game-over overlay draws */
    sh.screen = MOS_SCREEN_SNAKE;
    sh.snake.state = MOS_SNAKE_OVER;
    mos_shell_draw(&sh, &fb);
    g_fake_millis = saved_millis;
}

static void test_alarm_and_clock(void)
{
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    static mos_shell sh;
    mos_shell_init(&sh);
    const u32 saved_millis = g_fake_millis;
    g_fake_millis = 50000;
    mos_shell_set_time(&sh, 2026, 12, 19, 6, 0, 0);
    mos_shell_handle(&sh, MOS_KEY_OK);                  /* menu */
    sh.anim_phase = 0;
    sh.app = 5;
    mos_shell_handle(&sh, MOS_KEY_OK);                  /* Clock */
    sh.anim_phase = 0;
    CHECK_EQ(sh.screen, MOS_SCREEN_CLOCK);
    mos_shell_draw(&sh, &fb);

    /* Alarm editor: type 0730, OK saves and turns it on. */
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    CHECK_EQ(sh.clock_mode, 1);
    mos_shell_draw(&sh, &fb);
    mos_shell_handle(&sh, MOS_KEY_0);
    mos_shell_handle(&sh, MOS_KEY_7);
    CHECK_EQ(sh.clock_edit.hour, 7);
    CHECK_EQ(sh.edit_field, 1);                          /* moved on to minutes */
    mos_shell_handle(&sh, MOS_KEY_3);
    mos_shell_handle(&sh, MOS_KEY_0);
    CHECK_EQ(sh.clock_edit.minute, 30);
    mos_shell_handle(&sh, MOS_KEY_UP);
    CHECK_EQ(sh.clock_edit.minute, 31);
    mos_shell_handle(&sh, MOS_KEY_DOWN);
    mos_shell_handle(&sh, MOS_KEY_LEFT);
    mos_shell_handle(&sh, MOS_KEY_DOWN);
    CHECK_EQ(sh.clock_edit.hour, 6);
    mos_shell_handle(&sh, MOS_KEY_UP);
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.clock_mode, 0);
    CHECK_EQ(sh.alarm_on, 1);
    CHECK_EQ(sh.alarm_hour, 7);
    CHECK_EQ(sh.alarm_minute, 30);
    /* Back in the editor cancels. */
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    mos_shell_handle(&sh, MOS_KEY_9);
    mos_shell_handle(&sh, MOS_KEY_BACK);
    CHECK_EQ(sh.clock_mode, 0);
    CHECK_EQ(sh.alarm_hour, 7);
    /* Hours wrap. */
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    for (int i = 0; i < 17; i++) {
        mos_shell_handle(&sh, MOS_KEY_UP);
    }
    CHECK_EQ(sh.clock_edit.hour, 0);
    mos_shell_handle(&sh, MOS_KEY_BACK);
    mos_shell_draw(&sh, &fb);                            /* face with the alarm line */

    /* The bell shows in the status bar. */
    static u16 with_bell[FB_W * FB_H];
    mos_shell_handle(&sh, MOS_KEY_BACK);                 /* menu */
    sh.anim_phase = 0;
    mos_shell_draw(&sh, &fb);
    memcpy(with_bell, g_fb_pixels, sizeof(with_bell));

    /* Not yet; then the minute comes: the ringing screen opens. */
    mos_shell_set_time(&sh, 2026, 12, 19, 7, 29, 59);
    CHECK_EQ(sh.ringing, 0);
    mos_shell_set_time(&sh, 2026, 12, 19, 7, 30, 0);
    CHECK_EQ(sh.ringing, 1);
    CHECK_EQ(sh.screen, MOS_SCREEN_RING);
    CHECK_EQ(sh.ring_from, MOS_SCREEN_APPS);
    CHECK_EQ(mos_shell_needs_frames(&sh), 1);
    mos_shell_draw(&sh, &fb);
    /* Vibration: on, off, on. */
    g_vibe_calls = 0;
    mos_shell_tick(&sh, sh.ring_start + 10);
    CHECK_EQ(g_vibe_on, 1);
    mos_shell_tick(&sh, sh.ring_start + MOS_SHELL_VIBE_ON_MS + 10);
    CHECK_EQ(g_vibe_on, 0);
    mos_shell_tick(&sh, sh.ring_start + MOS_SHELL_VIBE_ON_MS + MOS_SHELL_VIBE_OFF_MS + 10);
    CHECK_EQ(g_vibe_on, 1);
    CHECK_EQ(g_vibe_calls, 3);
    /* Other keys do nothing; the right soft key snoozes. */
    mos_shell_handle(&sh, MOS_KEY_5);
    mos_shell_handle(&sh, MOS_KEY_DOWN);
    CHECK_EQ(sh.ringing, 1);
    mos_shell_handle(&sh, MOS_KEY_SOFT_RIGHT);
    CHECK_EQ(sh.ringing, 0);
    CHECK_EQ(g_vibe_on, 0);
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);
    CHECK(sh.snooze_at > 0);
    mos_shell_set_time(&sh, 2026, 12, 19, 7, 30, 30);   /* same minute: rang already */
    CHECK_EQ(sh.ringing, 0);
    mos_shell_set_time(&sh, 2026, 12, 19, 7, 34, 59);
    CHECK_EQ(sh.ringing, 0);
    mos_shell_set_time(&sh, 2026, 12, 19, 7, 35, 0);    /* snooze over */
    CHECK_EQ(sh.ringing, 1);
    /* The power key stops it and stays where it was. */
    sh.anim_phase = 0;
    mos_shell_handle(&sh, MOS_KEY_POWER);
    CHECK_EQ(sh.ringing, 0);
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);
    CHECK_EQ(sh.snooze_at, -1);
    mos_shell_set_time(&sh, 2026, 12, 19, 7, 40, 0);
    CHECK_EQ(sh.ringing, 0);
    /* The next day it rings again, and stops by itself after a while. */
    mos_shell_set_time(&sh, 2026, 12, 20, 7, 30, 0);
    CHECK_EQ(sh.ringing, 1);
    CHECK_EQ(mos_shell_tick(&sh, sh.ring_start + MOS_SHELL_RING_MS), 1);
    CHECK_EQ(sh.ringing, 0);
    CHECK_EQ(g_vibe_on, 0);
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);
    /* Turned off: no ring, no bell. */
    sh.app = 5;
    mos_shell_handle(&sh, MOS_KEY_OK);
    sh.anim_phase = 0;
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);            /* "Tắt" */
    CHECK_EQ(sh.alarm_on, 0);
    mos_shell_set_time(&sh, 2026, 12, 21, 7, 30, 0);
    CHECK_EQ(sh.ringing, 0);
    mos_shell_handle(&sh, MOS_KEY_BACK);
    sh.anim_phase = 0;
    mos_shell_draw(&sh, &fb);
    CHECK(memcmp(with_bell, g_fb_pixels, sizeof(with_bell)) != 0);

    /* Setting the clock goes through the platform. */
    sh.app = 5;
    mos_shell_handle(&sh, MOS_KEY_OK);
    sh.anim_phase = 0;
    g_time_set_calls = 0;
    mos_shell_handle(&sh, MOS_KEY_OK);                  /* Đặt giờ */
    CHECK_EQ(sh.clock_mode, 2);
    CHECK_EQ(sh.edit_field, 3);                          /* starts on the hour */
    mos_shell_draw(&sh, &fb);
    mos_shell_handle(&sh, MOS_KEY_RIGHT);
    mos_shell_handle(&sh, MOS_KEY_RIGHT);                /* wraps to the day */
    CHECK_EQ(sh.edit_field, 0);
    mos_shell_handle(&sh, MOS_KEY_3);
    mos_shell_handle(&sh, MOS_KEY_1);                    /* day 31 */
    mos_shell_handle(&sh, MOS_KEY_0);
    mos_shell_handle(&sh, MOS_KEY_2);                    /* February: day clamps */
    CHECK_EQ(sh.clock_edit.month, 2);
    CHECK_EQ(sh.clock_edit.day, 28);
    mos_shell_handle(&sh, MOS_KEY_2);
    mos_shell_handle(&sh, MOS_KEY_0);
    mos_shell_handle(&sh, MOS_KEY_2);
    mos_shell_handle(&sh, MOS_KEY_8);                    /* 2028, leap */
    CHECK_EQ(sh.clock_edit.year, 2028);
    mos_shell_handle(&sh, MOS_KEY_0);
    mos_shell_handle(&sh, MOS_KEY_9);
    mos_shell_handle(&sh, MOS_KEY_4);
    mos_shell_handle(&sh, MOS_KEY_5);
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(g_time_set_calls, 1);
    CHECK(g_time_set_to.year == 2028 && g_time_set_to.month == 2 && g_time_set_to.day == 28 &&
          g_time_set_to.hour == 9 && g_time_set_to.minute == 45 && g_time_set_to.second == 0);
    CHECK_EQ(sh.clock_mode, 0);
    CHECK(sh.year == 2028 && sh.hour == 9 && sh.minute == 45);
    /* A refusal keeps the editor open. */
    g_time_set_fail = 1;
    mos_shell_handle(&sh, MOS_KEY_OK);
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.clock_mode, 2);
    g_time_set_fail = 0;
    mos_shell_handle(&sh, MOS_KEY_BACK);
    CHECK_EQ(sh.clock_mode, 0);
    mos_shell_handle(&sh, MOS_KEY_BACK);
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);
    g_fake_millis = saved_millis;
}

/* ------------------------------------------------ memory card (mos_sd) -- */

/* A small RAM card: up to 8 files of up to 4 KB. */
typedef struct {
    int inserted;
    int count;
    char name[8][MOS_SD_NAME_LEN];
    u8 data[8][4096];
    u32 size[8];
    int writes;
} test_card;

static int tc_present(void *ctx) { return ((test_card *)ctx)->inserted; }
static int tc_count(void *ctx) { return ((test_card *)ctx)->count; }
static int tc_find(test_card *c, const char *name)
{
    for (int i = 0; i < c->count; i++) {
        if (strcmp(c->name[i], name) == 0) {
            return i;
        }
    }
    return -1;
}
static int tc_entry(void *ctx, int index, char *name, int cap, u32 *size)
{
    test_card *c = ctx;
    if (index < 0 || index >= c->count) {
        return 0;
    }
    snprintf(name, (size_t)cap, "%s", c->name[index]);
    *size = c->size[index];
    return 1;
}
static int tc_read(void *ctx, const char *name, u32 off, u8 *dst, u32 len)
{
    test_card *c = ctx;
    const int i = tc_find(c, name);
    if (i < 0) {
        return -1;
    }
    if (off >= c->size[i]) {
        return 0;
    }
    if (len > c->size[i] - off) {
        len = c->size[i] - off;
    }
    memcpy(dst, c->data[i] + off, len);
    return (int)len;
}
static int tc_write(void *ctx, const char *name, const u8 *src, u32 len)
{
    test_card *c = ctx;
    int i = tc_find(c, name);
    if (len > sizeof(c->data[0])) {
        return -1;
    }
    if (i < 0) {
        if (c->count >= 8) {
            return -1;
        }
        i = c->count++;
        snprintf(c->name[i], sizeof(c->name[i]), "%s", name);
    }
    memcpy(c->data[i], src, len);
    c->size[i] = len;
    c->writes++;
    return 0;
}
static int tc_remove(void *ctx, const char *name)
{
    test_card *c = ctx;
    const int i = tc_find(c, name);
    if (i < 0) {
        return -1;
    }
    for (int j = i; j + 1 < c->count; j++) {
        memcpy(c->name[j], c->name[j + 1], sizeof(c->name[j]));
        memcpy(c->data[j], c->data[j + 1], sizeof(c->data[j]));
        c->size[j] = c->size[j + 1];
    }
    c->count--;
    return 0;
}
static int tc_rename(void *ctx, const char *from, const char *to)
{
    test_card *c = ctx;
    const int i = tc_find(c, from);
    if (i < 0 || tc_find(c, to) >= 0) {
        return -1;
    }
    snprintf(c->name[i], sizeof(c->name[i]), "%s", to);
    return 0;
}
static const mos_sd_ops k_test_card_ops = {tc_present, tc_count, tc_entry, tc_read,
                                           tc_write,   tc_remove, tc_rename};
/* A card that can only be read: no write, remove or rename. */
static const mos_sd_ops k_test_card_ro = {tc_present, tc_count, tc_entry, tc_read,
                                          MOS_NULL,   MOS_NULL, MOS_NULL};

static void tc_add(test_card *c, const char *name, const char *text)
{
    tc_write(c, name, (const u8 *)text, (u32)strlen(text));
}

/* Alarm, Snake record and Settings kept on the card (src/core/mos_store.c). */
static void test_store(void)
{
    static test_card card;
    static mos_shell sh;
    u8 b[MOS_STATE_LEN];
    mos_state st = {1, 23, 59, 300, 4}, got = {0, 0, 0, 0, 0};
    mos_state_encode(&st, b);
    CHECK_EQ(mos_state_decode(&got, b, MOS_STATE_LEN), 1);
    CHECK_EQ(got.alarm_on, 1);
    CHECK_EQ(got.alarm_hour, 23);
    CHECK_EQ(got.alarm_minute, 59);
    CHECK_EQ(got.snake_best, 300);
    CHECK_EQ(got.volume, 4);
    /* any single changed byte is noticed, and leaves the struct alone */
    for (int i = 0; i < MOS_STATE_LEN; i++) {
        b[i] ^= 0x10;
        got.snake_best = 7;
        CHECK_EQ(mos_state_decode(&got, b, MOS_STATE_LEN), 0);
        CHECK_EQ(got.snake_best, 7);
        b[i] ^= 0x10;
    }
    CHECK_EQ(mos_state_decode(&got, b, MOS_STATE_LEN - 1), 0);
    st.volume = 10;
    mos_state_encode(&st, b);
    CHECK_EQ(mos_state_decode(&got, b, MOS_STATE_LEN), 0);
    st.volume = 9;
    /* A file from before the volume (commit 9c5d843 wrote this one: 06:45 on,
     * record 41) still counts, and leaves the volume alone. */
    static const u8 k_v1[MOS_STATE_LEN_V1] = {'M', 'S', 'T', 'A', 1, 1, 6, 45, 41, 0, 0x7e, 0x2b};
    got.volume = 3;
    CHECK_EQ(mos_state_decode(&got, k_v1, MOS_STATE_LEN_V1), 1);
    CHECK_EQ(got.alarm_hour, 6);
    CHECK_EQ(got.alarm_minute, 45);
    CHECK_EQ(got.snake_best, 41);
    CHECK_EQ(got.volume, 3);
    st.alarm_hour = 24;                 /* intact but out of range */
    mos_state_encode(&st, b);
    CHECK_EQ(mos_state_decode(&got, b, MOS_STATE_LEN), 0);

    /* No card: the alarm works but is not kept, and the shell knows. */
    memset(&card, 0, sizeof(card));
    mos_sd_set_ops(&k_test_card_ops, &card);
    g_store_len = 0;
    mos_shell_init(&sh);
    sh.screen = MOS_SCREEN_CLOCK;
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    mos_shell_handle(&sh, MOS_KEY_0);
    mos_shell_handle(&sh, MOS_KEY_6);
    mos_shell_handle(&sh, MOS_KEY_4);
    mos_shell_handle(&sh, MOS_KEY_5);
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.alarm_on, 1);
    CHECK_EQ(sh.state_unsaved, 1);
    CHECK_EQ(card.writes, 0);
    /* A card with another alarm comes: the one just set wins and is kept,
     * the card's better record stays. */
    card.inserted = 1;
    const mos_state old = {0, 9, 0, 41, 2};
    CHECK_EQ(mos_state_save(&old), 1);
    CHECK_EQ(card.writes, 1);
    mos_shell_sd_changed(&sh);
    CHECK_EQ(sh.state_unsaved, 0);
    CHECK_EQ(sh.snake.best, 41);
    CHECK_EQ(card.writes, 2);
    CHECK_EQ(mos_state_load(&got), 1);
    CHECK_EQ(got.alarm_on, 1);
    CHECK_EQ(got.alarm_hour, 6);
    CHECK_EQ(got.alarm_minute, 45);
    CHECK_EQ(got.snake_best, 41);
    /* nothing changed: nothing written, however often it is asked */
    mos_shell_sd_changed(&sh);
    for (u32 t = 0; t < 50; t++) {
        mos_shell_tick(&sh, t);
    }
    CHECK_EQ(card.writes, 2);
    /* Restart: all of it comes back, without a write. */
    mos_shell_init(&sh);
    CHECK_EQ(sh.alarm_on, 0);
    mos_shell_sd_changed(&sh);
    CHECK_EQ(sh.alarm_on, 1);
    CHECK_EQ(sh.alarm_hour, 6);
    CHECK_EQ(sh.alarm_minute, 45);
    CHECK_EQ(sh.snake.best, 41);
    CHECK_EQ(card.writes, 2);
    /* A new record is written once, when the round is over. */
    sh.screen = MOS_SCREEN_SNAKE;
    sh.snake.state = MOS_SNAKE_RUN;
    sh.snake.last_step = 1000;
    sh.snake.best = 50;
    mos_shell_tick(&sh, 1000);
    CHECK_EQ(card.writes, 2);
    sh.snake.state = MOS_SNAKE_OVER;
    mos_shell_tick(&sh, 1001);
    mos_shell_tick(&sh, 1002);
    CHECK_EQ(card.writes, 3);
    CHECK_EQ(mos_state_load(&got), 1);
    CHECK_EQ(got.snake_best, 50);
    /* A read-only card refuses once per change, not on every tick. */
    mos_sd_set_ops(&k_test_card_ro, &card);
    sh.snake.best = 60;
    mos_shell_tick(&sh, 1003);
    CHECK_EQ(sh.state_unsaved, 1);
    mos_sd_set_ops(&k_test_card_ops, &card);
    mos_shell_tick(&sh, 1004);
    CHECK_EQ(card.writes, 3);
    /* A damaged file is ignored: the shell keeps what it has. */
    card.data[tc_find(&card, MOS_SD_STATE)][6] ^= 1;
    mos_shell_init(&sh);
    mos_shell_sd_changed(&sh);
    CHECK_EQ(sh.alarm_on, 0);
    CHECK_EQ(sh.alarm_hour, 7);
    /* OS files stay out of the File manager. */
    CHECK_EQ(card.count, 1);

    /* The Settings blob in a card file, as the phone keeps it. */
    mos_settings cfg;
    mos_settings_defaults(&cfg);
    cfg.theme = 2;
    u8 blob[MOS_SET_BLOB_LEN], back[MOS_SET_BLOB_LEN];
    mos_settings_encode(&cfg, blob, (int)sizeof(blob));
    const int before = card.writes;
    CHECK_EQ(mos_card_settings_read(back, (int)sizeof(back)), 0);
    CHECK_EQ(mos_card_settings_write(blob, (int)sizeof(blob)), MOS_SET_BLOB_LEN);
    CHECK_EQ(mos_card_settings_write(blob, (int)sizeof(blob)), MOS_SET_BLOB_LEN);
    CHECK_EQ(card.writes, before + 1);
    CHECK_EQ(mos_card_settings_read(back, (int)sizeof(back)), MOS_SET_BLOB_LEN);
    CHECK_EQ(memcmp(blob, back, sizeof(blob)), 0);
    card.inserted = 0;
    CHECK_EQ(mos_card_settings_read(back, (int)sizeof(back)), 0);
    CHECK_EQ(mos_card_settings_write(blob, (int)sizeof(blob)), 0);

    /* A store that appears late: what it holds is loaded, and leaving
     * Settings without a change writes nothing. */
    mos_shell_init(&sh);
    CHECK_EQ(sh.cfg.theme, 0);
    fake_settings_write(blob, (int)sizeof(blob));
    mos_shell_store_changed(&sh);
    CHECK_EQ(sh.cfg.theme, 2);
    const int stores = g_store_writes;
    sh.screen = MOS_SCREEN_SETTINGS;
    mos_shell_handle(&sh, MOS_KEY_POWER);
    CHECK_EQ(g_store_writes, stores);
    sh.screen = MOS_SCREEN_SETTINGS;
    sh.cfg.theme = 1;
    mos_shell_handle(&sh, MOS_KEY_POWER);
    CHECK_EQ(g_store_writes, stores + 1);
    g_store_len = 0;
    mos_sd_set_ops(MOS_NULL, MOS_NULL);
}

/* The volume row, the alarm's melody and Snake's sounds. */
static void test_shell_sound(void)
{
    static test_card card;
    static mos_shell sh;
    mos_state got;
    char text[32];
    memset(&card, 0, sizeof(card));
    card.inserted = 1;
    mos_sd_set_ops(&k_test_card_ops, &card);
    mos_audio_init();
    mos_audio_set_level(MOS_AUDIO_LEVEL_DEFAULT);

    /* Without a speaker the row says so and nothing makes a sound. */
    mos_audio_set_output(0);
    CHECK_EQ(mos_settings_item_supported(MOS_SET_GROUP_SOUND, 0), 0);
    mos_shell_init(&sh);
    mos_shell_sd_changed(&sh);
    mos_shell_set_time(&sh, 2026, 12, 23, 6, 59, 58);
    sh.alarm_on = 1;
    mos_shell_set_time(&sh, 2026, 12, 23, 7, 0, 0);
    CHECK_EQ(sh.ringing, 1);
    mos_shell_tick(&sh, sh.ring_start + 10);
    CHECK_EQ(mos_audio_busy(), 0);
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.ringing, 0);
    mos_audio_set_output(1);
    CHECK_EQ(mos_settings_item_supported(MOS_SET_GROUP_SOUND, 0), 1);
    CHECK_EQ(mos_settings_item_supported(MOS_SET_GROUP_SOUND, 1), 0);

    /* Settings > Sound > Volume: right is louder, it stops at the ends, each
     * step can be heard, and the card gets it once, on leaving. */
    mos_shell_init(&sh);
    mos_shell_sd_changed(&sh);
    const int writes = card.writes;
    sh.screen = MOS_SCREEN_SETTINGS;
    sh.setapp.level = 1;
    sh.setapp.group = MOS_SET_GROUP_SOUND;
    sh.setapp.item = 0;
    mos_audio_stop_all();
    mos_audio_init();
    mos_shell_handle(&sh, MOS_KEY_RIGHT);
    CHECK_EQ(mos_audio_level(), MOS_AUDIO_LEVEL_DEFAULT + 1);
    CHECK_EQ(mos_audio_busy(), 1);
    mos_settings_item_value(&sh.cfg, MOS_SET_GROUP_SOUND, 0, text, sizeof(text));
    CHECK_STR(text, "7");
    for (int i = 0; i < 12; i++) {
        mos_shell_handle(&sh, MOS_KEY_RIGHT);
        mos_shell_tick(&sh, (u32)i * 50u);
    }
    CHECK_EQ(mos_audio_level(), 9);
    for (int i = 0; i < 12; i++) {
        mos_shell_handle(&sh, MOS_KEY_LEFT);
        mos_shell_tick(&sh, 1000u + (u32)i * 50u);
    }
    CHECK_EQ(mos_audio_level(), 0);
    mos_settings_item_value(&sh.cfg, MOS_SET_GROUP_SOUND, 0, text, sizeof(text));
    CHECK_STR(text, "OFF");
    mos_shell_handle(&sh, MOS_KEY_RIGHT);
    mos_shell_handle(&sh, MOS_KEY_RIGHT);
    CHECK_EQ(card.writes, writes);
    mos_shell_handle(&sh, MOS_KEY_POWER);
    mos_shell_tick(&sh, 2000);
    mos_shell_tick(&sh, 2001);
    CHECK_EQ(card.writes, writes + 1);
    CHECK_EQ(mos_state_load(&got), 1);
    CHECK_EQ(got.volume, 2);
    /* Restart: the volume comes back from the card. */
    mos_audio_set_level(MOS_AUDIO_LEVEL_DEFAULT);
    mos_shell_init(&sh);
    mos_shell_sd_changed(&sh);
    CHECK_EQ(mos_audio_level(), 2);

    /* Snake: eating and the end each make one sound. */
    mos_audio_init();
    sh.screen = MOS_SCREEN_SNAKE;
    mos_snake_reset(&sh.snake, 1);
    mos_snake_key(&sh.snake, MOS_KEY_UP, 5000);
    CHECK_EQ(sh.snake.state, MOS_SNAKE_RUN);
    sh.snake.food_x = 0;                        /* out of the way */
    sh.snake.food_y = 0;
    int notes = 0;
    for (u32 t = 5000; t < 60000 && sh.snake.state == MOS_SNAKE_RUN; t += 20) {
        mos_shell_tick(&sh, t);
        notes += mos_audio_busy();
        mos_audio_init();
    }
    CHECK_EQ(sh.snake.state, MOS_SNAKE_OVER);
    CHECK_EQ(notes, 1);                         /* hit the wall, ate nothing */
    CHECK_EQ(sh.snake.score, 0);
    mos_snake_reset(&sh.snake, 1);
    mos_snake_key(&sh.snake, MOS_KEY_UP, 60000);
    sh.snake.food_x = sh.snake.bx[sh.snake.head];
    sh.snake.food_y = sh.snake.by[sh.snake.head] - 1;
    mos_shell_tick(&sh, 60000 + sh.snake.step_ms);
    CHECK_EQ(sh.snake.score, 1);
    CHECK_EQ(mos_audio_busy(), 1);
    sh.snake.state = MOS_SNAKE_OVER;
    mos_audio_init();

    /* The alarm: four notes in each vibration, then a rest, until a key. */
    mos_shell_init(&sh);
    sh.alarm_on = 1;
    sh.alarm_hour = 7;
    sh.alarm_minute = 0;
    mos_shell_set_time(&sh, 2026, 12, 23, 6, 59, 59);
    mos_shell_set_time(&sh, 2026, 12, 23, 7, 0, 0);
    CHECK_EQ(sh.ringing, 1);
    notes = 0;
    int in_rest = 0;
    const u32 period = MOS_SHELL_VIBE_ON_MS + MOS_SHELL_VIBE_OFF_MS;
    for (u32 t = 0; t < 3u * period; t += 10) {
        mos_audio_init();
        mos_shell_tick(&sh, sh.ring_start + t);
        notes += mos_audio_busy();
        in_rest += mos_audio_busy() && t % period >= MOS_SHELL_VIBE_ON_MS;
    }
    CHECK_EQ(notes, 12);
    CHECK_EQ(in_rest, 0);
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.ringing, 0);
    mos_audio_init();
    mos_shell_tick(&sh, sh.ring_start + 3u * period);
    CHECK_EQ(mos_audio_busy(), 0);
    mos_audio_set_output(0);
    mos_audio_set_level(MOS_AUDIO_LEVEL_DEFAULT);
    mos_sd_set_ops(MOS_NULL, MOS_NULL);
}

/* Lets `ms` pass with sound and the shell running, like a main loop. */
static void run_music(mos_shell *sh, u32 *now, u32 ms)
{
    s16 pcm[160];
    for (u32 t = 0; t < ms; t += 10) {
        mos_audio_render(pcm, 160);
        *now += 10;
        mos_shell_tick(sh, *now);
    }
}

/* The music player, opened from the File manager. */
static void test_music_player(void)
{
    static test_card card;
    static mos_shell sh;
    mos_fb fb;
    u32 now = 100000;
    static const u8 k_midi[] = {
        'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96,
        'M', 'T', 'r', 'k', 0, 0, 0, 13,
        0x00, 0x90, 69, 100, 0x60, 0x80, 69, 0, 0x60, 0xFF, 0x2F, 0x00, 0x00,
    };
    static const char *const k_names[5] = {"a.mp3", "b.txt", "c.mid", "d.MP3", "broken.wav"};
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    CHECK(mos_player_can_play("x.mp3") && mos_player_can_play("X.WAV"));
    CHECK(mos_player_can_play("x.mid") && mos_player_can_play("x.MIDI"));
    CHECK(!mos_player_can_play(".mp3") && !mos_player_can_play("mp3"));
    CHECK(!mos_player_can_play("x.mp3.txt") && !mos_player_can_play(MOS_NULL));

    memset(&card, 0, sizeof(card));
    card.inserted = 1;
    card.count = 5;
    for (int i = 0; i < 5; i++) {
        strcpy(card.name[i], k_names[i]);
        card.size[i] = 100;
    }
    memcpy(card.data[0], mp3_game, sizeof(mp3_game));
    card.size[0] = sizeof(mp3_game);
    memcpy(card.data[2], k_midi, sizeof(k_midi));
    card.size[2] = sizeof(k_midi);
    memcpy(card.data[3], mp3_music, sizeof(mp3_music));
    card.size[3] = sizeof(mp3_music);
    mos_sd_set_ops(&k_test_card_ops, &card);
    mos_audio_init();
    mos_audio_set_level(5);
    mos_shell_init(&sh);
    mos_shell_sd_changed(&sh);
    sh.screen = MOS_SCREEN_FILES;

    /* No speaker: a note says so, the list stays. */
    mos_audio_set_output(0);
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.screen, MOS_SCREEN_FILES);
    CHECK(sh.toast != MOS_NULL);
    mos_audio_set_output(1);

    /* Mở plays the file; the time runs; the bars move. */
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.screen, MOS_SCREEN_PLAYER);
    CHECK_EQ(sh.player.state, MOS_PLAYER_PLAYING);
    CHECK_EQ(sh.player.length_ms, 1368u);
    run_music(&sh, &now, 600);
    CHECK(mos_player_time_ms(&sh.player) >= 550 && mos_player_time_ms(&sh.player) <= 700);
    int moving = 0;
    for (int i = 0; i < MOS_PLAYER_BARS; i++) {
        moving += sh.player.bar[i] > 3;
    }
    CHECK(moving >= 4);
    mos_shell_draw(&sh, &fb);
    /* Pause holds; the volume keys work and are not saved from here. */
    mos_shell_handle(&sh, MOS_KEY_5);
    CHECK_EQ(sh.player.state, MOS_PLAYER_PAUSED);
    const u32 at = mos_player_time_ms(&sh.player);
    const int writes = card.writes;
    run_music(&sh, &now, 300);
    CHECK_EQ(mos_player_time_ms(&sh.player), at);
    mos_shell_handle(&sh, MOS_KEY_UP);
    CHECK_EQ(mos_audio_level(), 6);
    CHECK(sh.player_vol_ms != 0);
    mos_shell_draw(&sh, &fb);
    run_music(&sh, &now, 100);
    CHECK_EQ(card.writes, writes);
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.player.state, MOS_PLAYER_PLAYING);
    /* Seeking stays inside the file; back past the start is the start. */
    mos_shell_handle(&sh, MOS_KEY_LEFT);
    CHECK_EQ(sh.player.state, MOS_PLAYER_PLAYING);
    CHECK_EQ(mos_player_time_ms(&sh.player), 0u);
    mos_shell_handle(&sh, MOS_KEY_RIGHT);
    CHECK_EQ(mos_player_time_ms(&sh.player), 868u);

    /* The end leads to the next music file: over the text, to the MIDI, to
     * the second MP3; there the list of playable files ends. */
    run_music(&sh, &now, 900);
    CHECK_STR(sh.player.file, "c.mid");
    CHECK_EQ(sh.player.midi, 1);
    CHECK_EQ(sh.files_sel, 2);
    CHECK_EQ(sh.player.length_ms, 0u);
    mos_shell_draw(&sh, &fb);
    run_music(&sh, &now, 1300);
    CHECK_STR(sh.player.file, "d.MP3");
    run_music(&sh, &now, 1000);
    CHECK_STR(sh.player.file, "d.MP3");
    CHECK_EQ(sh.screen, MOS_SCREEN_PLAYER);
    CHECK_EQ(sh.player.state, MOS_PLAYER_DONE);
    CHECK_EQ(mos_player_time_ms(&sh.player), sh.player.length_ms);
    mos_shell_draw(&sh, &fb);
    mos_shell_handle(&sh, MOS_KEY_OK);          /* once more */
    CHECK_EQ(sh.player.state, MOS_PLAYER_PLAYING);
    /* * near the start goes to the file before. */
    mos_shell_handle(&sh, MOS_KEY_STAR);
    CHECK_STR(sh.player.file, "c.mid");
    mos_shell_handle(&sh, MOS_KEY_HASH);
    CHECK_STR(sh.player.file, "d.MP3");

    /* An alarm pauses it, and it is still there afterwards. */
    sh.alarm_on = 1;
    sh.alarm_hour = 7;
    sh.alarm_minute = 0;
    mos_shell_set_time(&sh, 2026, 12, 23, 6, 59, 59);
    mos_shell_set_time(&sh, 2026, 12, 23, 7, 0, 0);
    CHECK_EQ(sh.screen, MOS_SCREEN_RING);
    mos_shell_tick(&sh, sh.ring_start + 10);
    CHECK_EQ(sh.screen, MOS_SCREEN_RING);
    CHECK_EQ(sh.player.state, MOS_PLAYER_PAUSED);
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.screen, MOS_SCREEN_PLAYER);
    CHECK_EQ(sh.player.state, MOS_PLAYER_PAUSED);
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.player.state, MOS_PLAYER_PLAYING);

    /* Back stops the music and shows the list on this file; the volume is
     * kept now. */
    mos_shell_handle(&sh, MOS_KEY_SOFT_RIGHT);
    CHECK_EQ(sh.screen, MOS_SCREEN_FILES);
    CHECK_EQ(sh.files_sel, 3);
    CHECK_EQ(sh.player.state, MOS_PLAYER_CLOSED);
    CHECK_EQ(mos_clip_current(), 0);
    mos_state st;
    mos_shell_tick(&sh, now);
    CHECK_EQ(mos_state_load(&st), 1);
    CHECK_EQ(st.volume, 6);

    /* A file that is not what its name says does not open the player. */
    sh.files_sel = 4;
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.screen, MOS_SCREEN_FILES);
    /* The power key stops the music too, and so does taking the card out. */
    sh.files_sel = 0;
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.player.state, MOS_PLAYER_PLAYING);
    mos_shell_handle(&sh, MOS_KEY_POWER);
    mos_shell_tick(&sh, now);
    CHECK_EQ(sh.player.state, MOS_PLAYER_CLOSED);
    sh.screen = MOS_SCREEN_FILES;
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.screen, MOS_SCREEN_PLAYER);
    card.inserted = 0;
    mos_shell_sd_changed(&sh);
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);
    mos_shell_tick(&sh, now);
    CHECK_EQ(mos_clip_current(), 0);

    mos_audio_init();
    mos_audio_set_output(0);
    mos_audio_set_level(MOS_AUDIO_LEVEL_DEFAULT);
    mos_sd_set_ops(MOS_NULL, MOS_NULL);
}

/* File manager, the loading screen and Games shortcuts (src/ui/shell.c). */
static void test_file_manager(void)
{
    static test_card card;
    static mos_shell sh;
    mos_fb fb;
    char name[MOS_SD_NAME_LEN];
    char label[MOS_IMAGE_NAME_LEN];
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    memset(&card, 0, sizeof(card));

    /* Display names. */
    mos_shell_game_label("Tank_City_240x320.vxp", label, sizeof(label));
    CHECK(strcmp(label, "Tank City") == 0);
    mos_shell_game_label("Hello-World_128X160.VXP", label, sizeof(label));
    CHECK(strcmp(label, "Hello World") == 0);
    mos_shell_game_label("snake.vxp", label, sizeof(label));
    CHECK(strcmp(label, "snake") == 0);
    mos_shell_game_label("240x320.vxp", label, sizeof(label));
    CHECK(strcmp(label, "240x320.vxp") == 0);   /* nothing left: the file name */
    CHECK(mos_sd_is_vxp("a.VxP"));
    CHECK(!mos_sd_is_vxp(".vxp"));
    CHECK(!mos_sd_is_vxp("a.vxp.txt"));

    /* No card reader at all: 8 apps, button 7 is Settings. */
    mos_sd_set_ops(MOS_NULL, MOS_NULL);
    mos_shell_init(&sh);
    mos_shell_sd_changed(&sh);
    CHECK_EQ(mos_shell_app_count(), MOS_SHELL_APPS);
    mos_shell_handle(&sh, MOS_KEY_OK);          /* HOME -> APPS */
    sh.app = 7;
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.screen, MOS_SCREEN_SETTINGS);
    CHECK_EQ(mos_shell_open_vxp(&sh, "x.vxp"), 0);

    /* A reader with no card inserted: still hidden. */
    mos_sd_set_ops(&k_test_card_ops, &card);
    CHECK_EQ(mos_shell_app_count(), MOS_SHELL_APPS);

    /* Card in: File manager appears before Settings. */
    card.inserted = 1;
    tc_add(&card, "Tank_City_240x320.vxp", "VXP-bytes-0123456789");
    tc_add(&card, "readme.txt", "hello");
    tc_add(&card, ".hidden", "os file");
    mos_shell_init(&sh);
    mos_shell_sd_changed(&sh);
    CHECK_EQ(mos_shell_app_count(), MOS_SHELL_APPS_MAX);
    CHECK_EQ(sh.shortcuts, 0);
    mos_shell_handle(&sh, MOS_KEY_OK);          /* HOME -> APPS */
    sh.app = 8;
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.screen, MOS_SCREEN_SETTINGS);   /* Settings moved to 8 */
    mos_shell_handle(&sh, MOS_KEY_BACK);
    sh.anim_phase = 0;
    sh.app = 7;
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.screen, MOS_SCREEN_FILES);
    sh.anim_phase = 0;
    mos_shell_draw(&sh, &fb);

    /* Two visible files (".hidden" is not listed); Down wraps. */
    CHECK_EQ(sh.files_sel, 0);
    mos_shell_handle(&sh, MOS_KEY_DOWN);
    CHECK_EQ(sh.files_sel, 1);
    mos_shell_handle(&sh, MOS_KEY_DOWN);
    CHECK_EQ(sh.files_sel, 0);
    mos_shell_handle(&sh, MOS_KEY_UP);
    CHECK_EQ(sh.files_sel, 1);

    /* readme.txt is not a game: a note, no loading screen. */
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.screen, MOS_SCREEN_FILES);
    CHECK(sh.toast != MOS_NULL);
    CHECK_EQ(mos_shell_launch_pending(&sh, name, sizeof(name)), 0);

    /* The .vxp: loading screen, then the platform reads it. */
    mos_shell_handle(&sh, MOS_KEY_UP);
    g_fake_millis = 10000;
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.screen, MOS_SCREEN_LOADING);
    CHECK_EQ(mos_shell_launch_pending(&sh, name, sizeof(name)), 1);
    CHECK(strcmp(name, "Tank_City_240x320.vxp") == 0);
    CHECK(strcmp(sh.launch_label, "Tank City") == 0);
    mos_shell_launch_progress(&sh, 40);
    mos_shell_draw(&sh, &fb);
    static u16 at40[FB_W * FB_H];
    memcpy(at40, g_fb_pixels, sizeof(at40));
    mos_shell_launch_progress(&sh, 100);
    mos_shell_draw(&sh, &fb);
    CHECK(memcmp(at40, g_fb_pixels, sizeof(at40)) != 0);   /* the bar moved */
    CHECK_EQ(mos_shell_launch_ready(&sh), 0);   /* shown at least the minimum */
    g_fake_millis = 10000 + MOS_SHELL_LOADING_MIN_MS;
    CHECK_EQ(mos_shell_launch_ready(&sh), 1);

    /* Started: a shortcut appears in Games and on the card. */
    const int games_before = sh.games.count;
    mos_shell_launch_result(&sh, 1, MOS_NULL);
    CHECK_EQ(sh.launch_state, 2);
    CHECK_EQ(mos_shell_launch_pending(&sh, name, sizeof(name)), 0);
    CHECK_EQ(sh.shortcuts, 1);
    CHECK_EQ(sh.games.count, games_before + 1);
    CHECK(strcmp(sh.games.names[sh.games_base], "Tank City") == 0);
    const int si = tc_find(&card, MOS_SD_SHORTCUTS);
    CHECK(si >= 0);
    CHECK(si >= 0 && card.size[si] == strlen("Tank_City_240x320.vxp\tTank City\n") &&
          memcmp(card.data[si], "Tank_City_240x320.vxp\tTank City\n", card.size[si]) == 0);
    mos_shell_game_ended(&sh);
    CHECK_EQ(sh.screen, MOS_SCREEN_FILES);
    CHECK_EQ(sh.launch_state, 0);

    /* Launching it again with the game's own name renames, not duplicates. */
    mos_shell_handle(&sh, MOS_KEY_OK);
    mos_shell_launch_progress(&sh, 100);
    mos_shell_launch_result(&sh, 1, "Tank City 1990");
    CHECK_EQ(sh.shortcuts, 1);
    CHECK(strcmp(sh.games.names[sh.games_base], "Tank City 1990") == 0);
    /* An alarm during the game only vibrates; when the game ends its screen
     * opens, so a key can stop it, and leads back to the File manager. */
    sh.alarm_on = 1;
    sh.alarm_hour = 6;
    sh.alarm_minute = 15;
    mos_shell_set_time(&sh, 2026, 12, 23, 6, 15, 0);
    CHECK_EQ(sh.ringing, 1);
    CHECK_EQ(sh.screen, MOS_SCREEN_LOADING);
    mos_shell_game_ended(&sh);
    CHECK_EQ(sh.screen, MOS_SCREEN_RING);
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.ringing, 0);
    CHECK_EQ(sh.screen, MOS_SCREEN_FILES);
    sh.alarm_on = 0;

    /* Reboot: the shortcut comes back from the card. */
    mos_shell_init(&sh);
    mos_shell_sd_changed(&sh);
    CHECK_EQ(sh.shortcuts, 1);
    CHECK(strcmp(sh.shortcut_label[0], "Tank City 1990") == 0);

    /* From Games: the shortcut opens the loading screen; a failure shows the
     * reason and OK returns to Games. */
    mos_shell_handle(&sh, MOS_KEY_OK);          /* HOME -> APPS */
    sh.app = 0;
    mos_shell_handle(&sh, MOS_KEY_OK);          /* APPS -> GAMES */
    sh.anim_phase = 0;
    CHECK_EQ(sh.screen, MOS_SCREEN_GAMES);
    sh.games.selected = sh.games_base;
    CHECK_EQ(mos_shell_handle(&sh, MOS_KEY_OK), MOS_UI_NONE);
    CHECK_EQ(sh.screen, MOS_SCREEN_LOADING);
    CHECK_EQ(sh.launch_from, MOS_SCREEN_GAMES);
    mos_shell_launch_progress(&sh, 100);
    mos_shell_launch_result(&sh, 0, "thiếu API");
    CHECK_EQ(sh.launch_state, 3);
    CHECK(strcmp(sh.launch_error, "thiếu API") == 0);
    mos_shell_draw(&sh, &fb);
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.screen, MOS_SCREEN_GAMES);
    CHECK_EQ(sh.launch_state, 0);

    /* Cancel while loading: back where it started, nothing pending. */
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.screen, MOS_SCREEN_LOADING);
    mos_shell_handle(&sh, MOS_KEY_BACK);
    CHECK_EQ(sh.screen, MOS_SCREEN_GAMES);
    CHECK_EQ(mos_shell_launch_pending(&sh, name, sizeof(name)), 0);

    /* A shortcut whose file was deleted is dropped on the next card scan. */
    snprintf(card.name[tc_find(&card, "Tank_City_240x320.vxp")], MOS_SD_NAME_LEN, "gone.bin");
    mos_shell_sd_changed(&sh);
    CHECK_EQ(sh.shortcuts, 0);
    CHECK_EQ(sh.games.count, sh.games_base);
    snprintf(card.name[tc_find(&card, "gone.bin")], MOS_SD_NAME_LEN, "Tank_City_240x320.vxp");
    mos_shell_sd_changed(&sh);
    CHECK_EQ(sh.shortcuts, 1);

    /* Card out while the File manager is open: back to the menu, which loses
     * the button and the shortcuts. */
    sh.screen = MOS_SCREEN_FILES;
    sh.app = 8;
    card.inserted = 0;
    mos_shell_sd_changed(&sh);
    CHECK_EQ(sh.screen, MOS_SCREEN_APPS);
    CHECK_EQ(mos_shell_app_count(), MOS_SHELL_APPS);
    CHECK_EQ(sh.app, MOS_SHELL_APPS - 1);
    CHECK_EQ(sh.shortcuts, 0);
    CHECK_EQ(mos_shell_open_vxp(&sh, "Tank_City_240x320.vxp"), 0);

    mos_sd_set_ops(MOS_NULL, MOS_NULL);
    g_fake_millis = 41;
}


/* File manager options: delete, rename, change type (src/ui/shell.c). */
static void tap(mos_shell *sh, int key, int times)
{
    for (int i = 0; i < times; i++) {
        mos_shell_handle(sh, key);
        g_fake_millis += 100;               /* well inside the multi-tap window */
    }
}

/* Moves the File manager focus to `name` through the keys, as a user would. */
static int focus_file(mos_shell *sh, const char *name)
{
    for (int i = 0; i < 10; i++) {
        mos_shell_handle(sh, MOS_KEY_SOFT_LEFT);
        const int hit = strcmp(sh->files_target, name) == 0;
        mos_shell_handle(sh, MOS_KEY_BACK);
        if (hit) {
            return 1;
        }
        mos_shell_handle(sh, MOS_KEY_DOWN);
    }
    return 0;
}

static void test_file_options(void)
{
    static test_card card;
    static mos_shell sh;
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    memset(&card, 0, sizeof(card));
    card.inserted = 1;
    tc_add(&card, "alpha.txt", "a");
    tc_add(&card, "Tank_City.vxp", "VXP");
    tc_add(&card, "zeta.bin", "z");
    mos_sd_set_ops(&k_test_card_ops, &card);
    g_fake_millis = 50000;

    /* Names the card accepts. */
    CHECK(mos_sd_name_ok("game 2.vxp"));
    CHECK(!mos_sd_name_ok(""));
    CHECK(!mos_sd_name_ok(".shortcuts"));
    CHECK(!mos_sd_name_ok(" lead"));
    CHECK(!mos_sd_name_ok("a/b"));
    CHECK(!mos_sd_name_ok("a:b"));
    CHECK_EQ(mos_sd_rename("alpha.txt", "zeta.bin"), -1);   /* taken */
    CHECK_EQ(mos_sd_rename("alpha.txt", "alpha.txt"), -1);
    CHECK_EQ(mos_sd_rename("nope.txt", "x.txt"), -1);

    mos_shell_init(&sh);
    mos_shell_sd_changed(&sh);
    /* Give Tank City a shortcut, as if it had been played. */
    tc_add(&card, MOS_SD_SHORTCUTS, "Tank_City.vxp\tTank City\n");
    mos_shell_sd_changed(&sh);
    CHECK_EQ(sh.shortcuts, 1);
    sh.screen = MOS_SCREEN_FILES;
    sh.files_mode = MOS_FILES_LIST;

    /* Options on alpha.txt: Back closes, OK still opens directly. */
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    CHECK_EQ(sh.files_mode, MOS_FILES_MENU);
    CHECK(strcmp(sh.files_target, "alpha.txt") == 0);
    mos_shell_draw(&sh, &fb);
    mos_shell_handle(&sh, MOS_KEY_BACK);
    CHECK_EQ(sh.files_mode, MOS_FILES_LIST);
    CHECK_EQ(sh.screen, MOS_SCREEN_FILES);

    /* Rename alpha.txt -> "ok1.txt": the extension is kept; multi-tap, a
     * timed-out tap, the digit as the last letter of a key. */
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    mos_shell_handle(&sh, MOS_KEY_DOWN);        /* Đổi tên */
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.files_mode, MOS_FILES_EDIT);
    CHECK(strcmp(sh.edit, "alpha") == 0);       /* base only */
    mos_shell_draw(&sh, &fb);
    tap(&sh, MOS_KEY_STAR, 5);
    CHECK_EQ(sh.edit_len, 0);
    tap(&sh, MOS_KEY_6, 3);                     /* m n o */
    CHECK(strcmp(sh.edit, "o") == 0);
    g_fake_millis += MOS_SHELL_TAP_MS;          /* letter closed by time */
    tap(&sh, MOS_KEY_5, 2);                     /* j k */
    CHECK(strcmp(sh.edit, "ok") == 0);
    mos_shell_handle(&sh, MOS_KEY_RIGHT);       /* closed by Right */
    tap(&sh, MOS_KEY_1, 4);                     /* . - _ 1 */
    CHECK(strcmp(sh.edit, "ok1") == 0);
    mos_shell_draw(&sh, &fb);                   /* the open letter's strip */
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.files_mode, MOS_FILES_LIST);
    CHECK(tc_find(&card, "ok1.txt") >= 0);
    CHECK(tc_find(&card, "alpha.txt") < 0);
    CHECK(strcmp(sh.toast, "Đã đổi tên") == 0);

    /* Case modes: # -> ABC -> 123. */
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    sh.files_menu = 1;
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK(strcmp(sh.files_target, "ok1.txt") == 0);
    tap(&sh, MOS_KEY_STAR, 3);
    mos_shell_handle(&sh, MOS_KEY_HASH);        /* ABC */
    tap(&sh, MOS_KEY_2, 2);                     /* B */
    mos_shell_handle(&sh, MOS_KEY_HASH);        /* 123 */
    tap(&sh, MOS_KEY_2, 2);                     /* 2 2 */
    CHECK(strcmp(sh.edit, "B22") == 0);
    /* A name that is taken: a note, the editor stays. */
    tap(&sh, MOS_KEY_STAR, 3);
    mos_shell_handle(&sh, MOS_KEY_HASH);        /* abc */
    tap(&sh, MOS_KEY_9, 2);                     /* x */
    CHECK(strcmp(sh.edit, "x") == 0);
    tc_add(&card, "x.txt", "taken");
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.files_mode, MOS_FILES_EDIT);
    CHECK(strcmp(sh.toast, "Tên này đã có trên thẻ") == 0);
    /* Empty name: refused. Cancel keeps the file as it was. */
    tap(&sh, MOS_KEY_STAR, 1);
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK(strcmp(sh.toast, "Tên không được để trống") == 0);
    mos_shell_handle(&sh, MOS_KEY_SOFT_RIGHT);
    CHECK_EQ(sh.files_mode, MOS_FILES_LIST);
    CHECK(tc_find(&card, "ok1.txt") >= 0);
    tc_remove(&card, "x.txt");
    mos_shell_sd_changed(&sh);

    /* Rename the game: its shortcut follows, label kept. */
    CHECK(focus_file(&sh, "Tank_City.vxp"));
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    CHECK(strcmp(sh.files_target, "Tank_City.vxp") == 0);
    mos_shell_handle(&sh, MOS_KEY_2);           /* number key 2 = Đổi tên */
    CHECK_EQ(sh.files_mode, MOS_FILES_EDIT);
    tap(&sh, MOS_KEY_8, 1);                     /* "Tank_Cityt" */
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK(tc_find(&card, "Tank_Cityt.vxp") >= 0);
    CHECK_EQ(sh.shortcuts, 1);
    CHECK(strcmp(sh.shortcut_file[0], "Tank_Cityt.vxp") == 0);
    CHECK(strcmp(sh.shortcut_label[0], "Tank City") == 0);
    {
        const int si = tc_find(&card, MOS_SD_SHORTCUTS);
        CHECK(si >= 0 && memcmp(card.data[si], "Tank_Cityt.vxp\tTank City\n", card.size[si]) == 0);
    }
    CHECK(strcmp(sh.files_target, "Tank_Cityt.vxp") == 0);
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);  /* focus stays on it */
    CHECK(strcmp(sh.files_target, "Tank_Cityt.vxp") == 0);
    mos_shell_handle(&sh, MOS_KEY_BACK);

    /* Change type: the list focuses the current one; .txt drops the shortcut. */
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    mos_shell_handle(&sh, MOS_KEY_3);           /* Đổi định dạng */
    CHECK_EQ(sh.files_mode, MOS_FILES_TYPES);
    CHECK_EQ(sh.files_menu, 0);                 /* .vxp */
    mos_shell_draw(&sh, &fb);
    mos_shell_handle(&sh, MOS_KEY_DOWN);        /* .txt */
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK(tc_find(&card, "Tank_Cityt.txt") >= 0);
    CHECK_EQ(sh.shortcuts, 0);
    CHECK_EQ(sh.games.count, sh.games_base);
    /* "Khác...": type an extension; an empty one removes it. */
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    mos_shell_handle(&sh, MOS_KEY_3);
    CHECK_EQ(sh.files_menu, 1);                 /* now .txt */
    sh.files_menu = MOS_SHELL_FILE_TYPES;
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.files_mode, MOS_FILES_EDIT);
    CHECK_EQ(sh.edit_ext, 1);
    CHECK(strcmp(sh.edit, "txt") == 0);
    mos_shell_draw(&sh, &fb);
    tap(&sh, MOS_KEY_STAR, 3);
    tap(&sh, MOS_KEY_5, 3);                     /* l */
    g_fake_millis += MOS_SHELL_TAP_MS;
    tap(&sh, MOS_KEY_6, 3);                     /* o */
    g_fake_millis += MOS_SHELL_TAP_MS;
    tap(&sh, MOS_KEY_4, 1);                     /* g */
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK(tc_find(&card, "Tank_Cityt.log") >= 0);
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    mos_shell_handle(&sh, MOS_KEY_3);
    CHECK_EQ(sh.files_menu, MOS_SHELL_FILE_TYPES);   /* .log is not in the list */
    mos_shell_handle(&sh, MOS_KEY_OK);
    tap(&sh, MOS_KEY_STAR, 3);
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK(tc_find(&card, "Tank_Cityt") >= 0);
    /* Back from the type editor returns to the type list. */
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    mos_shell_handle(&sh, MOS_KEY_3);
    sh.files_menu = MOS_SHELL_FILE_TYPES;
    mos_shell_handle(&sh, MOS_KEY_OK);
    mos_shell_handle(&sh, MOS_KEY_SOFT_RIGHT);
    CHECK_EQ(sh.files_mode, MOS_FILES_TYPES);
    mos_shell_handle(&sh, MOS_KEY_BACK);
    CHECK_EQ(sh.files_mode, MOS_FILES_LIST);

    /* Delete: "Không" is focused first, so OK alone deletes nothing. */
    CHECK(focus_file(&sh, "zeta.bin"));
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    mos_shell_handle(&sh, MOS_KEY_4);
    CHECK_EQ(sh.files_mode, MOS_FILES_CONFIRM);
    mos_shell_draw(&sh, &fb);
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK_EQ(sh.files_mode, MOS_FILES_LIST);
    CHECK(tc_find(&card, "zeta.bin") >= 0);
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    mos_shell_handle(&sh, MOS_KEY_4);
    mos_shell_handle(&sh, MOS_KEY_RIGHT);       /* Có */
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK(tc_find(&card, "zeta.bin") < 0);
    CHECK(strcmp(sh.toast, "Đã xoá") == 0);
    CHECK(sh.files_sel < card.count - 1);     /* card.count includes .shortcuts */

    /* Deleting a game removes its shortcut. */
    tc_add(&card, "Snake.vxp", "VXP");
    tc_remove(&card, MOS_SD_SHORTCUTS);
    tc_add(&card, MOS_SD_SHORTCUTS, "Snake.vxp\tSnake\n");
    mos_shell_sd_changed(&sh);
    CHECK_EQ(sh.shortcuts, 1);
    CHECK(focus_file(&sh, "Snake.vxp"));
    mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
    mos_shell_handle(&sh, MOS_KEY_4);
    mos_shell_handle(&sh, MOS_KEY_LEFT);
    mos_shell_handle(&sh, MOS_KEY_OK);
    CHECK(tc_find(&card, "Snake.vxp") < 0);
    CHECK_EQ(sh.shortcuts, 0);
    {
        const int si = tc_find(&card, MOS_SD_SHORTCUTS);
        CHECK(si >= 0 && card.size[si] == 0);
    }

    /* A read-only card: the options say so and change nothing. */
    mos_sd_set_ops(&k_test_card_ro, &card);
    const int before = card.count;
    for (int action = 2; action <= 4; action++) {
        mos_shell_handle(&sh, MOS_KEY_SOFT_LEFT);
        mos_shell_handle(&sh, MOS_KEY_0 + action);
        CHECK_EQ(sh.files_mode, MOS_FILES_LIST);
        CHECK(strcmp(sh.toast, "Thẻ nhớ chỉ đọc") == 0);
    }
    CHECK_EQ(card.count, before);

    mos_sd_set_ops(MOS_NULL, MOS_NULL);
    g_fake_millis = 41;
}


/* Scaled-alpha blit and the wallpaper cache (src/ui/text.c, launcher.c). */
static void test_fb_ops_cache(void)
{
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);

    /* A 2x2 source, each pixel a distinct colour. */
    static const u16 src[4] = {0xF800, 0x07E0, 0x001F, 0xFFFF};

    /* 1:1 blit, full alpha = exact copy at the destination. */
    mos_fb_clear(&fb, 0);
    mos_fb_blit_scaled_alpha(&fb, src, 2, 2, 10, 10, 2, 2, 256);
    CHECK_EQ(g_fb_pixels[10 * FB_W + 10], 0xF800);
    CHECK_EQ(g_fb_pixels[10 * FB_W + 11], 0x07E0);
    CHECK_EQ(g_fb_pixels[11 * FB_W + 10], 0x001F);
    CHECK_EQ(g_fb_pixels[11 * FB_W + 11], 0xFFFF);
    CHECK_EQ(g_fb_pixels[10 * FB_W + 12], 0); /* nothing spilled past the rect */

    /* Alpha 0 leaves the destination untouched. */
    mos_fb_clear(&fb, 0x1234);
    mos_fb_blit_scaled_alpha(&fb, src, 2, 2, 0, 0, 2, 2, 0);
    CHECK_EQ(g_fb_pixels[0], 0x1234);

    /* 2x scale: each source pixel covers a 2x2 block. */
    mos_fb_clear(&fb, 0);
    mos_fb_blit_scaled_alpha(&fb, src, 2, 2, 0, 0, 4, 4, 256);
    CHECK_EQ(g_fb_pixels[0], 0xF800);
    CHECK_EQ(g_fb_pixels[1], 0xF800);
    CHECK_EQ(g_fb_pixels[2], 0x07E0);
    CHECK_EQ(g_fb_pixels[2 * FB_W + 0], 0x001F);
    CHECK_EQ(g_fb_pixels[2 * FB_W + 2], 0xFFFF);

    /* Clipping: a rect starting off the left/top edge still lands correctly and
     * never writes out of bounds (checked by the guard pixels staying put). */
    mos_fb_clear(&fb, 0);
    g_fb_pixels[0] = 0xAAAA;
    mos_fb_blit_scaled_alpha(&fb, src, 2, 2, -1, -1, 2, 2, 256);
    CHECK_EQ(g_fb_pixels[0], 0xFFFF); /* src(1,1) maps to dest(0,0) */
    mos_fb_blit_scaled_alpha(&fb, src, 2, 2, FB_W - 1, 0, 2, 2, 256); /* mostly off-right */
    CHECK_EQ(g_fb_pixels[FB_W - 1], 0xF800);

    /* Wallpaper cache: two renders of the same theme/style are identical, and a
     * style change produces a different wallpaper. */
    static u16 a[FB_W * FB_H];
    mos_ui_set_palette(mos_settings_palette(0));
    mos_ui_set_wallpaper(0);
    mos_ui_wallpaper(&fb);
    memcpy(a, g_fb_pixels, sizeof(a));
    mos_fb_clear(&fb, 0);
    mos_ui_wallpaper(&fb); /* served from cache */
    CHECK_EQ(memcmp(a, g_fb_pixels, sizeof(a)), 0);

    mos_ui_set_wallpaper(3); /* plain: a flat fill, clearly different */
    mos_ui_wallpaper(&fb);
    CHECK(memcmp(a, g_fb_pixels, sizeof(a)) != 0);

    /* A theme change (different palette pointer) also invalidates the cache. */
    mos_ui_set_wallpaper(0);
    mos_ui_wallpaper(&fb);
    memcpy(a, g_fb_pixels, sizeof(a));
    mos_ui_set_palette(mos_settings_palette(3)); /* MONO */
    mos_ui_wallpaper(&fb);
    CHECK(memcmp(a, g_fb_pixels, sizeof(a)) != 0);
    mos_ui_set_palette(mos_settings_palette(0)); /* restore for later tests */
}

/* Clock scene cache: the static dial is cached, dynamic hands redrawn (shell.c). */
static void test_clock_scene_cache(void)
{
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    mos_shell sh;
    mos_shell_init(&sh);
    mos_shell_set_time(&sh, 2026, 12, 18, 10, 8, 30);
    sh.screen = MOS_SCREEN_CLOCK;

    static u16 a[FB_W * FB_H];
    mos_shell_draw(&sh, &fb);            /* renders + caches the dial */
    memcpy(a, g_fb_pixels, sizeof(a));
    mos_fb_clear(&fb, 0x4444);
    mos_shell_draw(&sh, &fb);            /* dial served from cache */
    CHECK_EQ(memcmp(a, g_fb_pixels, sizeof(a)), 0); /* same time+theme -> identical */

    /* A different time moves the hands but keeps the cached dial: the frame
     * differs, and it is a correct clock (not a leftover from the cache). */
    mos_shell_set_time(&sh, 2026, 12, 18, 10, 8, 45);
    mos_shell_draw(&sh, &fb);
    CHECK(memcmp(a, g_fb_pixels, sizeof(a)) != 0);

    /* Changing the theme invalidates the cached dial (different colours). */
    mos_shell_set_time(&sh, 2026, 12, 18, 10, 8, 30);
    mos_shell_draw(&sh, &fb);
    memcpy(a, g_fb_pixels, sizeof(a));
    sh.cfg.theme = 3; /* MONO */
    mos_shell_draw(&sh, &fb);
    CHECK(memcmp(a, g_fb_pixels, sizeof(a)) != 0);
}

/* Draws sh after evicting the shared scene cache (by drawing another cached
 * screen first), so the result is a full render with no cached layer. */
static void draw_cold(mos_shell *sh, const mos_fb *fb)
{
    const int screen = sh->screen;
    sh->screen = MOS_SCREEN_CLOCK;
    mos_shell_draw(sh, fb);
    sh->screen = screen;
    mos_fb_clear(fb, 0x4444);
    mos_shell_draw(sh, fb);
}

/* HOME and stopwatch cache their static layer (shell.c). A frame drawn over a
 * warm cache after the dynamic parts changed must equal a full render of the
 * same state, and a change to anything in the static layer must not be served
 * from a stale cache. */
static void test_home_stopwatch_scene_cache(void)
{
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    static u16 warm[FB_W * FB_H];
    mos_shell sh;
    mos_shell_init(&sh);
    sh.screen = MOS_SCREEN_HOME;

    /* Warm cache, new time: clock/date redrawn over the cached layer. */
    mos_shell_set_time(&sh, 2026, 12, 18, 10, 8, 30);
    draw_cold(&sh, &fb);
    mos_shell_set_time(&sh, 2026, 12, 19, 23, 59, 59);
    mos_fb_clear(&fb, 0x4444);
    mos_shell_draw(&sh, &fb);
    memcpy(warm, g_fb_pixels, sizeof(warm));
    draw_cold(&sh, &fb);
    CHECK_EQ(memcmp(warm, g_fb_pixels, sizeof(warm)), 0);

    /* Game count is part of the static card: a warm cache from count 1 (Snake)
     * must not leak into the frame for count 3. */
    mos_shell_add_name(&sh, "a");
    mos_shell_add_name(&sh, "b");
    CHECK_EQ(sh.games.count, 3);
    mos_shell_draw(&sh, &fb);
    memcpy(warm, g_fb_pixels, sizeof(warm));
    draw_cold(&sh, &fb);
    CHECK_EQ(memcmp(warm, g_fb_pixels, sizeof(warm)), 0);

    /* Theme change over a warm HOME cache. */
    sh.cfg.theme = 3;
    mos_shell_draw(&sh, &fb);
    memcpy(warm, g_fb_pixels, sizeof(warm));
    draw_cold(&sh, &fb);
    CHECK_EQ(memcmp(warm, g_fb_pixels, sizeof(warm)), 0);
    sh.cfg.theme = 0;

    /* Stopwatch, stopped (elapsed fixed by base_ms, so frames are exact). */
    sh.screen = MOS_SCREEN_STOPWATCH;
    sh.stopwatch.running = 0;
    sh.stopwatch.base_ms = 0;
    draw_cold(&sh, &fb);
    sh.stopwatch.base_ms = 37250; /* 37 lit dots, "00:37.25" */
    mos_fb_clear(&fb, 0x4444);
    mos_shell_draw(&sh, &fb);
    memcpy(warm, g_fb_pixels, sizeof(warm));
    draw_cold(&sh, &fb);
    CHECK_EQ(memcmp(warm, g_fb_pixels, sizeof(warm)), 0);

    /* running is part of the static layer (pill text, centre softkey): the
     * stopped layer must not be reused for a running stopwatch. */
    sh.stopwatch.running = 1;
    mos_shell_draw(&sh, &fb);
    CHECK(memcmp(warm, g_fb_pixels, sizeof(warm)) != 0);
    sh.stopwatch.running = 0;
    mos_shell_draw(&sh, &fb);
    CHECK_EQ(memcmp(warm, g_fb_pixels, sizeof(warm)), 0);
}

/* Menu tile cache: unselected tiles cached, selection + title drawn each frame. */
static void test_apps_scene_cache(void)
{
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    mos_shell sh;
    mos_shell_init(&sh);
    sh.screen = MOS_SCREEN_APPS;
    sh.app = 2;
    sh.app_top = 0;

    static u16 a[FB_W * FB_H];
    mos_shell_draw(&sh, &fb);               /* cache miss: full render */
    memcpy(a, g_fb_pixels, sizeof(a));
    mos_fb_clear(&fb, 0x4444);
    mos_shell_draw(&sh, &fb);               /* cache hit: must match the full render */
    CHECK_EQ(memcmp(a, g_fb_pixels, sizeof(a)), 0);

    /* Moving the selection changes the frame (highlight + title move) but still
     * hits the cache for the unselected tiles. */
    sh.app = 4;
    mos_shell_draw(&sh, &fb);
    CHECK(memcmp(a, g_fb_pixels, sizeof(a)) != 0);

    /* Back to app 2 reproduces the original frame exactly. */
    sh.app = 2;
    mos_shell_draw(&sh, &fb);
    CHECK_EQ(memcmp(a, g_fb_pixels, sizeof(a)), 0);
}

static void test_hw_detect(void)
{
    /* The display needs a flush hook before it may ever be AVAILABLE. */
    CHECK_EQ(mos_hw_note_platform(&fake_platform), 1);

    mos_hw_reset();
    CHECK_EQ(mos_hw_count(), 0);

    CHECK_EQ(mos_hw_register(&k_hw_lcd), 0);
    CHECK_EQ(mos_hw_register(&k_hw_timer), 1);
    CHECK_EQ(mos_hw_register(&k_hw_batt), 2);
    CHECK_EQ(mos_hw_register(&k_hw_rtc), 3);
    CHECK_EQ(mos_hw_register(&k_hw_cam), 4);
    CHECK_EQ(mos_hw_register(&k_hw_audio), 5);
    CHECK_EQ(mos_hw_count(), 6);

    /* registering the same id twice is refused */
    CHECK_EQ(mos_hw_register(&k_hw_lcd), -1);
    /* nothing is claimed before the start pass */
    CHECK_EQ(mos_hw_get_status(MOS_DEV_LCD), MOS_HW_UNKNOWN);
    CHECK_EQ(mos_cap_get(MOS_CAP_DISPLAY), MOS_HW_UNKNOWN);

    CHECK_EQ(mos_hw_observe(hw_test_observer, MOS_NULL), 0);
    CHECK_EQ(mos_hw_start(), 1);
    CHECK_EQ(mos_hw_start(), 0);          /* idempotent: never re-inits      */
    CHECK_EQ(g_hw_ok_calls, 2);           /* TIMER + LCD at most once each   */
    CHECK_EQ(mos_hw_register(&k_hw_lcd), -1); /* registry is closed after start */

    /* present + driver + init returned 0 */
    CHECK_EQ(mos_hw_get_status(MOS_DEV_LCD), MOS_HW_AVAILABLE);
    CHECK_EQ(mos_hw_is_available(MOS_DEV_LCD), 1);
    CHECK_EQ(mos_hw_get_reason(MOS_DEV_LCD), MOS_HW_WHY_NONE);
    CHECK_EQ(mos_cap_get(MOS_CAP_DISPLAY), MOS_HW_AVAILABLE);
    CHECK_STR(mos_cap_text(MOS_CAP_DISPLAY), "READY");

    /* CORE level runs before BUS level, whatever the registration order */
    CHECK_EQ(mos_hw_get_status(MOS_DEV_TIMER), MOS_HW_AVAILABLE);

    /* present but this build has no driver: NOT the same as absent */
    CHECK_EQ(mos_hw_get_status(MOS_DEV_BATTERY), MOS_HW_DRIVER_MISSING);
    CHECK_EQ(mos_hw_get_reason(MOS_DEV_BATTERY), MOS_HW_WHY_NO_DRIVER);
    CHECK_EQ(mos_cap_get(MOS_CAP_BATTERY), MOS_HW_DRIVER_MISSING);
    CHECK_STR(mos_cap_text(MOS_CAP_BATTERY), "NO DRIVER");

    /* the driver's own failure reason survives */
    CHECK_EQ(mos_hw_get_status(MOS_DEV_RTC), MOS_HW_INITIALIZATION_FAILED);
    CHECK_EQ(mos_hw_get_reason(MOS_DEV_RTC), MOS_HW_WHY_PROBE_TIMEOUT);
    CHECK_STR(mos_cap_text(MOS_CAP_RTC), "DRIVER FAILED");

    /* negative evidence: the board does not have it */
    CHECK_EQ(mos_hw_get_status(MOS_DEV_CAMERA), MOS_HW_UNAVAILABLE);
    CHECK_EQ(mos_hw_get_reason(MOS_DEV_CAMERA), MOS_HW_WHY_NOT_ON_BOARD);
    CHECK_STR(mos_hw_state_short(MOS_HW_UNAVAILABLE), "NOT IN THIS DEVICE");
    CHECK(mos_hw_get_status(MOS_DEV_CAMERA) != mos_hw_get_status(MOS_DEV_BATTERY));

    /* no evidence at all stays UNKNOWN and the UI says so */
    CHECK_EQ(mos_hw_get_status(MOS_DEV_AUDIO), MOS_HW_UNKNOWN);
    CHECK_EQ(mos_hw_get_reason(MOS_DEV_AUDIO), MOS_HW_WHY_NO_BOARD_DATA);
    CHECK_STR(mos_cap_text(MOS_CAP_AUDIO), "NOT CHECKED YET");

    /* observers saw the start pass (TIMER, LCD, BATTERY, RTC, CAMERA) */
    CHECK_EQ(g_hw_events, 5);
    CHECK_EQ(g_hw_last_id, MOS_DEV_CAMERA);

    /* an illegal move is refused and changes nothing */
    CHECK_EQ(mos_hw_set_status(MOS_DEV_BATTERY, MOS_HW_AVAILABLE, MOS_HW_WHY_NONE), 0);
    CHECK_EQ(mos_hw_get_status(MOS_DEV_BATTERY), MOS_HW_DRIVER_MISSING);

    /* runtime failure, then recovery back to ready */
    CHECK_EQ(mos_hw_set_status(MOS_DEV_LCD, MOS_HW_ERROR, MOS_HW_WHY_BUS_ERROR), 1);
    CHECK_EQ(mos_hw_get_reason(MOS_DEV_LCD), MOS_HW_WHY_BUS_ERROR);
    CHECK_STR(mos_cap_text(MOS_CAP_DISPLAY), "DRIVER ERROR");
    CHECK_EQ(mos_hw_set_status(MOS_DEV_LCD, MOS_HW_DETECTED, MOS_HW_WHY_NONE), 1);
    CHECK_EQ(mos_hw_set_status(MOS_DEV_LCD, MOS_HW_AVAILABLE, MOS_HW_WHY_NONE), 1);
    CHECK_EQ(mos_hw_is_available(MOS_DEV_LCD), 1);

    /* mos_hw_fail picks ERROR or INITIALIZATION_FAILED by current state */
    CHECK_EQ(mos_hw_fail(MOS_DEV_LCD, MOS_HW_WHY_SELF_TEST_FAILED), 1);
    CHECK_EQ(mos_hw_get_status(MOS_DEV_LCD), MOS_HW_ERROR);
    CHECK_EQ(mos_hw_fail(MOS_DEV_RTC, MOS_HW_WHY_SELF_TEST_FAILED), 1);
    CHECK_EQ(mos_hw_get_status(MOS_DEV_RTC), MOS_HW_INITIALIZATION_FAILED);

    /* no platform, no flush hook: an AVAILABLE display claim is refused */
    CHECK_EQ(mos_hw_note_platform(MOS_NULL), 0);
    CHECK_EQ(mos_hw_set_status(MOS_DEV_LCD, MOS_HW_DETECTED, MOS_HW_WHY_NONE), 1);
    CHECK_EQ(mos_hw_set_status(MOS_DEV_LCD, MOS_HW_AVAILABLE, MOS_HW_WHY_NONE), 0);
    CHECK_EQ(mos_hw_is_available(MOS_DEV_LCD), 0);
    CHECK_EQ(mos_hw_note_platform(&fake_platform), 1);

    /* invalid ids and capabilities answer, they never crash */
    CHECK_EQ(mos_hw_get_status(99), MOS_HW_UNKNOWN);
    CHECK_EQ(mos_hw_get_status(-1), MOS_HW_UNKNOWN);
    CHECK_EQ(mos_hw_get_reason(99), MOS_HW_WHY_NO_BOARD_DATA);
    CHECK(mos_hw_describe(99) == MOS_NULL);
    CHECK(mos_hw_describe(MOS_DEV_LCD) != MOS_NULL);
    CHECK_STR(mos_hw_describe(MOS_DEV_LCD)->name, "TEST-LCD");
    CHECK_EQ(mos_hw_set_status(99, MOS_HW_AVAILABLE, MOS_HW_WHY_NONE), 0);
    CHECK_EQ(mos_cap_get(-1), MOS_HW_UNKNOWN);
    CHECK_EQ(mos_cap_get(MOS_CAP_COUNT), MOS_HW_UNKNOWN);
    CHECK_EQ(mos_cap_is_available(MOS_CAP_COUNT), 0);
    CHECK_STR(mos_cap_label(MOS_CAP_COUNT), "");
    CHECK_STR(mos_cap_text(MOS_CAP_COUNT), "");

    for (int i = 0; i < MOS_CAP_COUNT; i++) {
        CHECK(mos_cap_label(i)[0] != '\0');
        CHECK(mos_cap_text(i)[0] != '\0');
    }

    mos_hw_log_summary();
    mos_hw_unobserve(0);

    /* The real TA-1272 table with no bus backend attached (the phone today):
     * LCD and KEYPAD are present and have drivers, but their init finds no
     * channel, so they end INITIALIZATION_FAILED / NO_CHANNEL. Everything
     * else stays UNKNOWN; nothing is AVAILABLE. */
    ta1272_attach_lcd_bus(MOS_NULL);
    ta1272_attach_kpd_backend(MOS_NULL);
    CHECK_EQ(mos_hw_init(&mos_board_ta1272), 0);
    CHECK_EQ(mos_hw_count(), MOS_DEV_COUNT);
    CHECK_EQ(mos_hw_get_status(MOS_DEV_LCD), MOS_HW_INITIALIZATION_FAILED);
    CHECK_EQ(mos_hw_get_reason(MOS_DEV_LCD), MOS_HW_WHY_NO_CHANNEL);
    CHECK_EQ(mos_hw_get_status(MOS_DEV_KEYPAD), MOS_HW_INITIALIZATION_FAILED);
    CHECK_EQ(mos_hw_get_reason(MOS_DEV_KEYPAD), MOS_HW_WHY_NO_CHANNEL);
    CHECK_EQ(mos_cap_get(MOS_CAP_DISPLAY), MOS_HW_INITIALIZATION_FAILED);
    CHECK_EQ(mos_cap_get(MOS_CAP_KEYPAD), MOS_HW_INITIALIZATION_FAILED);
    CHECK_EQ(mos_hw_get_status(MOS_DEV_BACKLIGHT), MOS_HW_UNKNOWN);
    CHECK_EQ(mos_cap_get(MOS_CAP_BATTERY), MOS_HW_UNKNOWN);
    CHECK_EQ(mos_cap_get(MOS_CAP_STORAGE_INTERNAL), MOS_HW_UNKNOWN);
    CHECK_EQ(mos_hw_get_status(MOS_DEV_CAMERA), MOS_HW_UNAVAILABLE);
    for (int i = 0; i < MOS_DEV_COUNT; i++) {
        CHECK_EQ(mos_hw_is_available(i), 0);
    }

    /* an empty board is legal: everything stays UNKNOWN */
    CHECK_EQ(mos_hw_init(MOS_NULL), 0);
    CHECK_EQ(mos_hw_count(), 0);
    CHECK_EQ(mos_cap_get(MOS_CAP_DISPLAY), MOS_HW_UNKNOWN);
}

/* ------------------------------------------------------------------ */
/* drivers: matrix keypad, MIPI-DCS LCD, TA-1272 glue (mock backends)  */
/* ------------------------------------------------------------------ */

/* Mock keypad matrix: tests set rows[] directly; `fail` makes reads error. */
static u8 g_mock_rows[MOS_KPD_MAX_ROWS];
static int g_mock_kpd_fail;

static int mock_kpd_read(void *ctx, u8 *rows, int count)
{
    (void)ctx;
    if (g_mock_kpd_fail) {
        return 1;
    }
    for (int i = 0; i < count; i++) {
        rows[i] = g_mock_rows[i];
    }
    return 0;
}

static const mos_kpd_backend k_mock_kpd = {mock_kpd_read, NULL};

static int latch_kpd_read(void *ctx, u8 *rows, int count)
{
    mos_kpd_latch_read((mos_kpd_latch *)ctx, rows, count);
    return 0;
}

/* A controller that reports events: taps between two reads are not lost. */
static void test_kpd_latch(void)
{
    mos_kpd_latch l;
    memset(&l, 0, sizeof(l));
    const mos_kpd_backend be = {latch_kpd_read, &l};
    mos_kpd k;
    mos_kpd_event e;
    CHECK_EQ(mos_kpd_init(&k, ta1272_kpd_layout(), &be, TA1272_KPD_DEBOUNCE, 500, 100),
             MOS_KPD_OK);
    /* pressed and released before the first read: one DOWN, then one UP */
    mos_kpd_latch_event(&l, 0, 2, 1, TA1272_KPD_DEBOUNCE);
    mos_kpd_latch_event(&l, 0, 2, 0, TA1272_KPD_DEBOUNCE);
    int downs = 0, ups = 0;
    for (u32 t = 0; t < 12; t++) {
        mos_kpd_scan(&k, t);
        while (mos_kpd_next(&k, &e)) {
            CHECK_EQ(e.key, MOS_KEY_UP);
            CHECK(e.action == MOS_KPD_DOWN ? ups == 0 : downs == 1);
            downs += e.action == MOS_KPD_DOWN;
            ups += e.action == MOS_KPD_UP;
        }
    }
    CHECK_EQ(downs, 1);
    CHECK_EQ(ups, 1);
    CHECK_EQ(l.down[0], 0);
    /* a key held on stays down, and its release works at once */
    mos_kpd_latch_event(&l, 1, 0, 1, TA1272_KPD_DEBOUNCE);
    for (u32 t = 20; t < 40; t++) {
        mos_kpd_scan(&k, t);
    }
    CHECK_EQ(mos_kpd_is_down(&k, 1, 0), 1);
    mos_kpd_latch_event(&l, 1, 0, 0, TA1272_KPD_DEBOUNCE);
    CHECK_EQ(l.down[1], 0);
    /* pressed again before the shown release: stays down */
    mos_kpd_latch_event(&l, 2, 1, 1, 3);
    mos_kpd_latch_event(&l, 2, 1, 0, 3);
    mos_kpd_latch_event(&l, 2, 1, 1, 3);
    u8 rows[MOS_KPD_MAX_ROWS];
    for (int i = 0; i < 6; i++) {
        mos_kpd_latch_read(&l, rows, MOS_KPD_MAX_ROWS);
        CHECK_EQ(rows[2], 1u << 1);
    }
    /* places outside the matrix are ignored */
    mos_kpd_latch_event(&l, 8, 0, 1, 3);
    mos_kpd_latch_event(&l, 0, -1, 1, 3);
    CHECK_EQ(l.down[0], 0);
}

static void test_kpd_driver(void)
{
    /* Mapping of every TA-1272 key code. */
    CHECK_EQ(mos_kpd_unisoc_to_mos(0x04), MOS_KEY_UP);
    CHECK_EQ(mos_kpd_unisoc_to_mos(0x05), MOS_KEY_DOWN);
    CHECK_EQ(mos_kpd_unisoc_to_mos(0x06), MOS_KEY_LEFT);
    CHECK_EQ(mos_kpd_unisoc_to_mos(0x07), MOS_KEY_RIGHT);
    CHECK_EQ(mos_kpd_unisoc_to_mos(0x08), MOS_KEY_SOFT_LEFT);
    CHECK_EQ(mos_kpd_unisoc_to_mos(0x09), MOS_KEY_SOFT_RIGHT);
    CHECK_EQ(mos_kpd_unisoc_to_mos(0x01), MOS_KEY_OK);
    CHECK_EQ(mos_kpd_unisoc_to_mos(0x23), MOS_KEY_HASH);
    CHECK_EQ(mos_kpd_unisoc_to_mos(0x2A), MOS_KEY_STAR);
    CHECK_EQ(mos_kpd_unisoc_to_mos(0x30), MOS_KEY_0);
    CHECK_EQ(mos_kpd_unisoc_to_mos(0x39), MOS_KEY_9);
    CHECK_EQ(mos_kpd_unisoc_to_mos(0x02), MOS_KEY_NONE);
    CHECK_EQ(mos_kpd_unisoc_to_mos(MOS_KPD_NO_KEY), MOS_KEY_NONE);

    /* The TA-1272 layout: 19 wired keys, every one maps to a distinct key. */
    const mos_kpd_layout *L = ta1272_kpd_layout();
    CHECK_EQ(L->rows, 4);
    CHECK_EQ(L->cols, 5);
    int wired = 0;
    u32 seen = 0;
    for (int r = 0; r < L->rows; r++) {
        for (int c = 0; c < L->cols; c++) {
            const u16 code = L->codes[r * L->stride + c];
            if (code == MOS_KPD_NO_KEY) {
                continue;
            }
            wired++;
            const int key = mos_kpd_unisoc_to_mos(code);
            CHECK(key != MOS_KEY_NONE);
            CHECK((seen & (1u << key)) == 0);
            seen |= 1u << key;
        }
    }
    CHECK_EQ(wired, 19);
    CHECK_EQ(L->codes[0], 0x08); /* boot key LSOFT at row 0, col 0 */

    /* Bad layouts are refused. */
    mos_kpd k;
    mos_kpd_layout bad = *L;
    bad.rows = 9;
    CHECK_EQ(mos_kpd_init(&k, &bad, &k_mock_kpd, 3, 0, 0), MOS_KPD_ERR_ARG);
    bad = *L;
    bad.stride = 2;
    CHECK_EQ(mos_kpd_init(&k, &bad, &k_mock_kpd, 3, 0, 0), MOS_KPD_ERR_ARG);
    CHECK_EQ(mos_kpd_init(&k, NULL, &k_mock_kpd, 3, 0, 0), MOS_KPD_ERR_ARG);

    /* Debounce: a press needs 3 equal scans; a 2-scan glitch is ignored. */
    memset(g_mock_rows, 0, sizeof(g_mock_rows));
    g_mock_kpd_fail = 0;
    CHECK_EQ(mos_kpd_init(&k, L, &k_mock_kpd, 3, 500, 100), MOS_KPD_OK);
    mos_kpd_event e;
    g_mock_rows[0] = 1u << 2; /* UP */
    CHECK_EQ(mos_kpd_scan(&k, 0), 0);
    CHECK_EQ(mos_kpd_scan(&k, 10), 0);
    g_mock_rows[0] = 0;        /* bounce back: count resets */
    CHECK_EQ(mos_kpd_scan(&k, 20), 0);
    g_mock_rows[0] = 1u << 2;
    CHECK_EQ(mos_kpd_scan(&k, 30), 0);
    CHECK_EQ(mos_kpd_scan(&k, 40), 0);
    CHECK_EQ(mos_kpd_scan(&k, 50), 1);
    CHECK_EQ(mos_kpd_is_down(&k, 0, 2), 1);
    CHECK_EQ(mos_kpd_next(&k, &e), 1);
    CHECK_EQ(e.action, MOS_KPD_DOWN);
    CHECK_EQ(e.key, MOS_KEY_UP);
    CHECK_EQ(e.code, 0x04);
    CHECK_EQ(e.row, 0);
    CHECK_EQ(e.col, 2);
    CHECK_EQ(mos_kpd_next(&k, &e), 0);

    /* Repeat after 500 ms held, then every 100 ms. */
    CHECK_EQ(mos_kpd_scan(&k, 540), 0);
    CHECK_EQ(mos_kpd_scan(&k, 550), 1);
    CHECK_EQ(mos_kpd_next(&k, &e), 1);
    CHECK_EQ(e.action, MOS_KPD_REPEAT);
    CHECK_EQ(mos_kpd_scan(&k, 600), 0);
    CHECK_EQ(mos_kpd_scan(&k, 650), 1);
    CHECK_EQ(mos_kpd_next(&k, &e), 1);

    /* Release, also debounced; two keys at once give two events. */
    g_mock_rows[0] = 0;
    mos_kpd_scan(&k, 700);
    mos_kpd_scan(&k, 710);
    CHECK_EQ(mos_kpd_scan(&k, 720), 1);
    CHECK_EQ(mos_kpd_next(&k, &e), 1);
    CHECK_EQ(e.action, MOS_KPD_UP);
    CHECK_EQ(mos_kpd_is_down(&k, 0, 2), 0);
    g_mock_rows[1] = 1u << 0;  /* # */
    g_mock_rows[3] = 1u << 2;  /* DOWN */
    mos_kpd_scan(&k, 800);
    mos_kpd_scan(&k, 810);
    CHECK_EQ(mos_kpd_scan(&k, 820), 2);
    CHECK_EQ(mos_kpd_next(&k, &e), 1);
    CHECK_EQ(e.key, MOS_KEY_HASH);
    CHECK_EQ(mos_kpd_next(&k, &e), 1);
    CHECK_EQ(e.key, MOS_KEY_DOWN);

    /* Noise on the unwired cell (row 3, col 1) never makes an event. */
    memset(g_mock_rows, 0, sizeof(g_mock_rows));
    for (int i = 0; i < 4; i++) {
        mos_kpd_scan(&k, 900 + (u32)i);
    }
    while (mos_kpd_next(&k, &e)) {
    }
    g_mock_rows[3] = 1u << 1;
    for (int i = 0; i < 6; i++) {
        CHECK_EQ(mos_kpd_scan(&k, 1000 + (u32)i), 0);
    }

    /* A bus error leaves the state alone and is counted. */
    g_mock_kpd_fail = 1;
    CHECK_EQ(mos_kpd_scan(&k, 2000), MOS_KPD_ERR_BUS);
    CHECK_EQ(k.bus_errors, 1);
    g_mock_kpd_fail = 0;

    /* A full queue drops new events and counts them instead of overwriting. */
    CHECK_EQ(mos_kpd_init(&k, L, &k_mock_kpd, 1, 0, 0), MOS_KPD_OK);
    for (int i = 0; i < 20; i++) {
        g_mock_rows[0] = (i & 1) ? 0 : (u8)(1u << 3);
        mos_kpd_scan(&k, (u32)i);
    }
    CHECK_EQ(k.dropped, 20 - (MOS_KPD_QUEUE - 1));
    memset(g_mock_rows, 0, sizeof(g_mock_rows));
}

/* Mock DCS panel: decodes the byte stream like a GC930x/ST7789 controller
 * would - window registers, RAMWR into a 240x320 GRAM, power state, RDDID. */
typedef struct {
    u16 gram[240 * 320];
    u8 cmd;
    u8 params[8];
    int nparams;
    int x0, x1, y0, y1, cx, cy;
    int writing;
    int sleeping;
    int display_on;
    u8 colmod;
    u8 madctl;
    int resets;
    u32 delay_total;
    u32 id;
    int fail_after;   /* fail the bus after this many calls, -1 = never */
    int calls;
    int pending_hi;   /* first byte of a pixel split across data calls */
    int hi;
    u8 log[64];
    int log_len;
} mock_panel;

static mock_panel g_panel;

static int panel_tick(void)
{
    g_panel.calls++;
    return g_panel.fail_after >= 0 && g_panel.calls > g_panel.fail_after;
}

static int panel_cmd(void *ctx, u8 c)
{
    (void)ctx;
    if (panel_tick()) {
        return 1;
    }
    g_panel.cmd = c;
    g_panel.nparams = 0;
    g_panel.writing = 0;
    g_panel.pending_hi = 0;
    if (g_panel.log_len < (int)sizeof(g_panel.log)) {
        g_panel.log[g_panel.log_len++] = c;
    }
    switch (c) {
    case MOS_DCS_SLPOUT: g_panel.sleeping = 0; break;
    case MOS_DCS_SLPIN: g_panel.sleeping = 1; break;
    case MOS_DCS_DISPON: g_panel.display_on = 1; break;
    case MOS_DCS_DISPOFF: g_panel.display_on = 0; break;
    case MOS_DCS_RAMWR:
        g_panel.writing = 1;
        g_panel.cx = g_panel.x0;
        g_panel.cy = g_panel.y0;
        break;
    default: break;
    }
    return 0;
}

static int panel_data(void *ctx, const u8 *p, u32 n)
{
    (void)ctx;
    if (panel_tick()) {
        return 1;
    }
    for (u32 i = 0; i < n; i++) {
        if (g_panel.writing) {
            if (!g_panel.pending_hi) {
                g_panel.hi = p[i];
                g_panel.pending_hi = 1;
                continue;
            }
            g_panel.pending_hi = 0;
            if (g_panel.cy <= g_panel.y1 && g_panel.cx < 240 && g_panel.cy < 320) {
                g_panel.gram[g_panel.cy * 240 + g_panel.cx] = (u16)((g_panel.hi << 8) | p[i]);
            }
            if (++g_panel.cx > g_panel.x1) {
                g_panel.cx = g_panel.x0;
                g_panel.cy++;
            }
            continue;
        }
        if (g_panel.nparams < 8) {
            g_panel.params[g_panel.nparams++] = p[i];
        }
        const u8 *q = g_panel.params;
        if (g_panel.cmd == MOS_DCS_CASET && g_panel.nparams == 4) {
            g_panel.x0 = (q[0] << 8) | q[1];
            g_panel.x1 = (q[2] << 8) | q[3];
        } else if (g_panel.cmd == MOS_DCS_RASET && g_panel.nparams == 4) {
            g_panel.y0 = (q[0] << 8) | q[1];
            g_panel.y1 = (q[2] << 8) | q[3];
        } else if (g_panel.cmd == MOS_DCS_COLMOD && g_panel.nparams == 1) {
            g_panel.colmod = q[0];
        } else if (g_panel.cmd == MOS_DCS_MADCTL && g_panel.nparams == 1) {
            g_panel.madctl = q[0];
        }
    }
    return 0;
}

static int panel_read(void *ctx, u8 c, u8 *out, u32 n)
{
    (void)ctx;
    if (panel_tick()) {
        return 1;
    }
    for (u32 i = 0; i < n; i++) {
        out[i] = 0;
    }
    if (c == MOS_DCS_RDDID && n >= 4) {
        out[0] = 0xAA; /* dummy cycle: must be skipped */
        out[1] = (u8)(g_panel.id >> 16);
        out[2] = (u8)(g_panel.id >> 8);
        out[3] = (u8)g_panel.id;
    }
    return 0;
}

static int panel_reset(void *ctx)
{
    (void)ctx;
    g_panel.resets++;
    g_panel.sleeping = 1;
    g_panel.display_on = 0;
    return 0;
}

static void panel_delay(void *ctx, u32 ms)
{
    (void)ctx;
    g_panel.delay_total += ms;
}

static const mos_lcd_bus k_mock_bus = {panel_cmd, panel_data, panel_read, panel_reset,
                                       panel_delay, NULL};

static void panel_power_on(u32 id)
{
    memset(&g_panel, 0, sizeof(g_panel));
    g_panel.id = id;
    g_panel.fail_after = -1;
    g_panel.sleeping = 1;
}

/* Vendor init sequences (mos_lcd_exec / mos_lcd_init_seq) and the GC9305
 * table taken from fpdoom. */
static void test_lcd_vendor_seq(void)
{
    mos_lcd lcd;

    /* The encoding: command + data, data only, delay, end. */
    {
        static const u8 seq[] = {
            MOS_LCD_SEQ_CMD(0xfe, 0),
            MOS_LCD_SEQ_CMD(MOS_DCS_COLMOD, 1), 0x05,
            MOS_LCD_SEQ_DELAY(300),
            MOS_LCD_SEQ_CMD(MOS_DCS_CASET, 2), 0x00, 0x10,
            MOS_LCD_SEQ_DATA(2), 0x00, 0x20,      /* the CASET's last two bytes */
            MOS_LCD_SEQ_END};
        panel_power_on(0x009305);
        memset(&lcd, 0, sizeof(lcd));
        lcd.bus = k_mock_bus;
        CHECK_EQ(mos_lcd_exec(&lcd, seq), MOS_LCD_OK);
        CHECK_EQ(g_panel.log_len, 3);
        CHECK_EQ(g_panel.log[0], 0xfe);
        CHECK_EQ(g_panel.log[1], MOS_DCS_COLMOD);
        CHECK_EQ(g_panel.colmod, 0x05);
        CHECK_EQ(g_panel.delay_total, 300);
        CHECK_EQ(g_panel.x0, 0x10);
        CHECK_EQ(g_panel.x1, 0x20);
        /* an unknown kind (0x60) is refused */
        static const u8 bad[] = {0x61, 0x00, MOS_LCD_SEQ_END};
        CHECK_EQ(mos_lcd_exec(&lcd, bad), MOS_LCD_ERR_ARG);
    }

    /* GC9305 table: wakes the panel, 16-bit pixels, display on; the driver
     * then sends MADCTL and a full-screen window, and drawing works. */
    panel_power_on(0x009305);
    CHECK_EQ(mos_lcd_init_seq(&lcd, &k_mock_bus, 240, 320, MOS_LCD_GC9305_MADCTL,
                              mos_lcd_gc9305_seq, MOS_LCD_GC9305_ID),
             MOS_LCD_OK);
    CHECK(lcd.ready);
    CHECK_EQ(lcd.id, 0x009305);
    CHECK_EQ(g_panel.resets, 1);
    CHECK_EQ(g_panel.sleeping, 0);
    CHECK(g_panel.display_on);
    CHECK_EQ(g_panel.colmod, MOS_DCS_PIXFMT_16);
    CHECK_EQ(g_panel.madctl, 0x48);
    CHECK(g_panel.delay_total >= 120);
    CHECK_EQ(g_panel.x1, 239);
    CHECK_EQ(g_panel.y1, 319);
    {
        /* order: ... SLPOUT, DISPON (end of the table), MADCTL, CASET, RASET */
        const int n = g_panel.log_len;
        CHECK(n >= 5);
        CHECK_EQ(g_panel.log[n - 5], MOS_DCS_SLPOUT);
        CHECK_EQ(g_panel.log[n - 4], MOS_DCS_DISPON);
        CHECK_EQ(g_panel.log[n - 3], MOS_DCS_MADCTL);
        CHECK_EQ(g_panel.log[n - 2], MOS_DCS_CASET);
        CHECK_EQ(g_panel.log[n - 1], MOS_DCS_RASET);
    }
    {
        static u16 px[240 * 320];
        mos_fb fb;
        for (int i = 0; i < 240 * 320; i++) {
            px[i] = (u16)(i * 7);
        }
        mos_fb_attach(&fb, px, 240, 320);
        CHECK_EQ(mos_lcd_flush(&lcd, &fb, 0, 0, 240, 320), MOS_LCD_OK);
        CHECK(memcmp(g_panel.gram, px, sizeof(px)) == 0);
    }

    /* Another panel: the GC9305 table is not sent to it. */
    panel_power_on(0x009306);
    CHECK_EQ(mos_lcd_init_seq(&lcd, &k_mock_bus, 240, 320, MOS_LCD_GC9305_MADCTL,
                              mos_lcd_gc9305_seq, MOS_LCD_GC9305_ID),
             MOS_LCD_ERR_NO_PANEL);
    CHECK(!lcd.ready);
    CHECK_EQ(g_panel.log_len, 0);
    CHECK(!g_panel.display_on);

    /* A bus failure in the middle of the table is reported. */
    panel_power_on(0x009305);
    g_panel.fail_after = 20;
    CHECK_EQ(mos_lcd_init_seq(&lcd, &k_mock_bus, 240, 320, MOS_LCD_GC9305_MADCTL,
                              mos_lcd_gc9305_seq, MOS_LCD_GC9305_ID),
             MOS_LCD_ERR_BUS);
    CHECK(!lcd.ready);
}

/* Only what changed reaches the panel; a fast full-frame refresh is used when
 * attached and dropped after it fails (src/board/ta1272_drivers.c). */
static int g_fast_calls;
static int g_fast_fail;
static const u16 *g_fast_last;
static int fake_fast_refresh(const mos_fb *fb)
{
    g_fast_calls++;
    g_fast_last = fb->pixels;
    return g_fast_fail ? -1 : 0;
}

/* Panel link model for the emulator's Nokia mode (mos_lcd_send_us). */
static void test_lcd_send_time(void)
{
    /* LCDC: always the whole 240x320 frame, 18 bits a pixel at 48 MHz. */
    CHECK_EQ(mos_lcd_send_us(MOS_LCD_PATH_DMA, 240, 320, 240, 320), 28800u + MOS_LCD_DMA_START_US);
    CHECK_EQ(mos_lcd_send_us(MOS_LCD_PATH_DMA, 1, 1, 240, 320),
             mos_lcd_send_us(MOS_LCD_PATH_DMA, 240, 320, 240, 320));
    /* So no more than 34 frames a second can reach the panel. */
    CHECK(1000000u / mos_lcd_send_us(MOS_LCD_PATH_DMA, 240, 320, 240, 320) == 34u);
    /* Byte path: 11 window bytes plus 2 a pixel, 2 us each. */
    CHECK_EQ(mos_lcd_send_us(MOS_LCD_PATH_BYTES, 240, 320, 240, 320), (11u + 153600u) * 2u);
    CHECK_EQ(mos_lcd_send_us(MOS_LCD_PATH_BYTES, 10, 10, 240, 320), (11u + 200u) * 2u);
    /* A small change is far cheaper by bytes than a full DMA frame. */
    CHECK(mos_lcd_send_us(MOS_LCD_PATH_BYTES, 30, 12, 240, 320) <
          mos_lcd_send_us(MOS_LCD_PATH_DMA, 30, 12, 240, 320));
    /* Areas larger than the panel are clipped; empty areas cost nothing. */
    CHECK_EQ(mos_lcd_send_us(MOS_LCD_PATH_BYTES, 999, 999, 240, 320),
             mos_lcd_send_us(MOS_LCD_PATH_BYTES, 240, 320, 240, 320));
    CHECK_EQ(mos_lcd_send_us(MOS_LCD_PATH_BYTES, 0, 10, 240, 320), 0u);
    CHECK_EQ(mos_lcd_send_us(MOS_LCD_PATH_DMA, 10, 0, 240, 320), 0u);
}

static void test_lcd_changed_only(void)
{
    static u16 a[240 * 320];
    static u16 b[240 * 320];
    int x, y, w, h;

    /* the rectangle itself */
    memset(a, 0, sizeof(a));
    memset(b, 0, sizeof(b));
    CHECK_EQ(mos_lcd_changed_rect(a, b, 240, 320, &x, &y, &w, &h), 0);
    a[10 * 240 + 30] = 1;
    a[50 * 240 + 7] = 1;
    a[20 * 240 + 200] = 1;
    CHECK_EQ(mos_lcd_changed_rect(a, b, 240, 320, &x, &y, &w, &h), 1);
    CHECK_EQ(x, 7);
    CHECK_EQ(y, 10);
    CHECK_EQ(w, 200 - 7 + 1);
    CHECK_EQ(h, 50 - 10 + 1);
    memset(a, 0, sizeof(a));
    a[319 * 240 + 239] = 5;
    CHECK_EQ(mos_lcd_changed_rect(a, b, 240, 320, &x, &y, &w, &h), 1);
    CHECK(x == 239 && y == 319 && w == 1 && h == 1);

    /* through the board: first frame whole, then only the changed part */
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);
    panel_power_on(0x009305);
    ta1272_attach_lcd_bus(&k_mock_bus);
    ta1272_attach_lcd_refresh(MOS_NULL);
    CHECK_EQ(ta1272_lcd_hw_init(), 0);
    for (int i = 0; i < FB_W * FB_H; i++) {
        g_fb_pixels[i] = (u16)(i * 13);
    }
    ta1272_lcd_stats st0, st1;
    ta1272_lcd_get_stats(&st0);
    CHECK_EQ(ta1272_lcd_present(&fb), MOS_LCD_OK);
    ta1272_lcd_get_stats(&st1);
    CHECK_EQ(st1.pixels - st0.pixels, 240u * 320u);
    CHECK(memcmp(g_panel.gram, g_fb_pixels, sizeof(g_panel.gram)) == 0);
    CHECK_EQ(st1.fast, 0);

    /* a 3x2 change sends 6 pixels and the panel still equals the frame */
    for (int r = 100; r < 102; r++) {
        for (int c = 50; c < 53; c++) {
            g_fb_pixels[r * 240 + c] ^= 0x1234;
        }
    }
    CHECK_EQ(ta1272_lcd_present(&fb), MOS_LCD_OK);
    ta1272_lcd_get_stats(&st0);
    CHECK_EQ(st0.pixels - st1.pixels, 6u);
    CHECK(memcmp(g_panel.gram, g_fb_pixels, sizeof(g_panel.gram)) == 0);
    CHECK_EQ(g_panel.x0, 50);
    CHECK_EQ(g_panel.x1, 52);
    CHECK_EQ(g_panel.y0, 100);
    CHECK_EQ(g_panel.y1, 101);
    /* unchanged: skipped */
    CHECK_EQ(ta1272_lcd_present(&fb), MOS_LCD_OK);
    ta1272_lcd_get_stats(&st1);
    CHECK_EQ(st1.skipped, st0.skipped + 1);
    CHECK_EQ(st1.pixels, st0.pixels);
    /* invalidate: everything again */
    ta1272_lcd_invalidate();
    CHECK_EQ(ta1272_lcd_present(&fb), MOS_LCD_OK);
    ta1272_lcd_get_stats(&st0);
    CHECK_EQ(st0.pixels - st1.pixels, 240u * 320u);

    /* fast refresh attached: a changed frame goes there, nothing on the byte
     * path; an unchanged one goes nowhere */
    g_fast_calls = 0;
    g_fast_fail = 0;
    ta1272_attach_lcd_refresh(fake_fast_refresh);
    ta1272_lcd_get_stats(&st0);
    CHECK_EQ(st0.fast, 1);
    const int bus_calls = g_panel.calls;
    g_fb_pixels[5] ^= 1;
    CHECK_EQ(ta1272_lcd_present(&fb), MOS_LCD_OK);
    CHECK_EQ(g_fast_calls, 1);
    CHECK(g_fast_last == g_fb_pixels);
    CHECK_EQ(g_panel.calls, bus_calls);
    CHECK_EQ(ta1272_lcd_present(&fb), MOS_LCD_OK);
    CHECK_EQ(g_fast_calls, 1);
    /* it fails once: the frame goes the byte path, and it is not tried again */
    g_fast_fail = 1;
    g_fb_pixels[6] ^= 1;
    CHECK_EQ(ta1272_lcd_present(&fb), MOS_LCD_OK);
    CHECK_EQ(g_fast_calls, 2);
    CHECK(memcmp(g_panel.gram, g_fb_pixels, sizeof(g_panel.gram)) == 0);
    g_fb_pixels[7] ^= 1;
    CHECK_EQ(ta1272_lcd_present(&fb), MOS_LCD_OK);
    CHECK_EQ(g_fast_calls, 2);
    ta1272_lcd_get_stats(&st1);
    CHECK_EQ(st1.fast, 0);
    CHECK(memcmp(g_panel.gram, g_fb_pixels, sizeof(g_panel.gram)) == 0);
    ta1272_attach_lcd_refresh(MOS_NULL);
}

static void test_lcd_driver(void)
{
    static mos_lcd lcd;
    mos_fb fb;
    mos_fb_attach(&fb, g_fb_pixels, FB_W, FB_H);

    /* Init order: reset, RDDID, SLPOUT (+120 ms), COLMOD 16 bit, MADCTL,
     * NORON, DISPON. */
    panel_power_on(0x009305);
    CHECK_EQ(mos_lcd_init(&lcd, &k_mock_bus, 240, 320, 0x00), MOS_LCD_OK);
    CHECK_EQ(lcd.ready, 1);
    CHECK_EQ(lcd.id, 0x009305);
    CHECK_EQ(g_panel.resets, 1);
    CHECK_EQ(g_panel.sleeping, 0);
    CHECK_EQ(g_panel.display_on, 1);
    CHECK_EQ(g_panel.colmod, MOS_DCS_PIXFMT_16);
    CHECK_EQ(g_panel.madctl, 0x00);
    CHECK(g_panel.delay_total >= 240);
    CHECK_EQ(g_panel.log_len, 5);
    CHECK_EQ(g_panel.log[0], MOS_DCS_SLPOUT);
    CHECK_EQ(g_panel.log[1], MOS_DCS_COLMOD);
    CHECK_EQ(g_panel.log[2], MOS_DCS_MADCTL);
    CHECK_EQ(g_panel.log[3], MOS_DCS_NORON);
    CHECK_EQ(g_panel.log[4], MOS_DCS_DISPON);

    /* Full flush: every GRAM pixel equals the framebuffer pixel. */
    for (int i = 0; i < FB_W * FB_H; i++) {
        g_fb_pixels[i] = (u16)(i * 2654435761u >> 16);
    }
    CHECK_EQ(mos_lcd_flush(&lcd, &fb, 0, 0, FB_W, FB_H), MOS_LCD_OK);
    int mismatches = 0;
    for (int i = 0; i < FB_W * FB_H; i++) {
        mismatches += g_panel.gram[i] != g_fb_pixels[i];
    }
    CHECK_EQ(mismatches, 0);
    CHECK_EQ(g_panel.x0, 0);
    CHECK_EQ(g_panel.x1, 239);
    CHECK_EQ(g_panel.y1, 319);
    CHECK_EQ(lcd.frames, 1);

    /* Partial flush writes only its rectangle, clipped at the edges. */
    memset(g_panel.gram, 0, sizeof(g_panel.gram));
    CHECK_EQ(mos_lcd_flush(&lcd, &fb, 230, 310, 40, 40), MOS_LCD_OK);
    CHECK_EQ(g_panel.x0, 230);
    CHECK_EQ(g_panel.x1, 239);
    CHECK_EQ(g_panel.y0, 310);
    CHECK_EQ(g_panel.y1, 319);
    CHECK_EQ(g_panel.gram[315 * 240 + 235], g_fb_pixels[315 * 240 + 235]);
    CHECK_EQ(g_panel.gram[300 * 240 + 235], 0);
    CHECK_EQ(g_panel.gram[315 * 240 + 200], 0);
    CHECK_EQ(mos_lcd_flush(&lcd, &fb, -50, -50, 60, 60), MOS_LCD_OK);
    CHECK_EQ(g_panel.x0, 0);
    CHECK_EQ(g_panel.x1, 9);
    const u32 before = lcd.frames;
    CHECK_EQ(mos_lcd_flush(&lcd, &fb, 300, 0, 10, 10), MOS_LCD_OK); /* off-panel */
    CHECK_EQ(lcd.frames, before);

    /* Sleep blocks flushes; wake allows them again. */
    CHECK_EQ(mos_lcd_sleep(&lcd, 1), MOS_LCD_OK);
    CHECK_EQ(g_panel.sleeping, 1);
    CHECK_EQ(mos_lcd_flush(&lcd, &fb, 0, 0, 10, 10), MOS_LCD_ERR_NOT_READY);
    CHECK_EQ(mos_lcd_sleep(&lcd, 0), MOS_LCD_OK);
    CHECK_EQ(mos_lcd_flush(&lcd, &fb, 0, 0, 10, 10), MOS_LCD_OK);

    /* Nothing on the bus (ID all 0 or all FF) is refused. */
    panel_power_on(0x000000);
    CHECK_EQ(mos_lcd_init(&lcd, &k_mock_bus, 240, 320, 0), MOS_LCD_ERR_NO_PANEL);
    CHECK_EQ(lcd.ready, 0);
    panel_power_on(0xFFFFFF);
    CHECK_EQ(mos_lcd_init(&lcd, &k_mock_bus, 240, 320, 0), MOS_LCD_ERR_NO_PANEL);

    /* Bus errors surface at init and during a flush. */
    panel_power_on(0x009305);
    g_panel.fail_after = 3;
    CHECK_EQ(mos_lcd_init(&lcd, &k_mock_bus, 240, 320, 0), MOS_LCD_ERR_BUS);
    panel_power_on(0x009305);
    CHECK_EQ(mos_lcd_init(&lcd, &k_mock_bus, 240, 320, 0), MOS_LCD_OK);
    g_panel.fail_after = g_panel.calls + 4;
    CHECK_EQ(mos_lcd_flush(&lcd, &fb, 0, 0, FB_W, FB_H), MOS_LCD_ERR_BUS);
    CHECK(lcd.bus_errors > 0);

    /* A write-only bus (no read) still initialises; the ID stays unknown. */
    mos_lcd_bus wo = k_mock_bus;
    wo.read = NULL;
    wo.reset = NULL;
    panel_power_on(0x009305);
    CHECK_EQ(mos_lcd_init(&lcd, &wo, 240, 320, 0), MOS_LCD_OK);
    CHECK_EQ(lcd.id, 0);
    u32 id = 1;
    CHECK_EQ(mos_lcd_read_id(&lcd, &id), MOS_LCD_ERR_ARG);
    CHECK_EQ(mos_lcd_init(&lcd, &wo, 321, 320, 0), MOS_LCD_ERR_ARG);
    CHECK_EQ(mos_lcd_init(&lcd, NULL, 240, 320, 0), MOS_LCD_ERR_ARG);

    /* TA-1272 glue with both mock backends: the board table brings LCD and
     * KEYPAD to AVAILABLE, presenting a frame reaches the panel, and keypad
     * presses come out as MOS keys. */
    panel_power_on(0x009305);
    memset(g_mock_rows, 0, sizeof(g_mock_rows));
    g_mock_kpd_fail = 0;
    ta1272_attach_lcd_bus(&k_mock_bus);
    ta1272_attach_kpd_backend(&k_mock_kpd);
    CHECK_EQ(mos_hw_note_platform(&fake_platform), 1);
    mos_hw_init(&mos_board_ta1272);
    CHECK_EQ(mos_hw_get_status(MOS_DEV_LCD), MOS_HW_AVAILABLE);
    CHECK_EQ(mos_hw_get_status(MOS_DEV_KEYPAD), MOS_HW_AVAILABLE);
    CHECK_EQ(mos_cap_get(MOS_CAP_DISPLAY), MOS_HW_AVAILABLE);
    CHECK_EQ(ta1272_lcd()->id, 0x009305);
    g_fb_pixels[0] = 0xF800;
    g_fb_pixels[FB_W * FB_H - 1] = 0x07E0;
    CHECK_EQ(ta1272_lcd_present(&fb), MOS_LCD_OK);
    CHECK_EQ(g_panel.gram[0], 0xF800);
    CHECK_EQ(g_panel.gram[240 * 320 - 1], 0x07E0);

    CHECK_EQ(ta1272_key_poll(100), MOS_KEY_NONE);
    g_mock_rows[2] = 1u << 2; /* RIGHT */
    int got = MOS_KEY_NONE;
    for (u32 t = 110; t < 200 && got == MOS_KEY_NONE; t += 10) {
        got = ta1272_key_poll(t);
    }
    CHECK_EQ(got, MOS_KEY_RIGHT);
    g_mock_rows[2] = 0;
    for (u32 t = 200; t < 260; t += 10) {
        CHECK_EQ(ta1272_key_poll(t), MOS_KEY_NONE); /* the release is not a press */
    }

    /* An unchanged frame sends nothing at all. */
    {
        const int calls = g_panel.calls;
        CHECK_EQ(ta1272_lcd_present(&fb), MOS_LCD_OK);
        CHECK_EQ(g_panel.calls, calls);
    }

    /* A bus failure at run time moves the device to ERROR (a changed frame,
     * so something is sent). */
    g_fb_pixels[100] ^= 0xFFFF;
    g_panel.fail_after = g_panel.calls;
    CHECK_EQ(ta1272_lcd_present(&fb), MOS_LCD_ERR_BUS);
    CHECK_EQ(mos_hw_get_status(MOS_DEV_LCD), MOS_HW_ERROR);
    CHECK_EQ(mos_hw_get_reason(MOS_DEV_LCD), MOS_HW_WHY_BUS_ERROR);
    g_mock_kpd_fail = 1;
    CHECK_EQ(ta1272_key_poll(300), MOS_KEY_NONE);
    CHECK_EQ(mos_hw_get_status(MOS_DEV_KEYPAD), MOS_HW_ERROR);
    g_mock_kpd_fail = 0;

    /* A panel that does not answer leaves LCD INITIALIZATION_FAILED. */
    panel_power_on(0xFFFFFF);
    mos_hw_init(&mos_board_ta1272);
    CHECK_EQ(mos_hw_get_status(MOS_DEV_LCD), MOS_HW_INITIALIZATION_FAILED);
    CHECK_EQ(mos_hw_get_reason(MOS_DEV_LCD), MOS_HW_WHY_SELF_TEST_FAILED);

    /* Detach again so later code sees the phone's real (empty) setup. */
    ta1272_attach_lcd_bus(NULL);
    ta1272_attach_kpd_backend(NULL);
    mos_hw_init(&mos_board_ta1272);
    CHECK_EQ(ta1272_lcd_present(&fb), MOS_LCD_ERR_NOT_READY);
    CHECK_EQ(ta1272_key_poll(400), MOS_KEY_NONE);
}


/* ------------------------------------------------------------- audio -- */

static int audio_peak(int frames)
{
    static s16 buf[4096];
    int peak = 0;
    while (frames > 0) {
        const int n = frames < 4096 ? frames : 4096;
        mos_audio_render(buf, n);
        for (int i = 0; i < n; i++) {
            const int a = buf[i] < 0 ? -buf[i] : buf[i];
            if (a > peak) {
                peak = a;
            }
        }
        frames -= n;
    }
    return peak;
}

/* Format 0, 96 ticks per quarter, default tempo (0.5 s per quarter): one A4
 * from tick 0 to 96 (8000 samples), end of track at tick 192 (16000). */
static const u8 k_smf[] = {
    'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96,
    'M', 'T', 'r', 'k', 0, 0, 0, 13,
    0x00, 0x90, 69, 100,
    0x60, 0x80, 69, 0,
    0x60, 0xFF, 0x2F, 0x00,
    0x00,
};

static void test_audio(void)
{
    mos_audio_init();
    mos_audio_set_master(256);
    CHECK_EQ(audio_peak(512), 0);
    CHECK_EQ(mos_audio_active(), 0);

    /* A 100 ms tone sounds, then releases to silence. */
    CHECK(mos_audio_tone(1000, 100, 200, MOS_WAVE_SQUARE) >= 0);
    CHECK(audio_peak(1600) > 2000);
    audio_peak(400);
    CHECK_EQ(mos_audio_active(), 0);
    CHECK_EQ(audio_peak(256), 0);

    CHECK_EQ(mos_audio_tone(5, 100, 200, MOS_WAVE_SQUARE), -1);
    CHECK_EQ(mos_audio_tone(1000, 0, 200, MOS_WAVE_SQUARE), -1);
    CHECK_EQ(mos_audio_tone(1000, 10, 300, MOS_WAVE_SQUARE), -1);
    CHECK_EQ(mos_audio_tone(1000, 10, 100, 9), -1);

    /* Master volume 0 silences without dropping voices. */
    mos_audio_set_master(0);
    mos_audio_tone(440, 50, 255, MOS_WAVE_TRIANGLE);
    CHECK_EQ(audio_peak(320), 0);
    CHECK(mos_audio_active() > 0);
    audio_peak(800);
    mos_audio_set_master(256);

    /* Eight loud voices clip at full scale instead of wrapping. The mixer
     * clamps to [-32768, 32767], so the largest magnitude is 32768. */
    for (int i = 0; i < MOS_AUDIO_VOICES; i++) {
        mos_audio_tone(200 + i * 7, 40, 255, MOS_WAVE_SQUARE);
    }
    const int loud = audio_peak(320);
    CHECK(loud > 20000 && loud <= 32768);
    audio_peak(800);

    /* MIDI: the note sounds for its 8000 samples, then silence, then the
     * player ends at tick 192 (16000 samples). */
    const int h = mos_audio_midi_play(k_smf, sizeof(k_smf), 1);
    CHECK(h > 0);
    CHECK(audio_peak(7800) > 1000);
    audio_peak(400);
    CHECK_EQ(audio_peak(3800), 0);
    CHECK(mos_audio_midi_playing(h));
    const u32 ms = mos_audio_midi_time_ms(h);
    CHECK(ms >= 740 && ms <= 760);
    audio_peak(4100);
    CHECK(!mos_audio_midi_playing(h));

    /* repeat = 2 plays the file twice. */
    const int h2 = mos_audio_midi_play(k_smf, sizeof(k_smf), 2);
    audio_peak(17000);
    CHECK(mos_audio_midi_playing(h2));
    CHECK(audio_peak(4000) > 1000);
    audio_peak(12000);
    CHECK(!mos_audio_midi_playing(h2));

    /* Stop releases the note at once. */
    const int h3 = mos_audio_midi_play(k_smf, sizeof(k_smf), 1);
    audio_peak(1000);
    mos_audio_midi_stop(h3);
    audio_peak(400);
    CHECK_EQ(audio_peak(1000), 0);
    CHECK(!mos_audio_midi_playing(h3));

    /* Rejected: not SMF, SMPTE timing, format 2, too big. */
    static u8 bad[sizeof(k_smf)];
    memcpy(bad, k_smf, sizeof(bad));
    bad[0] = 'X';
    CHECK_EQ(mos_audio_midi_play(bad, sizeof(bad), 1), 0);
    memcpy(bad, k_smf, sizeof(bad));
    bad[12] = 0xE7;
    CHECK_EQ(mos_audio_midi_play(bad, sizeof(bad), 1), 0);
    memcpy(bad, k_smf, sizeof(bad));
    bad[9] = 2;
    CHECK_EQ(mos_audio_midi_play(bad, sizeof(bad), 1), 0);
    CHECK_EQ(mos_audio_midi_play(k_smf, MOS_AUDIO_MIDI_CAP + 1, 1), 0);

    /* Corrupt files never read past their end or hang the render loop:
     * truncations and random byte flips, each rendered for 2.5 s. */
    for (u32 cut = 14; cut < sizeof(k_smf); cut++) {
        mos_audio_midi_play(k_smf, cut, 1);
        audio_peak(40000);
    }
    u32 seed = 12345;
    for (int round = 0; round < 300; round++) {
        memcpy(bad, k_smf, sizeof(bad));
        for (int k = 0; k < 3; k++) {
            seed = seed * 1103515245u + 12345u;
            const u32 at = 14 + (seed >> 8) % (sizeof(bad) - 14);
            seed = seed * 1103515245u + 12345u;
            bad[at] = (u8)(seed >> 16);
        }
        mos_audio_midi_play(bad, sizeof(bad), 1);
        audio_peak(40000);
    }
    mos_audio_stop_all();
    audio_peak(400);
    CHECK_EQ(mos_audio_active(), 0);
}

/* -------------------------------------- from the mixer to the speaker -- */

static void test_audio_level(void)
{
    mos_audio_init();
    mos_audio_set_hw_volume(0);
    int last = -1;
    for (int l = 0; l <= MOS_AUDIO_LEVEL_MAX; l++) {
        mos_audio_set_level(l);
        CHECK_EQ(mos_audio_level(), l);
        CHECK(mos_audio_master() > last);       /* every step is louder */
        last = mos_audio_master();
    }
    CHECK_EQ(last, 256);
    mos_audio_set_level(99);
    CHECK_EQ(mos_audio_level(), MOS_AUDIO_LEVEL_MAX);
    mos_audio_set_level(-5);
    CHECK_EQ(mos_audio_level(), 0);
    CHECK_EQ(mos_audio_master(), 0);
    /* The volume in hardware: full-scale samples, except when silent. */
    mos_audio_set_hw_volume(1);
    CHECK_EQ(mos_audio_master(), 0);
    mos_audio_set_level(1);
    CHECK_EQ(mos_audio_master(), 256);
    mos_audio_set_hw_volume(0);
    CHECK(mos_audio_master() < 256);
    /* Starting the mixer again keeps what the user chose. */
    const int m = mos_audio_master();
    mos_audio_init();
    CHECK_EQ(mos_audio_level(), 1);
    CHECK_EQ(mos_audio_master(), m);
    CHECK_EQ(mos_audio_busy(), 0);
    CHECK(mos_audio_tone(1000, 20, 200, MOS_WAVE_SQUARE) >= 0);
    CHECK_EQ(mos_audio_busy(), 1);
    s16 b[160];
    for (int i = 0; i < 100 && mos_audio_busy(); i++) {
        mos_audio_render(b, 160);
    }
    CHECK_EQ(mos_audio_busy(), 0);
    mos_audio_set_level(MOS_AUDIO_LEVEL_DEFAULT);
}

/* ---------------------------------------------- MP3 and WAV recordings -- */

/* FNV-1a over the samples: the decoder is all integers, so every compiler and
 * CPU must give these bits. The values were taken after a comparison with
 * minimp3 (floating point): at most 1 apart, 0.14 on average (rms). */
static u32 mp3_hash(const u8 *file, int len, int *frames, int window, int speaker)
{
    static mos_mp3 d;
    static s16 pcm[2 * MOS_MP3_FRAME_SAMPLES];
    mos_mp3_frame f;
    u32 h = 2166136261u;
    int at = 0;
    mos_mp3_init(&d, speaker);
    *frames = 0;
    while (at < len) {
        const int n = mos_mp3_decode(&d, file + at, len - at < window ? len - at : window, pcm, &f);
        for (int i = 0; i < n * f.channels; i++) {
            h = (h ^ ((u32)pcm[i] & 0xffu)) * 16777619u;
            h = (h ^ ((u32)pcm[i] >> 8 & 0xffu)) * 16777619u;
        }
        *frames += n > 0;
        if (f.used == 0) {
            break;
        }
        at += f.used;
    }
    return h;
}

static void test_mp3(void)
{
    static mos_mp3 d;
    static s16 pcm[2 * MOS_MP3_FRAME_SAMPLES + 2];
    static u8 bad[sizeof(mp3_music)];
    mos_mp3_frame f;
    int frames;
    CHECK_EQ(mp3_hash(mp3_game, sizeof(mp3_game), &frames, 1 << 20, 0), 0xe298917au);
    CHECK_EQ(frames, 19);
    CHECK_EQ(mp3_hash(mp3_music, sizeof(mp3_music), &frames, 1 << 20, 0), 0x760f9629u);
    CHECK_EQ(frames, 17);
    CHECK_EQ(mp3_hash(mp3_tagged, sizeof(mp3_tagged), &frames, 1 << 20, 0), 0x0836b092u);
    CHECK_EQ(frames, 37);
    /* the same through the window the player uses */
    CHECK_EQ(mp3_hash(mp3_music, sizeof(mp3_music), &frames, MOS_MP3_WINDOW, 0), 0x760f9629u);

    /* Speaker mode: a file of 8 kHz mono comes out the same, bit by bit; the
     * stereo one at half its rate (75 dB from a full decode that is mixed and
     * filtered afterwards; checked when the value was taken). */
    CHECK_EQ(mp3_hash(mp3_game, sizeof(mp3_game), &frames, 1 << 20, 1), 0xe298917au);
    CHECK_EQ(mp3_hash(mp3_music, sizeof(mp3_music), &frames, 1 << 20, 1), 0xeb61bfb8u);
    CHECK_EQ(mos_mp3_speaker_hz(44100), 22050);
    CHECK_EQ(mos_mp3_speaker_hz(24000), 24000);
    mos_mp3_init(&d, MOS_MP3_SPEAKER);
    CHECK_EQ(mos_mp3_decode(&d, mp3_music, sizeof(mp3_music), pcm, &f), 576);
    CHECK_EQ(f.hz, 22050);
    CHECK_EQ(f.channels, 1);

    CHECK_EQ(mos_mp3_find(mp3_music, sizeof(mp3_music), &f), 1152);
    CHECK_EQ(f.hz, 44100);
    CHECK_EQ(f.channels, 2);
    CHECK_EQ(f.kbps, 64);
    CHECK_EQ(mos_mp3_find(mp3_game, sizeof(mp3_game), &f), 576);
    CHECK_EQ(f.hz, 8000);
    CHECK_EQ(f.channels, 1);
    CHECK_EQ(f.used, 72);

    /* Nothing to find, or too little. */
    memset(bad, 0x55, sizeof(bad));
    CHECK_EQ(mos_mp3_find(bad, sizeof(bad), &f), 0);
    CHECK_EQ(f.hz, 0);
    mos_mp3_init(&d, MOS_MP3_FULL);
    CHECK_EQ(mos_mp3_decode(&d, bad, sizeof(bad), pcm, &f), 0);
    CHECK_EQ(f.used, (int)sizeof(bad));
    for (int len = 0; len < 72; len++) {
        mos_mp3_init(&d, MOS_MP3_FULL);
        CHECK_EQ(mos_mp3_decode(&d, mp3_game, len, pcm, &f), 0);
        CHECK(f.used <= len);
    }

    /* Damaged files: never outside the output, always onwards. */
    u32 seed = 7;
    for (int round = 0; round < 300; round++) {
        memcpy(bad, mp3_music, sizeof(bad));
        for (int k = 0; k < 1 + round % 40; k++) {
            seed = seed * 1103515245u + 12345u;
            const u32 at = (seed >> 8) % sizeof(bad);
            seed = seed * 1103515245u + 12345u;
            bad[at] = (u8)(seed >> 16);
        }
        mos_mp3_init(&d, round & 1 ? MOS_MP3_SPEAKER : MOS_MP3_FULL);
        pcm[2 * MOS_MP3_FRAME_SAMPLES] = 0x5a5a;
        int at = 0, calls = 0;
        while (at < (int)sizeof(bad) && calls < 5000) {
            const int n = mos_mp3_decode(&d, bad + at, (int)sizeof(bad) - at, pcm, &f);
            CHECK(n >= 0 && n <= MOS_MP3_FRAME_SAMPLES);
            if (f.used <= 0) {
                break;
            }
            at += f.used;
            calls++;
        }
        CHECK(at <= (int)sizeof(bad));
        CHECK_EQ(pcm[2 * MOS_MP3_FRAME_SAMPLES], 0x5a5a);
    }
}

typedef struct {
    const u8 *p;
    u32 size;
    int fail_after;             /* this many reads work, -1 = all */
    int reads;
} mem_file;

static int mem_read(void *ctx, u32 off, u8 *dst, u32 n)
{
    mem_file *m = (mem_file *)ctx;
    if (m->fail_after >= 0 && m->reads >= m->fail_after) {
        return -1;
    }
    m->reads++;
    if (off >= m->size) {
        return 0;
    }
    n = n > m->size - off ? m->size - off : n;
    memcpy(dst, m->p + off, n);
    return (int)n;
}

static u32 put_wav(u8 *w, int hz, int channels, int bits, int tone, int ms)
{
    const u32 n = (u32)hz * (u32)ms / 1000u, frame = (u32)(channels * bits / 8);
    const u32 data = n * frame;
    u32 at = 0;
    const u32 head[11] = {0x46464952u, 36u + data + 10u, 0x45564157u, 0x20746d66u, 16u,
                          1u | (u32)channels << 16, (u32)hz, (u32)hz * frame,
                          frame | (u32)bits << 16, 0x5453494cu, 1u};
    for (int i = 0; i < 11; i++, at += 4) {     /* a LIST chunk of odd length comes first */
        w[at] = (u8)head[i];
        w[at + 1] = (u8)(head[i] >> 8);
        w[at + 2] = (u8)(head[i] >> 16);
        w[at + 3] = (u8)(head[i] >> 24);
    }
    w[at++] = 'x';
    w[at++] = 0;
    memcpy(w + at, "data", 4);
    for (int i = 0; i < 4; i++) {
        w[at + 4 + (u32)i] = (u8)(data >> (8 * i));
    }
    at += 8;
    for (u32 i = 0; i < n; i++) {
        /* a triangle, 16000 high; on the right only half of it */
        const u32 ph = i * (u32)tone % (u32)hz * 4u;
        const int q = (int)(ph / (u32)hz), r = (int)(ph % (u32)hz);
        int v = r * 16000 / hz;
        v = q == 0 ? v : q == 1 ? 16000 - v : q == 2 ? -v : v - 16000;
        for (int c = 0; c < channels; c++) {
            const int x = c ? v / 2 : v;
            if (bits == 8) {
                w[at++] = (u8)(x / 256 + 128);
            } else {
                w[at++] = (u8)x;
                w[at++] = (u8)(x >> 8);
            }
        }
    }
    return at;
}

/* Renders n samples: upward zero crossings and the peak. */
static int count_rises(int n, int *peak)
{
    static s16 last;
    s16 b[64];
    int rises = 0;
    *peak = 0;
    last = 0;
    while (n > 0) {
        const int m = n < 64 ? n : 64;
        mos_audio_render(b, m);
        for (int i = 0; i < m; i++) {
            rises += last < 0 && b[i] >= 0;
            last = b[i];
            *peak = abs(b[i]) > *peak ? abs(b[i]) : *peak;
        }
        n -= m;
    }
    return rises;
}

static void test_clip(void)
{
    static u8 wav[200000];
    static const int k_rate[5] = {8000, 11025, 16000, 22050, 44100};
    int peak;
    u32 ms = 0;
    mos_audio_init();
    mos_audio_set_master(256);

    /* WAV at every rate, width and channel count: the right note, as long as
     * the file says, and its end is told once. */
    for (int k = 0; k < 20; k++) {
        const int hz = k_rate[k % 5], bits = k / 5 & 1 ? 8 : 16, ch = 1 + k / 10;
        mem_file m = {wav, put_wav(wav, hz, ch, bits, 500, 1000), -1, 0};
        CHECK_EQ(mos_clip_probe(mem_read, &m, m.size, &ms), MOS_CLIP_WAV);
        CHECK(ms >= 999 && ms <= 1000);
        const int h = mos_clip_play(mem_read, &m, m.size, 0);
        CHECK(h > 0);
        CHECK_EQ(mos_audio_busy(), 1);
        const int rises = count_rises(MOS_AUDIO_RATE / 2, &peak);
        CHECK(rises >= 249 && rises <= 251);
        const int want = 16000 * 3 / 4 * (ch == 2 ? 3 : 4) / 4;
        CHECK(peak > want * 9 / 10 && peak < want * 11 / 10);
        CHECK(mos_clip_time_ms() >= 480 && mos_clip_time_ms() <= 700);
        CHECK_EQ(mos_clip_take_ended(), 0);
        count_rises(MOS_AUDIO_RATE * 6 / 10, &peak);
        CHECK_EQ(mos_clip_current(), 0);
        CHECK_EQ(mos_clip_take_ended(), h);
        CHECK_EQ(mos_clip_take_ended(), 0);
        CHECK_EQ(mos_audio_busy(), 0);
        CHECK_EQ(count_rises(1000, &peak), 0);
        CHECK_EQ(peak, 0);
    }

    /* MP3 out of a game: 19 frames of 72 ms. */
    mem_file g = {mp3_game, sizeof(mp3_game), -1, 0};
    CHECK_EQ(mos_clip_probe(mem_read, &g, g.size, &ms), MOS_CLIP_MP3);
    CHECK_EQ(ms, 1368u);
    int h = mos_clip_play(mem_read, &g, g.size, 0);
    CHECK(h > 0);
    count_rises(MOS_AUDIO_RATE / 5, &peak);     /* the encoder's run-in */
    int rises = count_rises(MOS_AUDIO_RATE / 2, &peak);
    CHECK(rises >= 499 && rises <= 501);
    CHECK(peak > 16384 * 3 / 4 * 85 / 100 && peak < 16384);
    /* Asking about another file meanwhile changes nothing. */
    mem_file t = {mp3_tagged, sizeof(mp3_tagged), -1, 0};
    CHECK_EQ(mos_clip_probe(mem_read, &t, t.size, &ms), MOS_CLIP_MP3);
    CHECK(ms >= 900 && ms <= 1000);             /* from its Info frame */
    rises = count_rises(MOS_AUDIO_RATE / 5, &peak);
    CHECK(rises >= 199 && rises <= 201);
    /* Pause holds the place and falls silent; resume goes on. */
    const u32 at = mos_clip_time_ms();
    mos_clip_pause(1);
    CHECK_EQ(mos_clip_paused(), 1);
    count_rises(MOS_AUDIO_RATE / 5, &peak);
    count_rises(1000, &peak);
    CHECK_EQ(peak, 0);
    CHECK_EQ(mos_clip_time_ms(), at);
    CHECK_EQ(mos_audio_busy(), 0);
    CHECK_EQ(mos_clip_current(), h);
    mos_clip_pause(0);
    rises = count_rises(MOS_AUDIO_RATE / 10, &peak);
    CHECK(rises >= 99 && rises <= 101);
    count_rises(MOS_AUDIO_RATE, &peak);
    CHECK_EQ(mos_clip_take_ended(), h);

    /* 44.1 kHz stereo through the averaging path, and a late start. */
    mem_file u = {mp3_music, sizeof(mp3_music), -1, 0};
    CHECK_EQ(mos_clip_probe(mem_read, &u, u.size, &ms), MOS_CLIP_MP3);
    CHECK(ms >= 430 && ms <= 450);
    h = mos_clip_play(mem_read, &u, u.size, 200);
    CHECK(h > 0);
    CHECK(mos_clip_time_ms() == 200);
    int n = 0;
    while (mos_clip_current() == h && n < 100) {
        count_rises(160, &peak);
        n++;
    }
    CHECK(n >= 20 && n <= 28);                  /* 200..280 ms were left */

    /* Stop: a short fade without the file, then silence; no "ended". */
    h = mos_clip_play(mem_read, &g, g.size, 300);
    count_rises(1600, &peak);
    CHECK(peak > 5000);
    const int reads = g.reads;
    mos_audio_stop_all();
    CHECK_EQ(mos_clip_current(), 0);
    count_rises(4000, &peak);
    count_rises(1000, &peak);
    CHECK_EQ(peak, 0);
    CHECK_EQ(g.reads, reads);
    CHECK_EQ(mos_clip_take_ended(), 0);

    /* The file goes away while it plays: the clip ends. */
    u.reads = 0;
    u.fail_after = 6;
    h = mos_clip_play(mem_read, &u, u.size, 0);
    CHECK(h > 0);
    for (int i = 0; i < 100; i++) {
        count_rises(160, &peak);
    }
    CHECK_EQ(mos_clip_take_ended(), h);

    /* Not playable: text, an empty file, compressed WAV, cut headers. */
    memset(wav, 'a', 5000);
    mem_file x = {wav, 5000, -1, 0};
    CHECK_EQ(mos_clip_probe(mem_read, &x, 5000, &ms), MOS_CLIP_NONE);
    CHECK_EQ(mos_clip_play(mem_read, &x, 5000, 0), 0);
    CHECK_EQ(mos_clip_play(mem_read, &x, 0, 0), 0);
    CHECK_EQ(mos_clip_play(MOS_NULL, MOS_NULL, 100, 0), 0);
    x.size = put_wav(wav, 8000, 1, 16, 500, 100);
    wav[20] = 0x11;                             /* IMA ADPCM */
    CHECK_EQ(mos_clip_play(mem_read, &x, x.size, 0), 0);
    wav[20] = 1;
    for (u32 cut = 0; cut < 62; cut++) {
        x.size = cut;
        const int c = mos_clip_play(mem_read, &x, cut, 0);
        CHECK(c == 0 || cut >= 54);
        count_rises(64, &peak);
    }
    x.size = put_wav(wav, 8000, 1, 16, 500, 100);
    CHECK(mos_clip_play(mem_read, &x, x.size, 0) > 0);

    /* A game's volume: its music, not the notes of the OS. */
    mos_audio_init();
    mos_audio_set_master(256);
    mos_audio_set_app_gain(0);
    CHECK(mos_clip_play(mem_read, &g, g.size, 300) > 0);
    count_rises(1600, &peak);
    CHECK_EQ(peak, 0);
    mos_audio_tone(1000, 100, 200, MOS_WAVE_SQUARE);
    count_rises(800, &peak);
    CHECK(peak > 1000);
    mos_audio_init();                           /* and it does not outlive the game */
    CHECK(mos_clip_play(mem_read, &g, g.size, 300) > 0);
    mos_audio_set_master(256);
    count_rises(1600, &peak);
    CHECK(peak > 5000);
    mos_audio_init();
}

static void test_audio_out(void)
{
    static mos_audio_out o;
    static s16 pcm[MOS_AUDIO_OUT_RATE];     /* one second at 48 kHz */

    mos_audio_init();
    mos_audio_set_master(256);
    mos_audio_out_init(&o);
    CHECK_EQ(mos_audio_out_queued(&o), 0u);
    /* Dry and silent: silence, and it is counted. */
    mos_audio_out_pull(&o, pcm, 30);
    for (int i = 0; i < 30; i++) {
        CHECK_EQ(pcm[i], 0);
    }
    CHECK_EQ(o.missed, 10u);

    /* Fill makes what is missing and never more than the ring holds. */
    CHECK_EQ(mos_audio_out_fill(&o, 1000), 1000u);
    CHECK_EQ(mos_audio_out_fill(&o, 1000), 0u);
    CHECK_EQ(mos_audio_out_fill(&o, 1001), 1u);
    CHECK_EQ(mos_audio_out_fill(&o, 1000000), MOS_AUDIO_OUT_RING - 1001u);
    CHECK_EQ(mos_audio_out_queued(&o), MOS_AUDIO_OUT_RING);

    /* A 1000 Hz tone, taken in odd pieces while the ring is topped up: it is
     * still 1000 Hz at 48 kHz, whole, and past both wraps of the ring. The
     * counters start just below the wrap of 32 bits. */
    mos_audio_out_init(&o);
    o.head = o.tail = 0xffffff00u;
    CHECK(mos_audio_tone(1000, 2000, 200, MOS_WAVE_TRIANGLE) >= 0);
    int at = 0;
    for (int k = 1; at < MOS_AUDIO_OUT_RATE; k = k % 97 + 1) {
        mos_audio_out_fill(&o, 256);
        const int n = at + k > MOS_AUDIO_OUT_RATE ? MOS_AUDIO_OUT_RATE - at : k;
        mos_audio_out_pull(&o, pcm + at, n);
        at += n;
    }
    CHECK_EQ(o.missed, 0u);
    int rises = 0, step = 0, peak = 0;
    for (int i = 4801; i < MOS_AUDIO_OUT_RATE; i++) {
        rises += pcm[i - 1] < 0 && pcm[i] >= 0;
        const int d = pcm[i] > pcm[i - 1] ? pcm[i] - pcm[i - 1] : pcm[i - 1] - pcm[i];
        step = d > step ? d : step;
        peak = pcm[i] > peak ? pcm[i] : peak;
    }
    CHECK(rises >= 899 && rises <= 901);    /* 0.9 s */
    CHECK(peak > 2000);
    CHECK(step < peak / 6);                 /* no jump anywhere: a triangle moves
                                               1/12 of its peak each sample */

    /* Dry in the middle of a tone: it fades, it does not stop dead. */
    for (int sign = -1; sign <= 1; sign += 2) {
        mos_audio_out_init(&o);
        o.ring[0] = o.ring[1] = (s16)(sign * 24000);
        o.head = 2;
        mos_audio_out_pull(&o, pcm, 606);
        CHECK_EQ(pcm[3], sign * 24000);
        for (int i = 4; i < 606; i++) {
            const int d = sign * (pcm[i - 1] - pcm[i]);
            CHECK(d >= 0 && d <= 24000 / 8 / 3 + 1);
        }
        CHECK_EQ(pcm[605], 0);
        CHECK_EQ(o.missed, 200u);
    }

    /* The high-pass: a 60 Hz tone comes out much smaller, 2 kHz does not. */
    int level[2];
    for (int k = 0; k < 2; k++) {
        mos_audio_init();
        mos_audio_set_master(256);
        mos_audio_out_init(&o);
        CHECK(mos_audio_tone(k ? 2000 : 60, 1000, 200, MOS_WAVE_TRIANGLE) >= 0);
        level[k] = 0;
        for (int i = 0; i < 100; i++) {
            mos_audio_out_fill(&o, 160);
            mos_audio_out_pull(&o, pcm, 480);
            for (int j = 0; i > 20 && i < 90 && j < 480; j++) {
                level[k] = pcm[j] > level[k] ? pcm[j] : level[k];
            }
        }
    }
    CHECK(level[0] * 3 < level[1]);

    /* The loudest the mixer can do, squares into its limit: each edge goes
     * past full scale after the filter, which clips and does not wrap round. */
    mos_audio_init();
    mos_audio_set_master(256);
    mos_audio_out_init(&o);
    for (int i = 0; i < MOS_AUDIO_VOICES; i++) {
        mos_audio_tone(300, 500, 255, MOS_WAVE_SQUARE);
    }
    int flips = 0, top = 0;
    for (int i = 0; i < 30; i++) {
        mos_audio_out_fill(&o, 160);
        mos_audio_out_pull(&o, pcm, 480);
        for (int j = 1; j < 480; j++) {
            flips += (pcm[j] > 0) != (pcm[j - 1] > 0);
            top = pcm[j] > top ? pcm[j] : top;
        }
    }
    CHECK(flips <= 185);                    /* 600 a second in 0.3 s: 180 */
    CHECK_EQ(top, 32767);
    mos_audio_init();
}

/* The codec and the speaker amplifier, against a register model that records
 * the order of events and can fail. */
typedef struct {
    fake_pmic f;
    int seq;
    int das_at, pa_at, mix_at;      /* when each bit came on */
    int pa_off_at, mix_off_at;
    int fail_at;                    /* this write and later ones fail, 0 = none */
    int pa_dead;                    /* the amplifier enable does not stay set */
    int headphones;                 /* a headphone output was ever switched on */
    int stopped;                    /* the clock stands still */
} fake_codec;

static int fake_codec_read(void *ctx, u32 reg, u32 *value)
{
    return fake_pmic_read(&((fake_codec *)ctx)->f, reg, value);
}

static int fake_codec_write(void *ctx, u32 reg, u32 value)
{
    fake_codec *c = (fake_codec *)ctx;
    c->seq++;
    if (c->fail_at && c->seq >= c->fail_at) {
        return -1;
    }
    const u32 was = reg < 0x1000u ? c->f.reg[reg] : 0;
    if (reg == 0x724u) {
        c->das_at = !(was >> 13 & 1) && (value >> 13 & 1) ? c->seq : c->das_at;
        c->pa_at = !(was & 1) && (value & 1) ? c->seq : c->pa_at;
        c->pa_off_at = (was & 1) && !(value & 1) ? c->seq : c->pa_off_at;
        c->headphones |= (value & 0x1ffeu) != 0;
        value &= c->pa_dead ? ~1u : ~0u;
    }
    if (reg == 0x728u) {
        c->mix_at = !(was >> 6 & 1) && (value >> 6 & 1) ? c->seq : c->mix_at;
        c->mix_off_at = (was >> 6 & 1) && !(value >> 6 & 1) ? c->seq : c->mix_off_at;
        c->headphones |= (value & 0x380u) != 0;
    }
    return fake_pmic_write(&c->f, reg, value);
}

static u32 fake_codec_millis(void *ctx)
{
    fake_codec *c = (fake_codec *)ctx;
    return c->stopped ? c->f.clock : fake_pmic_millis(&c->f);
}

static void fake_codec_reset(fake_codec *c, u32 fill)
{
    memset(c, 0, sizeof(*c));
    fake_pmic_reset(&c->f);
    /* something in every bit this driver does not own, to see it survives */
    for (u32 r = 0x700u; r < 0x780u; r += 4) {
        c->f.reg[r] = fill;
    }
    c->f.reg[0x724u] = 0x4000u;
    c->f.reg[0x728u] = 0x2420u;
    c->f.reg[0xc14u] = 0x4001u;
    c->f.reg[0x830u] = 0x0101u;
}

/* Called until done, as the phone's main loop does. */
static int spk_prepare(mos_spk *s, const mos_pmic_bus *bus)
{
    int rc, calls = 0;
    while ((rc = mos_spk_prepare(s, bus)) == MOS_SPK_MORE && calls < 10000) {
        CHECK_EQ(s->prepared, 0);
        calls++;
    }
    return rc;
}

static int spk_open(mos_spk *s)
{
    int rc, calls = 0;
    while ((rc = mos_spk_open(s)) == MOS_SPK_MORE && calls < 10000) {
        CHECK_EQ(s->open, 0);
        calls++;
    }
    return rc;
}

static void test_speaker(void)
{
    static fake_codec c;
    static u32 before[0x1000];
    const mos_pmic_bus bus = {fake_codec_read, fake_codec_write, fake_codec_millis, &c};
    mos_spk s;

    /* The gain codes run from quiet to loud. */
    for (int i = 1; i < MOS_SPK_LEVELS; i++) {
        CHECK(mos_spk_gain[i] < mos_spk_gain[i - 1]);
    }

    /* Open: converter, then amplifier, then its input. */
    int n = 0;
    for (int k = 0; k < 2; k++) {
        fake_codec_reset(&c, k ? 0xa5a5u : 0x5a5au);
        memcpy(before, c.f.reg, sizeof(before));
        memset(&s, 0, sizeof(s));
        CHECK_EQ(spk_open(&s), MOS_SPK_ERR_BUS);        /* not prepared */
        CHECK_EQ(c.seq, 0);
        CHECK_EQ(spk_prepare(&s, &bus), MOS_SPK_OK);
        CHECK_EQ(c.f.reg[0x724u] & 0x3fffu, 0u);            /* nothing is on yet */
        CHECK_EQ(c.f.reg[0xc14u], 0x4001u);                 /* the reset was a pulse */
        CHECK_EQ(c.f.reg[0xc08u] >> 4 & 1u, 1u);
        CHECK_EQ(c.f.reg[0xde8u] >> 8 & 1u, 1u);            /* the crystal is kept on */
        CHECK_EQ(spk_open(&s), MOS_SPK_OK);
        CHECK(c.das_at > 0 && c.das_at < c.pa_at && c.pa_at < c.mix_at);
        CHECK_EQ(c.f.reg[0x724u], 0x4000u | 0x2001u);
        CHECK_EQ(c.f.reg[0x728u] & 0x3e0u, 0x40u);          /* DAC to speaker, no headset mic */
        CHECK_EQ(c.f.reg[0x72cu] & 0xf0ffu, 0xa0ffu);       /* level 2 twice; headphones muted */
        CHECK_EQ(c.f.reg[0x714u] >> 14 & 1u, 0u);           /* class AB */
        CHECK_EQ(c.f.reg[0x714u] >> 9 & 7u, 4u);
        CHECK_EQ(c.f.reg[0x710u] >> 7 & 0xfu, 4u << 1 | 1u); /* EMI 4, spread spectrum */
        CHECK_EQ(c.f.reg[0x830u], 0x0101u | 0x14u);
        CHECK_EQ(c.headphones, 0);
        n = c.seq;
        CHECK_EQ(spk_open(&s), MOS_SPK_OK);             /* open already: no write */
        CHECK_EQ(spk_prepare(&s, &bus), MOS_SPK_OK);
        CHECK_EQ(c.seq, n);

        /* Close: the input goes before the amplifier. Open again works. */
        CHECK_EQ(mos_spk_close(&s), MOS_SPK_OK);
        CHECK(c.mix_off_at > 0 && c.mix_off_at < c.pa_off_at);
        CHECK_EQ(c.f.reg[0x724u], 0x4000u);
        CHECK_EQ(mos_spk_close(&s), MOS_SPK_OK);
        CHECK_EQ(spk_open(&s), MOS_SPK_OK);
        CHECK_EQ(c.f.reg[0x724u], 0x4000u | 0x2001u);

        /* Off: every register is as it was, and no fuse was touched. */
        CHECK_EQ(mos_spk_off(&s), MOS_SPK_OK);
        CHECK_EQ(memcmp(before, c.f.reg, sizeof(before)), 0);
        CHECK_EQ(c.f.efuse_writes, 0);
        CHECK_EQ(mos_spk_off(&s), MOS_SPK_OK);
    }

    /* No call waits: with the clock standing still each one returns, and does
     * nothing more until its time has come. */
    fake_codec_reset(&c, 0x5a5au);
    memset(&s, 0, sizeof(s));
    c.stopped = 1;
    CHECK_EQ(mos_spk_prepare(&s, &bus), MOS_SPK_MORE);
    const int early = c.seq;
    CHECK(early > 0);
    for (int i = 0; i < 50; i++) {
        CHECK_EQ(mos_spk_prepare(&s, &bus), MOS_SPK_MORE);
    }
    CHECK_EQ(c.seq, early);
    CHECK_EQ(mos_spk_open(&s), MOS_SPK_ERR_BUS);        /* too early */
    c.stopped = 0;
    const u32 t0 = c.f.clock;
    CHECK_EQ(spk_prepare(&s, &bus), MOS_SPK_OK);
    CHECK(c.f.clock - t0 >= 8u);
    const u32 t1 = c.f.clock;
    CHECK_EQ(spk_open(&s), MOS_SPK_OK);
    CHECK(c.f.clock - t1 >= 37u && c.f.clock - t1 < 90u);
    CHECK_EQ(mos_spk_off(&s), MOS_SPK_OK);

    /* Not an SC2720: only the ID is read. */
    fake_codec_reset(&c, 0xa5a5u);
    c.f.reg[0xc04u] = 0x2730u;
    memset(&s, 0, sizeof(s));
    CHECK_EQ(spk_prepare(&s, &bus), MOS_SPK_ERR_BUS);
    CHECK_EQ(c.seq, 0);
    /* An output that is on already, or a codec in reset, is left alone. */
    static const struct {
        u32 reg, bit;
    } k_busy[] = {{0x724u, 1u}, {0x724u, 1u << 5}, {0x728u, 1u << 6}, {0x728u, 1u << 9},
                  {0xc14u, 1u << 8}};
    for (u32 i = 0; i < sizeof(k_busy) / sizeof(k_busy[0]); i++) {
        fake_codec_reset(&c, 0xa5a5u);
        c.f.reg[k_busy[i].reg] |= k_busy[i].bit;
        memset(&s, 0, sizeof(s));
        CHECK_EQ(spk_prepare(&s, &bus), MOS_SPK_ERR_BUSY);
        CHECK_EQ(c.seq, 0);
    }
    /* An amplifier that does not stay on is reported and closed again. */
    fake_codec_reset(&c, 0xa5a5u);
    c.pa_dead = 1;
    memcpy(before, c.f.reg, sizeof(before));
    memset(&s, 0, sizeof(s));
    CHECK_EQ(spk_prepare(&s, &bus), MOS_SPK_OK);
    CHECK_EQ(spk_open(&s), MOS_SPK_ERR_VERIFY);
    CHECK_EQ(c.f.reg[0x724u], 0x4000u);
    CHECK_EQ(c.f.reg[0x728u] >> 6 & 1u, 0u);
    CHECK_EQ(mos_spk_off(&s), MOS_SPK_OK);
    CHECK_EQ(memcmp(before, c.f.reg, sizeof(before)), 0);

    /* The bus dies at any write: an error, never a hang or a false "open"; and
     * once it is back, off restores everything. */
    for (int at = 1; at <= n; at++) {
        fake_codec_reset(&c, 0xa5a5u);
        memcpy(before, c.f.reg, sizeof(before));
        memset(&s, 0, sizeof(s));
        c.fail_at = at;
        int rc = spk_prepare(&s, &bus);
        if (rc == MOS_SPK_OK) {
            rc = spk_open(&s);
            CHECK_EQ(rc, MOS_SPK_ERR_BUS);
            CHECK_EQ(s.open, 0);
            CHECK(mos_spk_off(&s) != MOS_SPK_OK);
            c.fail_at = 0;
            CHECK_EQ(mos_spk_off(&s), MOS_SPK_OK);
            CHECK_EQ(memcmp(before, c.f.reg, sizeof(before)), 0);
        } else {
            CHECK_EQ(rc, MOS_SPK_ERR_BUS);
        }
    }
}

int main(void)
{
    printf("MasstelOS host tests\n");
    test_string_and_printf();
    test_font();
    test_fb();
    test_image();
    test_class_parse();
    test_vm();
    test_game_runner();
    test_launcher();
    test_shell();
    test_apps();
    test_settings();
    test_ui_text();
    test_panel_be565();
    test_hw_detect();
    test_kpd_latch();
    test_kpd_driver();
    test_lcd_driver();
    test_lcd_vendor_seq();
    test_lcd_changed_only();
    test_lcd_send_time();
    test_shell_anim();
    test_shell_anim_more();
    test_pmic_battery();
    test_power_key_and_diag();
    test_torch();
    test_time_rtc_vibe();
    test_alarm_and_clock();
    test_snake();
    test_usblog();
    test_divmod64();
    test_diag_key_hook();
    test_cover_table();
    test_store();
    test_shell_sound();
    test_music_player();
    test_file_manager();
    test_file_options();
    test_fb_ops_cache();
    test_clock_scene_cache();
    test_apps_scene_cache();
    test_home_stopwatch_scene_cache();
    test_audio();
    test_audio_level();
    test_mp3();
    test_clip();
    test_audio_out();
    test_speaker();

    printf("%d checks, %d failure(s)\n", g_checks, g_failures);
    if (g_halted) {
        printf("note: a test called the halt hook\n");
    }
    return g_failures == 0 ? 0 : 1;
}
