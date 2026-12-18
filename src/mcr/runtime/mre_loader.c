/* MasstelOS - VXP loader for the MRE runtime.
 *
 * Takes the bytes of a .vxp, unpacks the container we already parse, and builds
 * the guest world the app expects:
 *
 *   image  0x00100000  RO | RW | ZI, contiguous, executable (packed apps);
 *                      the ELF PT_LOAD span, relocated here (GCC/RVCT apps)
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

/* Sizes the guest windows for an image of image_bytes and carves them out of
 * the backing block. The image window is the image plus 16 KiB (games read a
 * little past their BSS), rounded to 4 KiB; every other byte becomes heap, so
 * the same block gives a small game more heap instead of an unused window. */
static mcr_status layout(mre_runtime *rt, u8 *backing, u32 backing_bytes, u32 image_bytes)
{
    u32 off = 0;
    u32 fixed;
    u32 window = image_bytes + 16u * 1024u;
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
    /* ZI and the rest of the window are zero: the earlier app's bytes must
     * not leak in, and games read a few bytes past their BSS (Assassin's
     * Creed reads 4 bytes past 0x121860, the end of RO+RW+ZI). */
    {
        u32 i;
        for (i = 0; i < window; i++) {
            rt->image[i] = 0;
        }
    }
    return MCR_OK;
}

/* Maps every region and writes the start-up state both app kinds share:
 * the vm_get_sym_entry thunk, the idle loop, r9 = data base, the 5-word
 * context at data_base - 0x80, SP with [SP] = 0 and [SP+4] = idle, LR = idle.
 * The caller then sets PC (and r0 for ELF apps). */
