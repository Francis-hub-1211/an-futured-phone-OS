/* MasstelOS - MRE timer service.
 *
 * vm_create_timer(interval_ms, callback) returns a 1-based id, exactly what the
 * host harness records for the two timers Tank City creates. The callback takes
 * one argument (the timer id): the guest's own timer handler reads it that way.
 *
 * mre_timer_tick() is driven by the host loop with a millisecond clock. A timer
 * whose due time has passed is called once; its next due time moves forward by
 * one interval, so a slow frame never fires the same timer in a burst.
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
        rt->timer.due_ms[i] = 0;
    }
    rt->timer.created = 0;
    rt->timer.refused = 0;
    rt->timer.fired = 0;
}

u32 mre_timer_create(mre_runtime *rt, u32 interval_ms, u32 cb)
{
    u32 id;

    if (rt == MOS_NULL) {
        return 0;
    }
    if (rt->timer.created >= MRE_MAX_TIMERS) {
        rt->timer.refused++;
        return 0;
    }
    id = rt->timer.created + 1u;
    rt->timer.interval_ms[rt->timer.created] = interval_ms;
    rt->timer.callback[rt->timer.created] = cb;
    rt->timer.due_ms[rt->timer.created] = interval_ms;
    rt->timer.created++;
    return id;
}

mcr_status mre_timer_tick(mre_runtime *rt, u32 now_ms, u32 budget)
{
    u32 i;

    if (rt == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    for (i = 0; i < rt->timer.created; i++) {
        const u32 cb = rt->timer.callback[i];
        mcr_status st;

        if (cb == 0 || now_ms < rt->timer.due_ms[i]) {
            continue;
        }
        rt->timer.due_ms[i] = now_ms + (rt->timer.interval_ms[i] ? rt->timer.interval_ms[i] : 1u);
        rt->timer.fired++;
        st = mre_event_call(rt, cb, i + 1u, 0, 0, budget);
        if (st != MCR_OK) {
            return st;
        }
    }
    return MCR_OK;
}
