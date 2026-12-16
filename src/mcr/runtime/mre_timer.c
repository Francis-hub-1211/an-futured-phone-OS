/* Francis's OS - MRE timer service.
 *
 * vm_create_timer(interval_ms, callback) returns a 1-based id (the slot + 1),
 * the value the host harness records for Tank City's two timers. The callback
 * gets the timer id as its one argument. vm_delete_timer(id) frees the slot,
 * and a later vm_create_timer may reuse it (games create and delete timers
 * on every screen change).
 *
 * mre_timer_tick() is driven by the host with a millisecond clock. A timer
 * whose due time has passed is called once; the next due time is "now +
 * interval", so a slow frame never fires a timer in a burst. A timer created
 * or deleted from inside a callback takes effect on the next tick.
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
    u32 i;
    if (rt == MOS_NULL || cb == 0) {
        return 0;
    }
    for (i = 0; i < MRE_MAX_TIMERS; i++) {
        if (rt->timer.callback[i] == 0) {
            rt->timer.interval_ms[i] = interval_ms;
            rt->timer.callback[i] = cb;
            rt->timer.due_ms[i] = rt->now_ms + (interval_ms ? interval_ms : 1u);
            if (i + 1u > rt->timer.created) {
                rt->timer.created = i + 1u;
            }
            return i + 1u;
        }
    }
    rt->timer.refused++;
    return 0;
}

s32 mre_timer_delete(mre_runtime *rt, u32 id)
{
    if (rt == MOS_NULL || id == 0 || id > MRE_MAX_TIMERS || rt->timer.callback[id - 1u] == 0) {
        return -1;
    }
    rt->timer.callback[id - 1u] = 0;
    rt->timer.interval_ms[id - 1u] = 0;
    rt->timer.due_ms[id - 1u] = 0;
    return 0;
}

mcr_status mre_timer_tick(mre_runtime *rt, u32 now_ms, u32 budget)
{
    u32 i;
    u32 limit;
    if (rt == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    limit = rt->timer.created;
    for (i = 0; i < limit && !rt->exit_requested; i++) {
        const u32 cb = rt->timer.callback[i];
        mcr_status st;
        if (cb == 0 || (s32)(now_ms - rt->timer.due_ms[i]) < 0) {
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