static mcr_status map_and_prime(mre_runtime *rt)
{
    u8 word[8];
    mcr_status st;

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
    rt->cpu.null_page_size = MRE_NULL_PAGE;     /* see mre_runtime.h */

    /* The stack is left zeroed on purpose. The host harness fills it with 0xAB
     * to find the high-water mark; that pattern changed one branch in the guest
     * at 0x131cd4 and sent it into 0xABABABAB, so zero is the honest default. */
    {
        u32 i;
        for (i = 0; i < MRE_STACK_SZ; i++) {
            rt->stack[i] = 0;
        }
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
    return MCR_OK;
}

static void finish(mre_runtime *rt)
{
    rt->ready = 1;
    rt->stub_returns_invented = 1;
    rt->semihost_exit = 0;
    rt->svc_unknown = 0;
    rt->last_unknown_imm = 0;
    rt->last_unknown_pc = 0;
    load_reason(rt, "loaded");
}

/* ------------------------------------------------------------- packed -- */

static mcr_status load_packed(mre_runtime *rt, const u8 *file, u32 size, u8 *backing,
                              u32 backing_bytes)
{
    mcr_status st;
    rt->ro_size = rt->container.ro_out;
    rt->rw_size = rt->container.rw_out;
    rt->zi_size = rt->container.zi_size;
    if (rt->ro_size == 0 || rt->ro_size > MRE_IMAGE_MAX ||
        rt->ro_size + rt->rw_size + rt->zi_size > MRE_IMAGE_MAX) {
        load_reason(rt, "image does not fit the guest window");
        return MCR_ERR_RANGE;
    }
    st = layout(rt, backing, backing_bytes, rt->ro_size + rt->rw_size + rt->zi_size);
    if (st != MCR_OK) {
        return st;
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
    /* inflate wrote RO and RW; ZI must be zero again after it */
    {
        u32 i;
        for (i = rt->ro_size + rt->rw_size; i < rt->image_window; i++) {
            rt->image[i] = 0;
        }
    }
    rt->image_size = rt->ro_size + rt->rw_size + rt->zi_size;
    st = map_and_prime(rt);
    if (st != MCR_OK) {
        return st;
    }
    /* zipped ADS entry (Bridge::ads_start): code at the image base, r0-r3
     * not set; r9 and the context carry everything. */
    finish(rt);
    return MCR_OK;
}

/* ---------------------------------------------------------------- ELF -- */

#define R_ARM_NONE 0u
#define R_ARM_ABS32 2u
#define R_ARM_GLOB_DAT 21u
#define R_ARM_JUMP_SLOT 22u
#define R_ARM_RELATIVE 23u

static u32 rd32le(const u8 *p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }
static u32 rd16le(const u8 *p) { return (u32)p[0] | ((u32)p[1] << 8); }

/* GCC/RVCT apps (TinyMRESDK, mre-makefile): an ARM ELF. Loaded the way MREmu
 * loads it (ArmApp.cpp, docs/mcr/MCR_MREMU_ANALYSIS.md 2.1): PT_LOAD segments
 * at base + p_vaddr, then the REL sections applied - R_ARM_RELATIVE adds the
 * load delta, ABS32/GLOB_DAT/JUMP_SLOT take the symbol's relocated address (0
 * for an undefined symbol, as MREmu writes). Entry (ArmApp.cpp:269):
 * run_cpu(e_entry, 3, vm_get_sym_entry, 0, 0), so r0 = the thunk, r1 = r2 = 0.
 * Any other relocation type stops the load with its number: running with an
 * unapplied relocation would fail later and less clearly. */
static mcr_status load_elf(mre_runtime *rt, const u8 *file, u32 size, u8 *backing,
                           u32 backing_bytes)
{
    mcr_status st;
    const u32 phoff = rd32le(file + 28);
    const u32 shoff = rd32le(file + 32);
    const u32 phent = rd16le(file + 42);
    const u32 phnum = rd16le(file + 44);
    const u32 shent = rd16le(file + 46);
    const u32 shnum = rd16le(file + 48);
    const u32 entry = rd32le(file + 24);
    u32 lo = 0xFFFFFFFFu, hi = 0, i, delta;

    if (phent < 32u || phnum == 0 || phoff > size || phnum > (size - phoff) / phent) {
        load_reason(rt, "ELF program headers out of the file");
        return MCR_ERR_FORMAT;
    }
    for (i = 0; i < phnum; i++) {
        const u8 *ph = file + phoff + i * phent;
        const u32 vaddr = rd32le(ph + 8), memsz = rd32le(ph + 20);
        if (rd32le(ph) != 1u || memsz == 0) {
            continue; /* PT_LOAD only */
        }
        if (vaddr < lo) lo = vaddr;
        if (vaddr + memsz > hi) hi = vaddr + memsz;
    }
    if (hi <= lo || hi - lo > MRE_IMAGE_MAX) {
        load_reason(rt, "ELF image does not fit the guest window");
        return MCR_ERR_RANGE;
    }
    rt->ro_size = hi - lo;
    rt->rw_size = 0;
    rt->zi_size = 0;
    st = layout(rt, backing, backing_bytes, hi - lo);
    if (st != MCR_OK) {
        return st;
    }
    for (i = 0; i < phnum; i++) {
        const u8 *ph = file + phoff + i * phent;
        const u32 off = rd32le(ph + 4), vaddr = rd32le(ph + 8);
        const u32 filesz = rd32le(ph + 16), memsz = rd32le(ph + 20);
        u32 k;
        if (rd32le(ph) != 1u || memsz == 0) {
            continue;
        }
        if (filesz > memsz || off > size || filesz > size - off) {
            load_reason(rt, "ELF segment out of the file");
            return MCR_ERR_FORMAT;
        }
        for (k = 0; k < filesz; k++) {
            rt->image[vaddr - lo + k] = file[off + k];
        }
    }

    delta = MRE_IMAGE_BASE - lo;
    if (shoff != 0 && shent >= 40u && shoff <= size && shnum <= (size - shoff) / shent) {
        for (i = 0; i < shnum; i++) {
            const u8 *sh = file + shoff + i * shent;
            const u32 type = rd32le(sh + 4);
            const u32 off = rd32le(sh + 16), len = rd32le(sh + 20);
            const u32 link = rd32le(sh + 24), ent = rd32le(sh + 36);
            u32 symoff = 0, symlen = 0, r;
            if (type != 9u && type != 4u) {
                continue; /* SHT_REL, SHT_RELA */
            }
            if (ent < (type == 9u ? 8u : 12u) || off > size || len > size - off) {
                load_reason(rt, "ELF relocation section out of the file");
                return MCR_ERR_FORMAT;
            }
            if (link < shnum) {
                const u8 *ss = file + shoff + link * shent;
                symoff = rd32le(ss + 16);
                symlen = rd32le(ss + 20);
                if (symoff > size || symlen > size - symoff) {
                    symlen = 0;
                }
            }
            for (r = 0; r + ent <= len; r += ent) {
                const u8 *e = file + off + r;
                const u32 where = rd32le(e);
                const u32 info = rd32le(e + 4);
                const u32 rtype = info & 0xFFu, sym = info >> 8;
                u32 at, value, s_val = 0;
                if (rtype == R_ARM_NONE) {
                    continue;
                }
                if (where < lo || where - lo > hi - lo - 4u || (where & 3u)) {
                    load_reason(rt, "ELF relocation outside the image");
                    return MCR_ERR_FORMAT;
                }
                at = where - lo;
                value = rd32le(rt->image + at);
                if (type == 4u) {
                    value = rd32le(e + 8); /* RELA: explicit addend */
                }
                if (sym != 0 && (sym + 1u) * 16u <= symlen) {
                    const u8 *st_ = file + symoff + sym * 16u;
                    const u32 shndx = rd16le(st_ + 14);
                    if (shndx == 0xFFF1u) {
                        s_val = rd32le(st_ + 4);           /* SHN_ABS */
                    } else if (shndx != 0u) {
                        s_val = rd32le(st_ + 4) + delta;   /* defined */
                    }                                      /* undefined: 0 */
                }
                switch (rtype) {
                case R_ARM_RELATIVE:  value += delta; break;
                case R_ARM_ABS32:     value += s_val; break;
                case R_ARM_GLOB_DAT:
                case R_ARM_JUMP_SLOT: value = s_val; break;
                default: {
                    static char why[48];
                    const char *pre = "unsupported ELF relocation type ";
                    u32 n = 0, d = rtype, div = 100;
                    while (pre[n] != '\0' && n < 40u) {
                        why[n] = pre[n];
                        n++;
                    }
                    while (div > 0) {
                        if (rtype >= div || div == 1u) {
                            why[n++] = (char)('0' + (d / div) % 10u);
                        }
                        div /= 10u;
                    }
                    why[n] = '\0';
                    load_reason(rt, why);
                    return MCR_ERR_UNSUPPORTED;
                }
                }
                mre_wr32(rt->image + at, value);
            }
        }
    }
    rt->image_size = hi - lo;
    st = map_and_prime(rt);
    if (st != MCR_OK) {
        return st;
    }
    rt->cpu.r[0] = MRE_STUB_PAGE; /* vm_get_sym_entry */
    rt->cpu.r[1] = 0;
    rt->cpu.r[2] = 0;
    if (entry & 1u) {
        rt->cpu.cpsr |= MCR_ARM_CPSR_T;
    }
    rt->cpu.r[15] = (entry & ~1u) + delta;
    finish(rt);
    return MCR_OK;
}

mcr_status mre_loader_setup(mre_runtime *rt, const u8 *file, u32 size,
                            u8 *backing, u32 backing_bytes)
{
    mcr_status st;

    if (rt == MOS_NULL || file == MOS_NULL || backing == MOS_NULL || size == 0) {
        return MCR_ERR_ARG;
    }
    rt->file = file;
    rt->file_size = size;

    st = mcr_container_parse(file, size, &rt->container);
    if (st != MCR_OK) {
        load_reason(rt, "not a VXP container");
        return st;
    }
    if (rt->container.packed) {
        return load_packed(rt, file, size, backing, backing_bytes);
    }
    if (rt->container.elf) {
        return load_elf(rt, file, size, backing, backing_bytes);
    }
    load_reason(rt, "not a VXP (neither packed nor ARM ELF)");
    return MCR_ERR_FORMAT;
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
