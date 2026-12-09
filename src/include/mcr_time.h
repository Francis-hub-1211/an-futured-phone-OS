/* MasstelOS - MCR TimerService.
 *
 * MRE apps create timers and expect a callback. MCR keeps a fixed table of
 * MCR_MAX_TIMERS entries (no allocation per timer) and fires due entries from
 * one place in the main loop, so there is no timer thread and no polling loop
 * of our own.
 *
 * Time arithmetic is wrap-safe: (u32)(now - last) >= period works across the
 * 49.7-day millisecond wrap, which a plain now > last check does not.
 */
#ifndef MCR_TIME_H
#define MCR_TIME_H

#include "mcr.h"
#include "mos_platform.h"

typedef void (*mcr_timer_fn)(int timer_id, void *ctx);

typedef struct {
    u8 used;
    u8 periodic;
    u16 reserved;
    u32 period;
    u32 last;
    mcr_timer_fn fn;
    void *ctx;
} mcr_timer;

typedef struct {
    mcr_timer timers[MCR_MAX_TIMERS];
    const mos_platform *plat;
    u32 fired;
    u32 missed;    /* due but the table had no free slot for a callback */
    u8 ready;
} mcr_time;

mcr_status mcr_time_init(mcr_time *t, const mos_platform *plat);
void mcr_time_shutdown(mcr_time *t);

/* Returns a timer id >= 0, or a negative mcr_status. period_ms == 0 is refused:
 * a zero-period timer is a busy loop wearing a timer's clothes. */
int mcr_time_start(mcr_time *t, u32 period_ms, int periodic, mcr_timer_fn fn, void *ctx);
mcr_status mcr_time_stop(mcr_time *t, int id);

/* Fires every timer whose period elapsed. now_ms comes from mos_plat->millis()
 * so the test harness can drive virtual time. Returns the number fired. */
int mcr_time_tick(mcr_time *t, u32 now_ms);
u32 mcr_time_now(const mcr_time *t);

#endif /* MCR_TIME_H */
