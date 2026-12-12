/* MasstelOS - MCR MRE host. See src/include/mcr_mre.h.
 *
 * Layout and ABI are the ones the working host harness uses
 * (tools/mcr_host/mcr_host.py), which is evidence, not a guess:
 *
 *   image  0x00100000  RO | RW | ZI, contiguous, executable
 *   ctx    0x01FFF000  5 words at data_base - 0x80
 *   data   0x02000000  r9 points here
 *   stack  0x02100000  64 KiB, SP at the top
 *   heap   0x04000000  1 MiB bump allocator for vm_calloc/vm_load_resource
 *   stubs  0x00200000  `svc 0x700001` thunk plus one 8-byte trampoline per import
 *
 * The app asks for an import by name through `svc 0x700001`; the trampoline it
 * gets back executes `svc 0x800000 | index`, and that is where the vm_* call is
 * answered and r0 is set. This is exactly what the harness does under Unicorn.
 */
#include "mcr_mre.h"

static u32 ld32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static void st32(u8 *p, u32 v)
{
    p[0] = (u8)(v & 0xFF);
    p[1] = (u8)((v >> 8) & 0xFF);
    p[2] = (u8)((v >> 16) & 0xFF);
    p[3] = (u8)((v >> 24) & 0xFF);
}

static int same(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static int starts(const char *s, const char *prefix)
{
    while (*prefix != '\0') {
        if (*s++ != *prefix++) {
            return 0;
        }
    }
    return 1;
}

u32 mcr_mre_backing_bytes(void)
{
    return MCR_MRE_IMAGE_MAX + MCR_MRE_CONTEXT_SZ + MCR_MRE_DATA_SZ +
           MCR_MRE_STACK_SZ + MCR_MRE_HEAP_SZ + MCR_MRE_STUB_SZ;
}

const u16 *mcr_mre_screen(const mcr_mre *m)
{
    return m == MOS_NULL ? MOS_NULL : m->screen;
}

u32 mcr_mre_pixels_written(const mcr_mre *m)
{
    return m == MOS_NULL ? 0 : m->pixels_written;
}

const char *mcr_mre_stop_reason(const mcr_mre *m)
{
    return m == MOS_NULL ? "" : m->stop_reason;
}

const mcr_container *mcr_mre_container(const mcr_mre *m)
{
    return m == MOS_NULL ? MOS_NULL : &m->container;
}

/* ---------------------------------------------------------------- memory -- */

static u32 guest_arg(mcr_mre *m, int n)
{
    u32 value = 0;
    if (n < 4) {
        return m->cpu.r[n];
    }
    if (mcr_arm_read_u32(&m->cpu, m->cpu.r[13] + (u32)(n - 4) * 4u, &value)) {
        return value;
    }
    return 0;
}

static u32 heap_alloc(mcr_mre *m, u32 bytes)
{
    u32 p;
    bytes = (bytes + 7u) & ~7u;
    if (bytes == 0 || bytes > MCR_MRE_HEAP_SZ) {
        m->heap_failures++;
        return 0;
    }
    if (m->heap_ptr - MCR_MRE_HEAP_BASE > MCR_MRE_HEAP_SZ - bytes) {
        m->heap_failures++;
        return 0;
    }
    p = m->heap_ptr;
    m->heap_ptr += bytes;
    return p;
}

/* ------------------------------------------------------------- drawing --- */

static void clip_reset(mcr_mre *m)
{
    m->clip_x0 = 0;
    m->clip_y0 = 0;
    m->clip_x1 = MCR_MRE_SCREEN_W;
    m->clip_y1 = MCR_MRE_SCREEN_H;
}

static void fill_rect(mcr_mre *m, int x, int y, int w, int h)
{
    int x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    if (x0 < m->clip_x0) x0 = m->clip_x0;
    if (y0 < m->clip_y0) y0 = m->clip_y0;
    if (x1 > m->clip_x1) x1 = m->clip_x1;
    if (y1 > m->clip_y1) y1 = m->clip_y1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > MCR_MRE_SCREEN_W) x1 = MCR_MRE_SCREEN_W;
    if (y1 > MCR_MRE_SCREEN_H) y1 = MCR_MRE_SCREEN_H;
    for (y = y0; y < y1; y++) {
        int xx;
        for (xx = x0; xx < x1; xx++) {
            m->screen[y * MCR_MRE_SCREEN_W + xx] = m->color;
            m->pixels_written++;
        }
    }
}

static void draw_rect(mcr_mre *m, int x, int y, int w, int h)
{
    fill_rect(m, x, y, w, 1);
    fill_rect(m, x, y + h - 1, w, 1);
    fill_rect(m, x, y, 1, h);
    fill_rect(m, x + w - 1, y, 1, h);
}

