/* MasstelOS - read-only MCR probe.
 *
 * Feeds a real file to the MCR parser and validator, then asks the backend
 * registry what it would do with it. It never executes anything from the file
 * and it never writes to it. Host tool only (uses stdio).
 *
 *   build/mcrprobe "D:/Downloads/Tank City 240x320.vxp"
 */
#include <stdio.h>
#include <stdlib.h>

#include "mcr.h"
#include "mcr_vxp.h"
#include "mcr_backend.h"

static const char *fmt(mcr_format f) { return mcr_format_name(f); }

int main(int argc, char **argv)
{
    FILE *f;
    long len;
    u8 *buf;
    size_t got;
    mcr_meta meta;
    mcr_status st;
    u32 bad = 0;
    mcr_backend be_elf, be_test, be_none;
    mcr_backend_registry reg;
    const mcr_backend *pick;
    const char *why = MOS_NULL;
    u16 i;

    if (argc < 2) {
        fprintf(stderr, "usage: %s <file.vxp>\n", argv[0]);
        return 2;
    }
    f = fopen(argv[1], "rb");
    if (f == MOS_NULL) {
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
    if (buf == MOS_NULL) {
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
    printf("\n== parser ==\n");
    printf("status          : %s (%d)\n", mcr_status_text(st), (int)st);
    printf("format          : %s\n", fmt(meta.format));
    printf("is_elf          : %d\n", (int)meta.is_elf);
    printf("e_type/e_machine: %u / %u\n", (unsigned)meta.e_type, (unsigned)meta.e_machine);
    printf("arch            : %s\n", mcr_arch_name(meta.arch));
    printf("has vm_res/interp/symtab\n");
    printf("                  %d / %d / %d\n", (int)meta.has_vm_res,
           (int)meta.has_interp, (int)meta.has_symtab);
    printf("vm_entry found  : %d (value=0x%x size=%u)\n", (int)meta.has_entry_symbol,
           (unsigned)meta.entry_value, (unsigned)meta.entry_size);
    printf("end marker      : %d\n", (int)meta.has_end_marker);
    printf("resources       : %u\n", (unsigned)meta.res_count);
    for (i = 0; i < meta.res_count && i < 8; i++) {
        const mcr_res_entry *r = mcr_meta_res(&meta, i);
        if (r != MOS_NULL) {
            printf("  [%u] %-16s off=0x%x size=%u\n", (unsigned)i, r->name,
                   (unsigned)r->offset, (unsigned)r->size);
        }
    }

    st = mcr_vxp_validate(buf, (u32)len, &meta, &bad);
    printf("\n== validator ==\n");
    printf("status          : %s (%d) bad_offset=0x%x\n", mcr_status_text(st), (int)st,
           (unsigned)bad);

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
