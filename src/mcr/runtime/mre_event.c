/* MasstelOS - MRE event subsystem.
 *
 * What is verified from the guest code (Tank City, RO offset 0x193bc):
 *   sysevt   void cb(VMINT event, VMINT param)
 *            event 2 = app start, 3 = pause, 4 = resume, 6 = exit
 *   keyboard void cb(VMINT event, VMINT key)
 *            vmio.h: event 1 = key up, 2 = key down, 3 = long press,
 *            4 = repeat
 *   pen      void cb(VMINT event, VMINT x, VMINT y)
 *            event 1 = pen down, 2 = pen move
 * The app's own switch statements are the evidence; the event numbers are
 * read from its jump tables, not guessed.
 *
 * vmio.h key codes: UP=-1, DOWN=-2, LEFT=-3, RIGHT=-4, OK=-5,
 * SOFT_LEFT=-6, SOFT_RIGHT=-7, CLEAR=-8, BACK=-9, digits '0'..'9',
 * POUND=35, STAR=42.
 *
 * A callback is entered the way the MRE kernel enters it: its own stack frame
 * with LR pointing at the idle trap, so the return parks the guest and the run
 * loop stops. Registers of the parked context are saved and put back, so the
 * app's own state (r9 = data base) survives the call.
 */
#include "mre_internal.h"
#include "mcr_arm_internal.h"

void mre_event_reset(mre_runtime *rt)
{
    if (rt == MOS_NULL) {
        return;
    }
    rt->ev.sysevt_cb = 0;
    rt->ev.keyboard_cb = 0;
    rt->ev.pen_cb = 0;
    rt->ev.registrations = 0;
    rt->ev.unknown_registrations = 0;
    rt->ev.delivered = 0;
    rt->ev.faults = 0;
}

void mre_event_register(mre_runtime *rt, const char *name, u32 cb)
{
    if (rt == MOS_NULL || name == MOS_NULL) {
        return;
    }
    rt->ev.registrations++;
    if (mre_streq(name, "vm_reg_sysevt_callback")) {
        rt->ev.sysevt_cb = cb;
    } else if (mre_streq(name, "vm_reg_keyboard_callback")) {
        rt->ev.keyboard_cb = cb;
    } else if (mre_streq(name, "vm_reg_pen_callback")) {
        rt->ev.pen_cb = cb;
    } else if (mre_streq(name, "vm_reg_res_provider")) {
        rt->snd.provider = cb;
    } else {
        rt->ev.unknown_registrations++;
    }
}

mcr_status mre_event_call(mre_runtime *rt, u32 addr, u32 a0, u32 a1, u32 a2,
                          u32 budget)
{
    return mre_event_call_ret(rt, addr, a0, a1, a2, budget, MOS_NULL);
}

mcr_status mre_event_call_ret(mre_runtime *rt, u32 addr, u32 a0, u32 a1, u32 a2,
                              u32 budget, u32 *ret)
{
    mcr_arm saved;
    mcr_arm_status st;
    u32 sp;

    if (ret != MOS_NULL) {
        *ret = 0;
    }
    if (rt == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    if (addr == 0) {
        return MCR_ERR_STATE;
    }
    saved = rt->cpu;
    sp = MRE_STACK_BASE + MRE_STACK_SZ - 8;
    rt->cpu.r[0] = a0;
    rt->cpu.r[1] = a1;
    rt->cpu.r[2] = a2;
    rt->cpu.r[3] = 0;
    rt->cpu.r[12] = 0;
    rt->cpu.r[13] = sp;
    rt->cpu.r[14] = MRE_IDLE_ADDR;
    /* Bit 0 of a callback address selects Thumb, exactly as BX would. */
    mcr_arm_x_bx(&rt->cpu, addr);
    mcr_arm_write_u32(&rt->cpu, sp, 0);
    mcr_arm_write_u32(&rt->cpu, sp + 4, MRE_IDLE_ADDR);

    st = mcr_arm_run(&rt->cpu, budget, MRE_IDLE_ADDR);
    rt->ev.delivered++;
    /* Statistics outlive the register restore below. */
    if (rt->cpu.null_reads != saved.null_reads) {
        if (saved.null_reads == 0) {
            saved.null_first_addr = rt->cpu.null_first_addr;
            saved.null_first_pc = rt->cpu.null_first_pc;
        }
        saved.null_reads = rt->cpu.null_reads;
    }
    /* vm_exit_app stops the guest mid-call through the SVC handler; that is
     * a clean end, not a fault. */
    if (rt->exit_requested) {
        rt->cpu = saved;
        return MCR_OK;
    }
    if (st == MCR_ARM_OK || st == MCR_ARM_ERR_LIMIT) {
        if (ret != MOS_NULL && st == MCR_ARM_OK) {
            *ret = rt->cpu.r[0];
        }
        rt->cpu = saved;
        return MCR_OK;
    }
    /* On a fault the CPU is NOT restored: stop_pc, the registers and LR are
     * what a debugger needs to find the cause. */
    rt->ev.faults++;
    mre_lifecycle_set(rt, MRE_STATE_FAULT, mcr_arm_status_name((int)st));
    return MCR_ERR_CRASH;
}