/* -------------------------------------------------------------- imports -- */

static u32 trampoline_for(mcr_mre *m, const char *name)
{
    u16 i;
    for (i = 0; i < m->import_count; i++) {
        if (same(m->imports[i].name, name)) {
            return m->imports[i].addr;
        }
    }
    if (m->import_count >= MCR_MRE_MAX_IMPORTS) {
        return 0;
    }
    {
        u8 code[8];
        const u16 idx = m->import_count;
        const u32 addr = MCR_MRE_STUB_PAGE + 0x100u + (u32)idx * 8u;
        u32 n = 0;
        while (name[n] != '\0' && n < MCR_MRE_NAME_MAX - 1u) {
            m->imports[idx].name[n] = name[n];
            n++;
        }
        m->imports[idx].name[n] = '\0';
        m->imports[idx].addr = addr;
        m->imports[idx].calls = 0;
        st32(&code[0], 0xEF000000u | (0x800000u | idx));
        st32(&code[4], 0xEAFFFFFEu);
        if (!mcr_arm_write_bytes(&m->cpu, addr, code, 8)) {
            return 0;
        }
        m->import_count++;
        return addr;
    }
}

static u32 answer(mcr_mre *m, const char *name, mcr_mre_import *imp)
{
    u32 a0 = guest_arg(m, 0);
    u32 a1 = guest_arg(m, 1);
    u32 a2 = guest_arg(m, 2);
    u32 a3 = guest_arg(m, 3);
    u32 a4 = guest_arg(m, 4);

    if (same(name, "vm_graphic_get_screen_width")) return MCR_MRE_SCREEN_W;
    if (same(name, "vm_graphic_get_screen_height")) return MCR_MRE_SCREEN_H;

    if (same(name, "vm_graphic_setcolor")) {
        u8 raw[8];
        if (mcr_arm_read_bytes(&m->cpu, a0, raw, 8)) {
            m->color = (u16)(raw[0] | (raw[1] << 8));
        }
        return 0;
    }
    if (same(name, "vm_graphic_set_clip")) {
        int ok = (int)a2 > 0 && (int)a3 > 0;
        if (ok) {
            m->clip_x0 = (int)a0;
            m->clip_y0 = (int)a1;
            m->clip_x1 = (int)a0 + (int)a2;
            m->clip_y1 = (int)a1 + (int)a3;
        }
        return 0;
    }
    if (same(name, "vm_graphic_active_layer")) return 0;
    if (same(name, "vm_graphic_create_layer")) return 1;
    if (same(name, "vm_graphic_create_canvas")) return 1;
    if (same(name, "vm_graphic_delete_layer")) return 0;
    if (same(name, "vm_graphic_flush_layer")) return 0;
    if (same(name, "vm_graphic_fill_rect_ex")) {
        fill_rect(m, (int)a1, (int)a2, (int)a3, (int)a4);
        return 0;
    }
    if (same(name, "vm_graphic_rect_ex")) {
        draw_rect(m, (int)a1, (int)a2, (int)a3, (int)a4);
        return 0;
    }
    if (same(name, "vm_calloc")) {
        return heap_alloc(m, a0);
    }
    if (same(name, "vm_realloc")) {
        return heap_alloc(m, a1);
    }
    if (same(name, "vm_free")) return 0;
    if (same(name, "vm_load_resource")) {
        char res_name[MCR_MRE_NAME_MAX];
        const mcr_pk_res *res;
        if (!mcr_arm_read_cstr(&m->cpu, a0, res_name, sizeof(res_name))) {
            return 0;
        }
        res = mcr_container_res(&m->container, res_name);
        if (res == MOS_NULL || res->size == 0) {
            return 0;
        }
        {
            const u32 p = heap_alloc(m, res->size);
            if (p == 0) {
                return 0;
            }
            if (!mcr_arm_write_bytes(&m->cpu, p, m->file + res->offset, res->size)) {
                return 0;
            }
            if (a1 != 0) {
                mcr_arm_write_u32(&m->cpu, a1, res->size);
            }
            m->pending_size_ptr = a1;
            return p;
        }
    }
    if (same(name, "vm_create_timer") || same(name, "vm_create_timer_ex")) {
        m->timers_created++;
        return m->timers_created;
    }
    if (starts(name, "vm_reg_")) {
        m->callbacks_registered++;
        return 0;
    }
    (void)imp;
    return 0;   /* placeholder: the caller is told these are invented */
}

