/* Guest test app for the ELF VXP loader (tools/mkelfapp.sh builds it into
 * tests/mcr/elfapp_fixture.h). Built position-independent like a GCC MRE app,
 * so the pointer table below becomes R_ARM_RELATIVE relocations that the
 * loader must apply, and started the MRE way: r0 = vm_get_sym_entry. */
typedef unsigned int u32;
typedef u32 (*sym_fn)(const char *name);
typedef u32 (*tick_fn)(void);

static const char *k_names[] = {"vm_get_tick_count", "vm_no_such_function"};
static volatile u32 k_index[2] = {0, 1}; /* runtime indexes: the table must be read */
static u32 k_table[3] = {1, 2, 3};
static u32 *const k_ptr = &k_table[1];  /* data pointer: another relocation */
volatile u32 g_result[6];

u32 app_entry(sym_fn get)
{
    const tick_fn tick = (tick_fn)get(k_names[k_index[0]]);
    g_result[0] = tick != 0 ? 0x600Du : 0xBADu;
    g_result[1] = tick != 0 ? tick() + 1u : 0;   /* the import really runs */
    g_result[2] = *k_ptr;                        /* 2 if the pointer was relocated */
    g_result[3] = (u32)k_names[k_index[1]][3];            /* 'n' read through a relocated pointer */
    g_result[4] = (u32)get;
    g_result[5] = 0xC0FFEEu;
    return 0x1234u;
}
