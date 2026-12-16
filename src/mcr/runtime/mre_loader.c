/* MasstelOS - VXP loader for the MRE runtime.
 *
 * Takes the bytes of a .vxp, unpacks the container we already parse, and builds
 * the guest world the app expects:
 *
 *   image  0x00100000  RO | RW | ZI, contiguous, executable
 *   ctx    0x01FFF000  5 words at data_base - 0x80
 *   data   0x02000000  r9 points here
 *   stack  0x02100000  64 KiB, SP at the top
 *   heap   0x04000000  1 MiB bump allocator
 *   stubs  0x00200000  `svc 0x700001` thunk + one trampoline per import
 *
 * Context block layout (SP, sym entry, heap base, heap limit, stack size) and
 * the two words at the top of the stack ([SP] = 0, [SP+4] = idle) are the ones
 * the host harness uses, which is evidence: it runs the same unmodified file.
 */
#include "mre_internal.h"

static void load_reason(mre_runtime *rt, const char *text)
{
    mre_lifecycle_set(rt, (mre_state)rt->state, text);
}

mcr_status mre_loader_setup(mre_runtime *rt, const u8 *file, u32 size,
                            u8 *backing, u32 backing_bytes)
{
    mcr_status st;
    u32 off = 0;
    u8 word[8];

    if (rt == MOS_NULL || file == MOS_NULL || backing == MOS_NULL || size == 0) {
        return MCR_ERR_ARG;
    }
    rt->file = file;
    rt->file_size = size;

    st = mcr_container_parse(file, size, &rt->container);
    if (st != MCR_OK || !rt->container.packed) {
        load_reason(rt, "not a packed VXP container");
        return st == MCR_OK ? MCR_ERR_FORMAT : st;
    }
    rt->ro_size = rt->container.ro_out;
    rt->rw_size = rt->container.rw_out;
    rt->zi_size = rt->container.zi_size;
    if (rt->ro_size == 0 || rt->ro_size > MRE_IMAGE_MAX ||
        rt->ro_size + rt->rw_size + rt->zi_size > MRE_IMAGE_MAX) {
        load_reason(rt, "image does not fit the guest window");
        return MCR_ERR_RANGE;
    }

    /* Layout sized to this app: the image window is RO+RW+ZI plus 16 KiB
     * (games read a little past their BSS), rounded to 4 KiB; every other
     * byte of the backing block becomes heap. The same block therefore gives
     * a small game more heap instead of an unused 512 KiB window. */
    {
        u32 fixed;
        u32 window = rt->ro_size + rt->rw_size + rt->zi_size + 16u * 1024u;
        window = (window + 0xFFFu) & ~0xFFFu;
        if (window > MRE_IMAGE_MAX) {
            window = MRE_IMAGE_MAX;
        }
        fixed = window + MRE_CONTEXT_SZ + MRE_DATA_SZ + MRE_STACK_SZ + MRE_STUB_SZ +
                MRE_SCREEN_BYTES;
        if (backing_bytes < fixed + MRE_HEAP_MIN) {
            load_reason(rt, "backing block too small for this app");
            return MCR_ERR_NO_MEM;
        }
        rt->image_window = window;
        rt->heap_size = (backing_bytes - fixed) & ~0xFFFu;
        if (rt->heap_size > MRE_HEAP_LIMIT) {
            rt->heap_size = MRE_HEAP_LIMIT;
        }
        rt->image = backing;
        off += window;
        rt->context = backing + off; off += MRE_CONTEXT_SZ;
        rt->data = backing + off;    off += MRE_DATA_SZ;
        rt->stack = backing + off;   off += MRE_STACK_SZ;
        rt->stubs = backing + off;   off += MRE_STUB_SZ;
        rt->gfx.screen = (u16 *)(void *)(backing + off);
        off += MRE_SCREEN_BYTES;
        rt->heap = backing + off;
    }
    st = mcr_container_read_ro(&rt->container, file, size, rt->image, rt->image_window);
    if (st != MCR_OK) {
        load_reason(rt, "RO stream did not inflate");
        return st;
    }
    st = mcr_container_read_rw(&rt->container, file, size, rt->image + rt->ro_size,
                               rt->image_window - rt->ro_size);
    if (st != MCR_OK) {
        load_reason(rt, "RW stream did not inflate");
        return st;
    }
    {
        /* ZI and the rest of the window are zero: the earlier app's bytes must
         * not leak in, and games read a few bytes past their BSS (Assassin's
         * Creed reads 4 bytes past 0x121860, the end of RO+RW+ZI). */
        u32 i;
        for (i = rt->ro_size + rt->rw_size; i < rt->image_window; i++) {
            rt->image[i] = 0;
        }
    }
    rt->image_size = rt->ro_size + rt->rw_size + rt->zi_size;

    mcr_arm_reset(&rt->cpu);
    /* The whole image window is mapped, not just RO+RW+ZI: on the phone the
     * memory after an app's BSS is ordinary RAM, so a read just past the end
     * is not a fault there either. */
    st = (mcr_status)mcr_arm_map(&rt->cpu, MRE_IMAGE_BASE, rt->image_window,
                                 rt->image, 1, 1);
    if (st != MCR_OK) {
        load_reason(rt, "image region refused");
        return MCR_ERR_RANGE;
    }
    if (mcr_arm_map(&rt->cpu, MRE_CONTEXT_PAGE, MRE_CONTEXT_SZ, rt->context, 1, 0) != MCR_ARM_OK ||
        mcr_arm_map(&rt->cpu, MRE_DATA_BASE, MRE_DATA_SZ, rt->data, 1, 0) != MCR_ARM_OK ||
        mcr_arm_map(&rt->cpu, MRE_STACK_BASE, MRE_STACK_SZ, rt->stack, 1, 0) != MCR_ARM_OK ||
        mcr_arm_map(&rt->cpu, MRE_HEAP_BASE, rt->heap_size, rt->heap, 1, 0) != MCR_ARM_OK ||
        mcr_arm_map(&rt->cpu, MRE_STUB_PAGE, MRE_STUB_SZ, rt->stubs, 1, 1) != MCR_ARM_OK ||
        mcr_arm_map(&rt->cpu, MRE_FB_BASE, MRE_SCREEN_BYTES, (u8 *)(void *)rt->gfx.screen, 1, 0) != MCR_ARM_OK) {
        load_reason(rt, "guest regions refused");
        return MCR_ERR_NO_MEM;
    }

    {
        const u32 sp = MRE_STACK_BASE + MRE_STACK_SZ - 8;
        const u32 ctx = MRE_DATA_BASE - 0x80;

        /* vm_get_sym_entry thunk: svc 0x700001 ; b . */
        mre_wr32(&word[0], 0xEF000000u | 0x700001u);
        mre_wr32(&word[4], 0xEAFFFFFEu);
        mcr_arm_write_bytes(&rt->cpu, MRE_STUB_PAGE, word, 8);
        /* idle: b . */
        mre_wr32(&word[0], 0xEAFFFFFEu);
        mcr_arm_write_bytes(&rt->cpu, MRE_IDLE_ADDR, word, 4);

        rt->cpu.r[9] = MRE_DATA_BASE;
        rt->cpu.r[13] = sp;
        rt->cpu.r[14] = MRE_IDLE_ADDR;
        rt->cpu.r[15] = MRE_IMAGE_BASE;
        mcr_arm_write_u32(&rt->cpu, ctx + 0, sp);
        mcr_arm_write_u32(&rt->cpu, ctx + 4, MRE_STUB_PAGE);
        mcr_arm_write_u32(&rt->cpu, ctx + 8, MRE_HEAP_BASE);
        mcr_arm_write_u32(&rt->cpu, ctx + 12, MRE_HEAP_BASE + rt->heap_size);
        mcr_arm_write_u32(&rt->cpu, ctx + 16, 3072);
        /* the ADS start-up returns through [SP] = 0, [SP+4] = idle */
        mcr_arm_write_u32(&rt->cpu, sp, 0);
        mcr_arm_write_u32(&rt->cpu, sp + 4, MRE_IDLE_ADDR);
    }

    /* The stack is left zeroed on purpose. The host harness fills it with 0xAB
     * to find the high-water mark; that pattern changed one branch in the guest
     * at 0x131cd4 and sent it into 0xABABABAB, so zero is the honest default. */
    {
        u32 i;
        for (i = 0; i < MRE_STACK_SZ; i++) {
            rt->stack[i] = 0;
        }
    }

    rt->ready = 1;
    rt->stub_returns_invented = 1;
    rt->semihost_exit = 0;
    rt->svc_unknown = 0;
    rt->last_unknown_imm = 0;
    rt->last_unknown_pc = 0;
    load_reason(rt, "loaded");
    return MCR_OK;
}

void mre_loader_release(mre_runtime *rt)
{
    if (rt == MOS_NULL) {
        return;
    }
    rt->file = MOS_NULL;
    rt->file_size = 0;
    rt->image = MOS_NULL;
    rt->context = MOS_NULL;
    rt->data = MOS_NULL;
    rt->stack = MOS_NULL;
    rt->heap = MOS_NULL;
    rt->stubs = MOS_NULL;
    rt->gfx.screen = MOS_NULL;
    rt->image_size = 0;
    rt->image_window = 0;
    rt->heap_size = 0;
    rt->ro_size = 0;
    rt->rw_size = 0;
    rt->zi_size = 0;
    mcr_arm_reset(&rt->cpu);
}