static int svc_handler(mcr_arm *cpu, u32 imm, void *user)
{
    mcr_mre *m = (mcr_mre *)user;

    if (imm == 0x123456u) {                 /* semihosting */
        if (cpu->r[0] == 0x18u) {           /* SYS_EXIT */
            m->semihost_exit = 1;
            return -1;
        }
        cpu->r[0] = 0;
        return 0;
    }
    if (imm == 0x700001u) {                 /* vm_get_sym_entry(name) */
        char name[MCR_MRE_NAME_MAX];
        if (!mcr_arm_read_cstr(cpu, cpu->r[0], name, sizeof(name))) {
            return -1;
        }
        cpu->r[0] = trampoline_for(m, name);
        return 1;
    }
    if ((imm & 0xFF0000u) == 0x800000u) {
        const u16 idx = (u16)(imm & 0xFFFFu);
        if (idx < m->import_count) {
            mcr_mre_import *imp = &m->imports[idx];
            m->api_calls++;
            imp->calls++;
            imp->last_r0 = cpu->r[0];
            imp->last_r1 = cpu->r[1];
            imp->last_r2 = cpu->r[2];
            imp->last_r3 = cpu->r[3];
            cpu->r[0] = answer(m, imp->name, imp);
            return 1;                       /* return to LR */
        }
    }
    m->svc_unknown++;
    m->last_unknown_imm = imm;
    m->last_unknown_pc = cpu->stop_pc;
    return -1;
}

/* ---------------------------------------------------------------- setup -- */

static void set_reason(mcr_mre *m, const char *text)
{
    u32 i = 0;
    while (text[i] != '\0' && i + 1u < sizeof(m->stop_reason)) {
        m->stop_reason[i] = text[i];
        i++;
    }
    m->stop_reason[i] = '\0';
}

