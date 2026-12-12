/* MasstelOS - MRE event subsystem.
 *
 * What is real: the three callback registrations the guest makes (system event,
 * keyboard, pen) are recorded, and the addresses are kept so a later event
 * pump can call them.
 *
 * What is not: the event *dispatch* itself. Calling a guest callback needs a
 * verified argument set per event type, and no header that states it was found.
 * Firing a callback with invented arguments would corrupt guest state, so
 * mre_event_deliver() is not implemented here on purpose; the registry and the
 * queue are, and docs/mcr/MRE_API_MATRIX.md records the gap.
 */
#include "mre_internal.h"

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
    } else {
        rt->ev.unknown_registrations++;
    }
}
