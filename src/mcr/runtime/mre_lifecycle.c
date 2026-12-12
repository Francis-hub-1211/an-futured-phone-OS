/* MasstelOS - MRE application lifecycle.
 *
 * The state set is deliberately small and every change carries a reason string
 * that the UI and the diagnostics can print:
 *
 *   EMPTY -> LOADED -> RUNNING -> STOPPED -> (close) EMPTY
 *                        |  ^
 *                        v  |
 *                      PAUSED        (reserved: the guest has no verified
 *                                     pause entry, so nothing calls it yet)
 *   any  -> FAULT -> (close) EMPTY
 *
 * A transition never allocates and never fails: the caller already owns the
 * memory. Anything that would need guest cooperation is refused in the module
 * that would have to fake it (see mre_event.c and mre_timer.c).
 */
#include "mre_internal.h"

void mre_lifecycle_set(mre_runtime *rt, mre_state state, const char *reason)
{
    u32 i = 0;

    if (rt == MOS_NULL) {
        return;
    }
    rt->state = (u8)state;
    if (reason == MOS_NULL) {
        reason = "";
    }
    while (reason[i] != '\0' && i + 1u < sizeof(rt->stop_reason)) {
        rt->stop_reason[i] = reason[i];
        i++;
    }
    rt->stop_reason[i] = '\0';
}
