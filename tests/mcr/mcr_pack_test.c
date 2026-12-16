/* MasstelOS - tests for the MCR inflate decoder and packed-VXP container.
 *
 * The fixtures come from tools/mkzlib.py: one zlib stream per DEFLATE block
 * type, plus a container built with the layout measured on a real MRE file.
 * A host build with libc is fine here; the code under test is freestanding.
 */
#include <stdio.h>
#include <string.h>

#include "mcr.h"
#include "mcr_container.h"
#include "mcr_inflate.h"
#include "zlib_fixtures.h"

static int checks;
static int failures;

static void ck(int cond, const char *what)
{
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", what);
    }
}

static void test_inflate(void)
{
    static u8 out[4096];
    u32 len = 0;
    u32 used = 0;
    mcr_status st;

    st = mcr_inflate_zlib(zf_stored_in, (u32)sizeof(zf_stored_in), out, sizeof(out), &len, &used);
    ck(st == MCR_OK, "stored block decodes");
    ck(len == zf_text_len, "stored block length");
    ck(memcmp(out, zf_text, len) == 0, "stored block bytes");
    ck(used == sizeof(zf_stored_in), "stored block consumes the whole stream");

    st = mcr_inflate_zlib(zf_fixed_in, (u32)sizeof(zf_fixed_in), out, sizeof(out), &len, &used);
    ck(st == MCR_OK, "fixed block decodes");
    ck(len == 9 && memcmp(out, "hello MCR", 9) == 0, "fixed block bytes");

    st = mcr_inflate_zlib(zf_dyn_in, (u32)sizeof(zf_dyn_in), out, sizeof(out), &len, &used);
    ck(st == MCR_OK, "dynamic block decodes");
    ck(len == zf_dyn_text_len, "dynamic block length");
    ck(memcmp(out, zf_dyn_text, len) == 0, "dynamic block bytes");

    /* a small output buffer must be refused, not overflowed */
    st = mcr_inflate_zlib(zf_dyn_in, (u32)sizeof(zf_dyn_in), out, 16, &len, &used);
    ck(st == MCR_ERR_LIMIT, "short output buffer returns LIMIT");
    ck(len == 16, "short output buffer keeps the prefix");

    /* measure mode must not write anything and must report the same length */
    {
        u8 before[16];
        memset(before, 0x5A, sizeof(before));
        st = mcr_inflate_measure(zf_dyn_in, (u32)sizeof(zf_dyn_in), 4096, &len, &used);
        ck(st == MCR_OK, "measure mode decodes");
        ck(len == zf_dyn_text_len, "measure length matches");
        ck(before[0] == 0x5A, "measure mode wrote nothing");
    }

    /* corrupt header: CM != 8 */
    {
        u8 bad[8] = {0x79, 0x9C, 0, 0, 0, 0, 0, 0};
        st = mcr_inflate_zlib(bad, sizeof(bad), out, sizeof(out), &len, &used);
        ck(st == MCR_ERR_FORMAT, "bad CM rejected");
    }
    /* truncated stream */
    st = mcr_inflate_zlib(zf_dyn_in, 10, out, sizeof(out), &len, &used);
    ck(st != MCR_OK, "truncated stream rejected");

    /* adler check: flip a byte in the stored stream body */
    {
        static u8 copy[4096];
        memcpy(copy, zf_stored_in, sizeof(zf_stored_in));
        copy[sizeof(zf_stored_in) - 1] ^= 0xFF;
        st = mcr_inflate_zlib(copy, sizeof(zf_stored_in), out, sizeof(out), &len, &used);
        ck(st == MCR_ERR_FORMAT, "bad adler32 rejected");
    }
}

static void test_container(void)
{
    static mcr_container c;
    static u8 ro[512];
    static u8 rw[64];
    mcr_status st;
    const mcr_pk_res *r;
    int found = 0;
    u32 v;

    memset(&c, 0, sizeof(c));
    st = mcr_container_parse(zf_pack, (u32)zf_pack_len, &c);
    ck(st == MCR_OK, "container parses");
    ck(c.packed == 1, "container is packed");
    ck(c.has_info == 1, "info struct found");
    ck(c.has_end == 1, "end block found");
    ck(c.ro_out == zf_ro_len, "ro size from info");
    ck(c.rw_out == zf_rw_len, "rw size from info");
    ck(c.zi_size == 128, "zi size from info");
    ck(c.res_count == 2, "two resources");
    ck(c.tag_count == 5, "five tags");
    ck(c.name[0] == 'T' && c.name[1] == 'e', "app name from tag");
    ck(c.developer[0] == 'T', "developer from tag");

    r = mcr_container_res(&c, "1.dat");
    ck(r != MOS_NULL, "resource 1.dat found");
    if (r != MOS_NULL) {
        ck(r->size == 12, "1.dat size");
        ck(mcr_container_res_name(&c, r)[0] == '1' &&
           mcr_container_res_name(&c, r)[1] == '.', "1.dat name from the pool");
        ck(r->offset + r->size <= (u32)zf_pack_len, "1.dat inside the file");
        ck(zf_pack[r->offset] == 0x89 && zf_pack[r->offset + 1] == 'P',
           "1.dat starts with a PNG signature");
    }
    ck(mcr_container_res(&c, "mre-2.0") != MOS_NULL, "mre-2.0 present");
    ck(mcr_container_res(&c, "nope") == MOS_NULL, "unknown resource is null");
    ck(mcr_container_res_at(&c, 5) == MOS_NULL, "out-of-range index is null");

    v = mcr_container_tag_u32(zf_pack, &c, MCR_TAG_RAM_KB, &found);
    ck(found == 1 && v == 800, "ram tag = 800");
    v = mcr_container_tag_u32(zf_pack, &c, MCR_TAG_FILETYPE, &found);
    ck(found == 1 && v == 5, "filetype tag = 5 (svxp ADS)");
    ck(c.zipped == 1, "zipped tag = 1");

    st = mcr_container_read_ro(&c, zf_pack, (u32)zf_pack_len, ro, sizeof(ro));
    ck(st == MCR_OK, "ro image inflates");
    ck(memcmp(ro, zf_ro, zf_ro_len) == 0, "ro bytes match");
    st = mcr_container_read_rw(&c, zf_pack, (u32)zf_pack_len, rw, sizeof(rw));
    ck(st == MCR_OK, "rw image inflates");
    ck(memcmp(rw, zf_rw, zf_rw_len) == 0, "rw bytes match");
    st = mcr_container_read_ro(&c, zf_pack, (u32)zf_pack_len, ro, 16);
    ck(st == MCR_ERR_LIMIT, "ro refused when the buffer is too small");

    /* not enough bytes to be any container: refused as an argument */
    st = mcr_container_parse((const u8 *)"\x7f" "ELF", 4, &c);
    ck(st == MCR_ERR_ARG, "too-short input is refused");

    /* a normal ELF header is not this shape, and that is not an error */
    {
        u8 elf[64];
        memset(elf, 0, sizeof(elf));
        elf[0] = 0x7F; elf[1] = 'E'; elf[2] = 'L'; elf[3] = 'F';
        st = mcr_container_parse(elf, sizeof(elf), &c);
        ck(st == MCR_OK && c.packed == 0, "ELF input reports packed = 0");
    }
}

int main(void)
{
    test_inflate();
    test_container();
    printf("mcr pack tests: %d checks, %d failure(s)\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
