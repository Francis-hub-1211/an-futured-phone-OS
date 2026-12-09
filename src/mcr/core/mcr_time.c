/* MasstelOS - MCR TimerService implementation. */
#include "mcr_time.h"

mcr_status mcr_time_init(mcr_time *t, const mos_platform *plat)
{
    int i;
    if (t == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    for (i = 0; i < MCR_MAX_TIMERS; i++) {
        t->timers[i].used = 0;
        t->timers[i].fn = MOS_NULL;
        t->timers[i].ctx = MOS_NULL;
        t->timers[i].period = 0;
        t->timers[i].last = 0;
        t->timers[i].periodic = 0;
    }
    t->plat = plat;
    t->fired = 0;
    t->missed = 0;
    t->ready = 1;
    return MCR_OK;
}

void mcr_time_shutdown(mcr_time *t)
{
    int i;
    if (t == MOS_NULL) {
        return;
    }
    for (i = 0; i < MCR_MAX_TIMERS; i++) {
        t->timers[i].used = 0;
        t->timers[i].fn = MOS_NULL;
    }
    t->ready = 0;
}

int mcr_time_start(mcr_time *t, u32 period_ms, int periodic, mcr_timer_fn fn, void *ctx)
{
    int i;
    u32 now;

    if (t == MOS_NULL || !t->ready || period_ms == 0 || fn == MOS_NULL) {
        return -MCR_ERR_ARG;
    }
    now = mcr_time_now(t);
    for (i = 0; i < MCR_MAX_TIMERS; i++) {
        if (!t->timers[i].used) {
            t->timers[i].used = 1;
            t->timers[i].periodic = (u8)(periodic != 0);
            t->timers[i].period = period_ms;
            t->timers[i].last = now;
            t->timers[i].fn = fn;
            t->timers[i].ctx = ctx;
            return i;
        }
    }
    return -MCR_ERR_LIMIT;
}

mcr_status mcr_time_stop(mcr_time *t, int id)
{
    if (t == MOS_NULL || id < 0 || id >= MCR_MAX_TIMERS) {
        return MCR_ERR_ARG;
    }
    if (!t->timers[id].used) {
        return MCR_ERR_STATE;
    }
    t->timers[id].used = 0;
    t->timers[id].fn = MOS_NULL;
    t->timers[id].ctx = MOS_NULL;
    return MCR_OK;
}

int mcr_time_tick(mcr_time *t, u32 now_ms)
{
    int i, fired = 0;

    if (t == MOS_NULL || !t->ready) {
        return 0;
    }
    for (i = 0; i < MCR_MAX_TIMERS; i++) {
        mcr_timer *tm = &t->timers[i];
        if (!tm->used || tm->fn == MOS_NULL) {
            continue;
        }
        if ((u32)(now_ms - tm->last) < tm->period) {
            continue;
        }
        if (tm->periodic) {
            /* Catch up by one period at most: firing N times because the loop
             * stalled would turn a slow frame into a burst of work. */
            tm->last = now_ms;
        } else {
            tm->used = 0;
        }
        t->fired++;
        fired++;
        tm->fn(i, tm->ctx);   /* may stop/replace this timer; index is ours */
    }
    return fired;
}

u32 mcr_time_now(const mcr_time *t)
{
    if (t == MOS_NULL || t->plat == MOS_NULL || t->plat->millis == MOS_NULL) {
        return 0;
    }
    return t->plat->millis();
}
