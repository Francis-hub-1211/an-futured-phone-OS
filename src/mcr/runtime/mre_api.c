/* Francis's OS - MRE API registry and dispatch.
 *
 * The rows live with their subsystem (mre_api_gfx.c, mre_api_sys.c): each says
 * what we know about one import name, and its handler does the work. This file
 * looks names up across those tables and dispatches the trampoline SVCs. The
 * tables are also the source of docs/mcr/MRE_API_MATRIX.md.
 *
 * Evidence words used in the table:
 *   CONFIRMED           a header (SDK) or both runs agree on the meaning
 *   STRONGLY_SUPPORTED  the call arguments and the effect match in the guest code
 *   INFERRED            read from the guest code only
 *   UNKNOWN             the name exists, the meaning does not
 *
 * A row with a MOS_NULL handler has no body: the call is counted as unanswered
 * and returns 0. No prototype is invented for it.
 */
#include "mre_internal.h"

/* Argument n follows the ARM AAPCS: r0-r3, then the caller's stack. */
u32 mre_arg(mre_runtime *rt, int n)
{
    u32 value = 0;

    if (n < 4) {
        return rt->cpu.r[n];
    }
    if (mcr_arm_read_u32(&rt->cpu, rt->cpu.r[13] + (u32)(n - 4) * 4u, &value)) {
        return value;
    }
    return 0;
}

/* The registry is the concatenation of the subsystem tables. */
static const mre_row *row_at(u16 index)
{
    if (index < mre_rows_gfx_count) {
        return &mre_rows_gfx[index];
    }
    index = (u16)(index - mre_rows_gfx_count);
    if (index < mre_rows_sys_count) {
        return &mre_rows_sys[index];
    }
    return MOS_NULL;
}

static const mre_row *row_for(const char *name)
{
    u16 i;
    for (i = 0; i < mre_rows_gfx_count; i++) {
        if (mre_streq(mre_rows_gfx[i].desc.name, name)) {
            return &mre_rows_gfx[i];
        }
    }
    for (i = 0; i < mre_rows_sys_count; i++) {
        if (mre_streq(mre_rows_sys[i].desc.name, name)) {
            return &mre_rows_sys[i];
        }
    }
    return MOS_NULL;
}

u16 mre_api_registry_count(void)
{
    return (u16)(mre_rows_gfx_count + mre_rows_sys_count);
}

const mre_api_desc *mre_api_registry_at(u16 index)
{
    const mre_row *r = row_at(index);
    return r != MOS_NULL ? &r->desc : MOS_NULL;
}

/* ---------------------------------------------------------- resolve/set -- */

void mre_api_reset(mre_runtime *rt)
{
    if (rt == MOS_NULL) {
        return;
    }
    rt->api.count = 0;
    rt->api.calls = 0;
    rt->api.unanswered = 0;
}

u32 mre_api_resolve(mre_runtime *rt, const char *name)
{
    u16 i;

    if (rt == MOS_NULL || name == MOS_NULL) {
        return 0;
    }
    for (i = 0; i < rt->api.count; i++) {
        if (mre_streq(rt->api.imports[i].name, name)) {
            return rt->api.imports[i].addr;
        }
    }
    if (rt->api.count >= MRE_MAX_IMPORTS) {
        return 0;
    }
    {
        u8 code[8];
        const u16 idx = rt->api.count;
        const u32 addr = MRE_STUB_PAGE + 0x100u + (u32)idx * 8u;
        mre_import *imp = &rt->api.imports[idx];
        u32 n = 0;

        while (name[n] != '\0' && n + 1u < MRE_NAME_MAX) {
            imp->name[n] = name[n];
            n++;
        }
        imp->name[n] = '\0';
        imp->addr = addr;
        imp->calls = 0;
        imp->last_r0 = 0;
        imp->last_r1 = 0;
        imp->last_r2 = 0;
        imp->last_r3 = 0;
        mre_wr32(&code[0], 0xEF000000u | (0x800000u | idx));
        mre_wr32(&code[4], 0xEAFFFFFEu);
        if (!mcr_arm_write_bytes(&rt->cpu, addr, code, 8)) {
            return 0;
        }
        rt->api.count++;
        if (rt->api.log != MOS_NULL) {
            rt->api.log(rt->api.log_user, imp->name, 0, 0, 0, 0, addr);
        }
        return addr;
    }
}

u32 mre_api_dispatch(mre_runtime *rt, u16 index)
{
    mre_import *imp;
    const mre_row *row;
    u32 a[5];
    u32 ret = 0;

    if (rt == MOS_NULL || index >= rt->api.count) {
        return 0;
    }
    imp = &rt->api.imports[index];
    a[0] = mre_arg(rt, 0);
    a[1] = mre_arg(rt, 1);
    a[2] = mre_arg(rt, 2);
    a[3] = mre_arg(rt, 3);
    a[4] = mre_arg(rt, 4);

    imp->calls++;
    rt->api.calls++;
    imp->last_r0 = a[0];
    imp->last_r1 = a[1];
    imp->last_r2 = a[2];
    imp->last_r3 = a[3];

    row = row_for(imp->name);
    if (mre_strprefix(imp->name, "vm_reg_")) {
        /* Registration shape is the same for every callback: address in r0. */
        mre_event_register(rt, imp->name, a[0]);
        ret = 0;
    } else if (row != MOS_NULL && row->fn != MOS_NULL) {
        ret = row->fn(rt, a);
    } else {
        rt->api.unanswered++;
        rt->stub_returns_invented = 1;
        ret = 0;
    }
    if (rt->api.log != MOS_NULL) {
        rt->api.log(rt->api.log_user, imp->name, a[0], a[1], a[2], a[3], ret);
    }
    return ret;
}
