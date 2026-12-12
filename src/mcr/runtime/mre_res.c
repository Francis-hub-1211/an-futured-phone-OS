/* MasstelOS - MRE resource manager.
 *
 * vm_load_resource(name, size_out) returns a guest pointer to the resource
 * bytes and writes the length through size_out. The container table gives us
 * offset+size for 55 named resources in the test file, so this is a real
 * implementation, not a stub: the bytes are copied into guest heap memory.
 *
 * The size_out pointer is recorded in the state (pending_size_ptr) so the
 * diagnostics can show what the last load wrote.
 */
#include "mre_internal.h"

u32 mre_res_load(mre_runtime *rt, u32 name_addr, u32 size_addr)
{
    char name[MRE_NAME_MAX];
    const mcr_pk_res *res;
    u32 p;

    if (rt == MOS_NULL) {
        return 0;
    }
    if (!mcr_arm_read_cstr(&rt->cpu, name_addr, name, sizeof(name))) {
        rt->res.misses++;
        return 0;
    }
    {
        u32 n = 0;
        while (name[n] != '\0' && n + 1u < sizeof(rt->res.last_name)) {
            rt->res.last_name[n] = name[n];
            n++;
        }
        rt->res.last_name[n] = '\0';
    }
    res = mcr_container_res(&rt->container, name);
    if (res == MOS_NULL || res->size == 0) {
        rt->res.misses++;
        return 0;
    }
    p = mre_mem_alloc(rt, res->size);
    if (p == 0) {
        rt->res.misses++;
        return 0;
    }
    if (!mcr_arm_write_bytes(&rt->cpu, p, rt->file + res->offset, res->size)) {
        rt->res.misses++;
        return 0;
    }
    if (size_addr != 0) {
        mcr_arm_write_u32(&rt->cpu, size_addr, res->size);
    }
    rt->res.pending_size_ptr = size_addr;
    rt->res.loads++;
    return p;
}
