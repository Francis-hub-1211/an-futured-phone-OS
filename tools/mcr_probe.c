/* MasstelOS - read-only MCR probe.
 *
 * Feeds a real file to the MCR parser, the packed-container parser and the
 * backend registry, and prints what MCR would do with it. It never executes
 * anything from the file and never writes to it.
 *
 *   build/mcrprobe "path/to/app.vxp"
 *   build/mcrprobe "path/to/app.vxp" --dump-ro out.bin
 *
 * Host tool only (stdio, malloc for the file image).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mcr.h"
#include "mcr_container.h"
#include "mcr_vxp.h"
#include "mcr_backend.h"

static const char *fmt(mcr_format f) { return mcr_format_name(f); }

static void dump_ro(const mcr_container *c, const u8 *buf, const char *path)
{
    u8 *ro;
    mcr_status st;
    FILE *f;
    u32 i;

    if (c->ro_out == 0) {
        printf("dump            : nothing to dump\n");
        return;
    }
    ro = (u8 *)malloc(c->ro_out);
    if (ro == NULL) {
        printf("dump            : out of memory\n");
        return;
    }
    st = mcr_container_read_ro(c, buf, c->file_size, ro, c->ro_out);
    if (st != MCR_OK) {
        printf("dump            : inflate failed: %s\n", mcr_status_text(st));
        free(ro);
        return;
    }
    f = fopen(path, "wb");
    if (f == NULL) {
        printf("dump            : cannot open %s\n", path);
        free(ro);
        return;
    }
    fwrite(ro, 1, c->ro_out, f);
    fclose(f);
    printf("dump            : wrote %u bytes to %s\n", (unsigned)c->ro_out, path);
    printf("dump first 16   : ");
    for (i = 0; i < 16 && i < c->ro_out; i++) {
        printf("%02x ", ro[i]);
    }
    printf("\n");
    free(ro);
}

int main(int argc, char **argv)
{
    FILE *f;
    long len;
    u8 *buf;
    size_t got;
    mcr_meta meta;
    mcr_container c;
    mcr_status st;
    u32 bad = 0;
    mcr_backend be_elf, be_test, be_none;
    mcr_backend_registry reg;
    const mcr_backend *pick;
    const char *why = MOS_NULL;
    const char *dump_path = NULL;
    u16 i;

    if (argc < 2) {
        fprintf(stderr, "usage: %s <file.vxp> [--dump-ro out.bin]\n", argv[0]);
        return 2;
    }
    if (argc >= 4 && strcmp(argv[2], "--dump-ro") == 0) {
        dump_path = argv[3];
    }
    f = fopen(argv[1], "rb");
    if (f == NULL) {
        fprintf(stderr, "cannot open: %s\n", argv[1]);
        return 2;
    }
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0) {
        fclose(f);
        fprintf(stderr, "empty or unreadable file\n");
        return 2;
    }
    buf = (u8 *)malloc((size_t)len);
    if (buf == NULL) {
        fclose(f);
        fprintf(stderr, "out of memory for %ld bytes\n", len);
        return 2;
    }
    got = fread(buf, 1, (size_t)len, f);
    fclose(f);
    if (got != (size_t)len) {
        free(buf);
        fprintf(stderr, "short read\n");
        return 2;
    }

    printf("file            : %s\n", argv[1]);
    printf("size            : %ld bytes\n", len);
    printf("first 8 bytes   : %02x %02x %02x %02x %02x %02x %02x %02x\n",
           buf[0], buf[1], buf[2], buf[3], buf[4], buf[5], buf[6], buf[7]);

    st = mcr_vxp_parse(buf, (u32)len, &meta);
    printf("\n== ELF VXP parser ==\n");
    printf("status          : %s (%d)\n", mcr_status_text(st), (int)st);
    printf("format          : %s\n", fmt(meta.format));

    st = mcr_container_parse(buf, (u32)len, &c);
    printf("\n== packed container ==\n");
    printf("status          : %s (%d)\n", mcr_status_text(st), (int)st);
    printf("kind            : %s\n", mcr_container_kind(&c));
    if (c.packed) {
        printf("ro stream       : off=0x%x size=%u -> %u bytes\n",
               (unsigned)c.ro_off, (unsigned)c.ro_size, (unsigned)c.ro_out);
        printf("rw stream       : off=0x%x size=%u -> %u bytes\n",
               (unsigned)c.rw_off, (unsigned)c.rw_size, (unsigned)c.rw_out);
        printf("zi (bss)        : %u bytes\n", (unsigned)c.zi_size);
        printf("resources       : off=0x%x size=%u count=%u\n",
               (unsigned)c.res_off, (unsigned)c.res_size, (unsigned)c.res_count);
        printf("tags            : off=0x%x count=%u\n",
               (unsigned)c.tags_off, (unsigned)c.tag_count);
        printf("end block       : off=0x%x signature=%s\n",
               (unsigned)c.end_off, c.sig_present ? "present" : "all zero");
        printf("app name        : %s\n", c.name[0] ? c.name : "(none)");
        printf("developer       : %s\n", c.developer[0] ? c.developer : "(none)");
        printf("ram (tag 0x0f)  : %u KB\n", (unsigned)c.ram_kb);
        printf("filetype 0x21   : %u   zipped 0x22: %u\n",
               (unsigned)c.filetype, (unsigned)c.zipped);
        printf("screen 0x10     : 0x%08x\n", (unsigned)c.screen_raw);
        printf("mre api groups  : %u\n", (unsigned)c.api_count);
        for (i = 0; i < c.res_count && i < 6; i++) {
            const mcr_pk_res *r = mcr_container_res_at(&c, i);
            if (r != NULL) {
                printf("  res %-16s off=0x%x size=%u\n", mcr_container_res_name(&c, r),
                       (unsigned)r->offset, (unsigned)r->size);
            }
        }
        if (c.res_count > 6) {
            printf("  ... %u more\n", (unsigned)(c.res_count - 6));
        }
        if (dump_path != NULL) {
            dump_ro(&c, buf, dump_path);
        }
    }

    mcr_backend_builtins(&be_elf, &be_test, &be_none);
    mcr_backend_registry_init(&reg);
    mcr_backend_register(&reg, &be_elf);
    mcr_backend_register(&reg, &be_none);
    printf("\n== backend (no test backend allowed) ==\n");
    pick = mcr_backend_pick(&reg, &meta, &why);
    if (pick == MOS_NULL) {
        printf("refused         : %s\n", why != MOS_NULL ? why : "?");
    } else {
        printf("picked          : %s (%s)\n", pick->name, pick->why);
    }

    free(buf);
    return 0;
}