mcr_status mcr_mre_load(mcr_mre *m, const u8 *file, u32 size, u8 *backing, u32 backing_bytes)
{
    mcr_status st;
    u32 off = 0;
    u8 header[8];

    if (m == MOS_NULL || file == MOS_NULL || backing == MOS_NULL ||
        size == 0 || backing_bytes < mcr_mre_backing_bytes()) {
        return MCR_ERR_ARG;
    }
    m->file = file;
    m->file_size = size;
    m->image = backing;
    off += MCR_MRE_IMAGE_MAX;
    m->context = backing + off; off += MCR_MRE_CONTEXT_SZ;
    m->data = backing + off;    off += MCR_MRE_DATA_SZ;
    m->stack = backing + off;   off += MCR_MRE_STACK_SZ;
    m->heap = backing + off;    off += MCR_MRE_HEAP_SZ;
    m->stubs = backing + off;

    st = mcr_container_parse(file, size, &m->container);
    if (st != MCR_OK || !m->container.packed) {
        set_reason(m, "not a packed VXP container");
        return st == MCR_OK ? MCR_ERR_FORMAT : st;
    }
    m->ro_size = m->container.ro_out;
    m->rw_size = m->container.rw_out;
    m->zi_size = m->container.zi_size;
    if (m->ro_size == 0 || m->ro_size > MCR_MRE_IMAGE_MAX ||
        m->ro_size + m->rw_size + m->zi_size > MCR_MRE_IMAGE_MAX) {
        set_reason(m, "image does not fit the guest window");
        return MCR_ERR_RANGE;
    }
    st = mcr_container_read_ro(&m->container, file, size, m->image, MCR_MRE_IMAGE_MAX);
    if (st != MCR_OK) {
        set_reason(m, "RO stream did not inflate");
        return st;
    }
    st = mcr_container_read_rw(&m->container, file, size, m->image + m->ro_size,
                               MCR_MRE_IMAGE_MAX - m->ro_size);
    if (st != MCR_OK) {
        set_reason(m, "RW stream did not inflate");
        return st;
    }
    {
        u32 i;
        for (i = 0; i < m->zi_size; i++) {
            m->image[m->ro_size + m->rw_size + i] = 0;
        }
    }
    m->image_size = m->ro_size + m->rw_size + m->zi_size;

    mcr_arm_reset(&m->cpu);
    st = mcr_arm_map(&m->cpu, MCR_MRE_IMAGE_BASE, m->image_size, m->image, 1, 1);
    if (st != MCR_ARM_OK) {
        set_reason(m, "image region refused");
        return MCR_ERR_RANGE;
    }
    if (mcr_arm_map(&m->cpu, MCR_MRE_CONTEXT_PAGE, MCR_MRE_CONTEXT_SZ, m->context, 1, 0) != MCR_ARM_OK ||
        mcr_arm_map(&m->cpu, MCR_MRE_DATA_BASE, MCR_MRE_DATA_SZ, m->data, 1, 0) != MCR_ARM_OK ||
        mcr_arm_map(&m->cpu, MCR_MRE_STACK_BASE, MCR_MRE_STACK_SZ, m->stack, 1, 0) != MCR_ARM_OK ||
        mcr_arm_map(&m->cpu, MCR_MRE_HEAP_BASE, MCR_MRE_HEAP_SZ, m->heap, 1, 0) != MCR_ARM_OK ||
        mcr_arm_map(&m->cpu, MCR_MRE_STUB_PAGE, MCR_MRE_STUB_SZ, m->stubs, 1, 1) != MCR_ARM_OK) {
        set_reason(m, "guest regions refused");
        return MCR_ERR_NO_MEM;
    }

    {
        const u32 sp = MCR_MRE_STACK_BASE + MCR_MRE_STACK_SZ - 8;
        const u32 ctx = MCR_MRE_DATA_BASE - 0x80;
        u32 i;
        /* vm_get_sym_entry thunk: svc 0x700001 ; b . */
        st32(&header[0], 0xEF000000u | 0x700001u);
        st32(&header[4], 0xEAFFFFFEu);
        mcr_arm_write_bytes(&m->cpu, MCR_MRE_STUB_PAGE, header, 8);
        /* idle: b . */
        st32(&header[0], 0xEAFFFFFEu);
        mcr_arm_write_bytes(&m->cpu, MCR_MRE_IDLE_ADDR, header, 4);

        m->cpu.r[9] = MCR_MRE_DATA_BASE;
        m->cpu.r[13] = sp;
        m->cpu.r[14] = MCR_MRE_IDLE_ADDR;
        m->cpu.r[15] = MCR_MRE_IMAGE_BASE;
        /* context block: SP, sym entry, heap base, heap limit, stack size */
        mcr_arm_write_u32(&m->cpu, ctx + 0, sp);
        mcr_arm_write_u32(&m->cpu, ctx + 4, MCR_MRE_STUB_PAGE);
        mcr_arm_write_u32(&m->cpu, ctx + 8, MCR_MRE_HEAP_BASE);
        mcr_arm_write_u32(&m->cpu, ctx + 12, MCR_MRE_HEAP_BASE + MCR_MRE_HEAP_SZ);
        mcr_arm_write_u32(&m->cpu, ctx + 16, 3072);
        /* the ADS start-up returns through [SP] = 0, [SP+4] = idle */
        mcr_arm_write_u32(&m->cpu, sp, 0);
        mcr_arm_write_u32(&m->cpu, sp + 4, MCR_MRE_IDLE_ADDR);
        for (i = 0; i < MCR_MRE_SCREEN_W * MCR_MRE_SCREEN_H; i++) {
            m->screen[i] = 0;
        }
    }

    m->cpu.svc = svc_handler;
    m->cpu.svc_user = m;
    m->heap_ptr = MCR_MRE_HEAP_BASE;
    m->import_count = 0;
    m->api_calls = 0;
    m->pixels_written = 0;
    m->color = 0;
    m->running = 1;
    m->ready = 1;
    m->stub_returns_invented = 1;
    clip_reset(m);
    set_reason(m, "loaded");
    return MCR_OK;
}

mcr_status mcr_mre_run(mcr_mre *m, u32 max_insns)
{
    mcr_arm_status st;
    if (m == MOS_NULL || !m->ready) {
        return MCR_ERR_STATE;
    }
    st = mcr_arm_run(&m->cpu, max_insns, MCR_MRE_IDLE_ADDR);
    if (m->semihost_exit) {
        set_reason(m, "app called SYS_EXIT");
        return MCR_OK;
    }
    if (st == MCR_ARM_OK) {
        set_reason(m, m->cpu.r[15] == 0u ? "app entry point returned"
                                        : "returned to the idle address");
        return MCR_OK;
    }
    if (st == MCR_ARM_ERR_LIMIT) {
        set_reason(m, "instruction budget used up");
        return MCR_ERR_LIMIT;
    }
    if (st == MCR_ARM_ERR_MEMORY) {
        set_reason(m, "guest touched unmapped memory");
        return MCR_ERR_CRASH;
    }
    if (st == MCR_ARM_ERR_SVC) {
        set_reason(m, "unhandled SVC");
        return MCR_ERR_CRASH;
    }
    if (st == MCR_ARM_ERR_THUMB) {
        set_reason(m, "branched to thumb code");
        return MCR_ERR_UNSUPPORTED;
    }
    if (st == MCR_ARM_ERR_OPCODE) {
        set_reason(m, "instruction not implemented");
        return MCR_ERR_UNSUPPORTED;
    }
    set_reason(m, "interpreter error");
    return MCR_ERR_CRASH;
}
