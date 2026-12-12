/* MasstelOS - MRE timer service.
 *
 * vm_create_timer(interval_ms, callback) returns a timer id. The host harness
 * recorded exactly that pair for the two timers Tank City creates, so the
 * registration is evidence-based. What is missing is the tick source: MRE's
 * timer period and the guest callback arguments are not verified, so this
 * module records the timers and leaves delivery to the run loop phase.
 */
#include "mre_internal.h"

void mre_timer_reset(mre_runtime *rt)
{
    u32 i;

    if (rt == MOS_NULL) {
        return;
    }
    for (i = 0; i < MRE_MAX_TIMERS; i++) {
        rt->timer.interval_ms[i] = 0;
        rt->timer.callback[i] = 0;
    }
    rt->timer.created = 0;
    rt->timer.refused = 0;
}

u32 mre_timer_create(mre_runtime *rt, u32 interval_ms, u32 cb)
{
    if (rt == MOS_NULL) {
        return 0;
    }
    if (rt->timer.created >= MRE_MAX_TIMERS) {
        rt->timer.refused++;
        return 0;
    }
    rt->timer.interval_ms[rt->timer.created] = interval_ms;
    rt->timer.callback[rt->timer.created] = cb;
    rt->timer.created++;
    return rt->timer.created;   /* 1-based id, as the harness returns */
}
