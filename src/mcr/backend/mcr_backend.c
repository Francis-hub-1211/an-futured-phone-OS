/* MasstelOS - MCR ExecutionBackend registry. */
#include "mcr_backend.h"
#include "mcr_api.h"

/* ---- built-in: MRE ELF (ARM/Thumb) -------------------------------------- */

static int elf_can_run(const mcr_meta *meta, const char **why)
{
    if (meta == MOS_NULL) {
        if (why != MOS_NULL) *why = "no metadata";
        return 0;
    }
    if (meta->format != MCR_FMT_ELF_VXP) {
        if (why != MOS_NULL) *why = "not an ELF-VXP file";
        return 0;
    }
    if (!meta->has_entry_symbol) {
        if (why != MOS_NULL) *why = "no vm_entry symbol";
        return 0;
    }
    if (meta->entry_size == 0) {
        if (why != MOS_NULL) *why = "vm_entry has no size";
        return 0;
    }
    if (meta->arch != MCR_ARCH_ARM && meta->arch != MCR_ARCH_THUMB) {
        if (why != MOS_NULL) *why = "entry state unknown";
        return 0;
    }
    if (why != MOS_NULL) *why = MOS_NULL;
    return 1;
}

static mcr_status elf_start(void *ctx, const mcr_meta *meta)
{
    (void)ctx;
    (void)meta;
    /* The file is understood; the code inside it is not runnable here:
     *   - it calls the MRE kernel (vm_* API) through a table the app expects
     *     to find at load time, which MCR does not implement,
     *   - running ARM code imported from a MediaTek image on a different SoC
     *     needs a CPU interpreter. MCR does not ship one, and shipping a
     *     half-interpreter would be a compatibility claim without evidence. */
    return MCR_ERR_UNSUPPORTED;
}

/* ---- built-in: host test backend ----------------------------------------- */

static int test_can_run(const mcr_meta *meta, const char **why)
{
    if (meta == MOS_NULL || meta->format != MCR_FMT_ELF_VXP) {
        if (why != MOS_NULL) *why = "test backend needs a parsed VXP";
        return 0;
    }
    if (why != MOS_NULL) *why = MOS_NULL;
    return 1;
}

static mcr_status test_start(void *ctx, const mcr_meta *meta)
{
    (void)ctx;
    (void)meta;
    return MCR_OK;   /* proves the lifecycle, runs no guest code */
}

static mcr_status test_tick(void *ctx)
{
    (void)ctx;
    return MCR_OK;
}

static mcr_status test_stop(void *ctx)
{
    (void)ctx;
    return MCR_OK;
}

/* ---- built-in: refuse everything ---------------------------------------- */

static int none_can_run(const mcr_meta *meta, const char **why)
{
    (void)meta;
    if (why != MOS_NULL) *why = "no execution backend for this format";
    return 0;
}

void mcr_backend_builtins(mcr_backend *elf_arm, mcr_backend *test, mcr_backend *none)
{
    if (elf_arm != MOS_NULL) {
        elf_arm->name = "mre-elf-arm";
        elf_arm->why = "ARM/Thumb MRE code: interpreter and MRE kernel calls missing";
        elf_arm->can_run = elf_can_run;
        elf_arm->start = elf_start;
        elf_arm->tick = MOS_NULL;
        elf_arm->stop = MOS_NULL;
        elf_arm->status = MCR_API_BLOCKED;
    }
    if (test != MOS_NULL) {
        test->name = "host-test";
        test->why = "test-only backend: no guest code runs";
        test->can_run = test_can_run;
        test->start = test_start;
        test->tick = test_tick;
        test->stop = test_stop;
        test->status = MCR_API_PARTIAL;
    }
    if (none != MOS_NULL) {
        none->name = "none";
        none->why = "refuses every file";
        none->can_run = none_can_run;
        none->start = MOS_NULL;
        none->tick = MOS_NULL;
        none->stop = MOS_NULL;
        none->status = MCR_API_NOT_IMPLEMENTED;
    }
}

mcr_status mcr_backend_registry_init(mcr_backend_registry *reg)
{
    if (reg == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    reg->count = 0;
    reg->allow_test_backend = 0;
    reg->starts = 0;
    reg->refusals = 0;
    return MCR_OK;
}

mcr_status mcr_backend_allow_test(mcr_backend_registry *reg, int allow)
{
    if (reg == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    reg->allow_test_backend = (u8)(allow != 0);
    if (!allow) {
        /* Remove a previously allowed test backend, so a build cannot be
         * switched to "run anything" at run time by accident. */
        u16 i;
        for (i = 0; i < reg->count; i++) {
            if (reg->items[i] != MOS_NULL && reg->items[i]->name != MOS_NULL &&
                reg->items[i]->name[0] == 'h' && reg->items[i]->name[1] == 'o') {
                u16 j;
                for (j = i; j + 1 < reg->count; j++) {
                    reg->items[j] = reg->items[j + 1];
                }
                reg->count--;
                return MCR_OK;
            }
        }
    }
    return MCR_OK;
}

mcr_status mcr_backend_register(mcr_backend_registry *reg, const mcr_backend *b)
{
    if (reg == MOS_NULL || b == MOS_NULL || b->name == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    if (reg->count >= MCR_MAX_BACKENDS) {
        return MCR_ERR_LIMIT;
    }
    reg->items[reg->count++] = b;
    return MCR_OK;
}

const mcr_backend *mcr_backend_pick(mcr_backend_registry *reg, const mcr_meta *meta,
                                    const char **reason)
{
    u16 i;
    const char *last = "no backend registered";

    if (reason != MOS_NULL) {
        *reason = MOS_NULL;
    }
    if (reg == MOS_NULL || meta == MOS_NULL) {
        if (reason != MOS_NULL) *reason = "bad argument";
        return MOS_NULL;
    }
    for (i = 0; i < reg->count; i++) {
        const mcr_backend *b = reg->items[i];
        const char *why = MOS_NULL;
        if (b == MOS_NULL || b->can_run == MOS_NULL) {
            continue;
        }
        if (b->can_run(meta, &why)) {
            if (reason != MOS_NULL) {
                *reason = MOS_NULL;
            }
            return b;
        }
        if (why != MOS_NULL) {
            last = why;
        }
    }
    reg->refusals++;
    if (reason != MOS_NULL) {
        *reason = last;
    }
    return MOS_NULL;
}
