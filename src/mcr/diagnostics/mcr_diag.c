/* MasstelOS - MCRDiagnostics implementation. */
#include "mcr_diag.h"

/* Tiny append-only writer. Keeps the module usable on the phone, where there is
 * no stdio, and makes the report byte-identical between host and target. */
typedef struct {
    char *buf;
    u32 cap;
    u32 len;
    u8 full;
} writer;

static void w_ch(writer *w, char c)
{
    if (w->len + 1 >= w->cap) {
        w->full = 1;
        return;
    }
    w->buf[w->len++] = c;
}

static void w_str(writer *w, const char *s)
{
    if (s == MOS_NULL) {
        s = "-";
    }
    while (*s != '\0') {
        w_ch(w, *s++);
    }
}

static void w_u32(writer *w, u32 v)
{
    char tmp[11];
    int n = 0;
    if (v == 0) {
        w_ch(w, '0');
        return;
    }
    while (v > 0 && n < 10) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n-- > 0) {
        w_ch(w, tmp[n]);
    }
}

static void w_kv(writer *w, const char *key, u32 value)
{
    w_str(w, key);
    w_ch(w, '=');
    w_u32(w, value);
    w_ch(w, '\n');
}

void mcr_diag_snapshot_get(const mcr_runtime *rt, mcr_diag_snapshot *out)
{
    int i;

    if (out == MOS_NULL) {
        return;
    }
    {
        u8 *p = (u8 *)out;
        u32 k;
        for (k = 0; k < (u32)sizeof(*out); k++) {
            p[k] = 0;
        }
    }
    if (rt == MOS_NULL) {
        return;
    }

    out->profile_name = rt->prof != MOS_NULL ? rt->prof->name : "?";
    out->mem_used = rt->mem.stats.used;
    out->mem_peak = rt->mem.stats.peak;
    out->mem_cap = rt->mem.stats.cap;
    out->mem_allocs = rt->mem.stats.allocs;
    out->mem_fails = rt->mem.stats.failures;
    out->pool_live = rt->mem.stats.pool_live;
    out->pool_peak = rt->mem.stats.pool_peak;
    out->low_memory = (u8)mcr_mem_low(&rt->mem);

    for (i = 0; i < MCR_MAX_LAYERS; i++) {
        if (rt->gfx.layers[i].used) {
            out->gfx_layers++;
        }
    }
    out->gfx_pixels = rt->gfx.pixels_used;
    out->gfx_flush_calls = rt->gfx.flush_calls;
    out->gfx_pixels_flushed = rt->gfx.pixels_flushed;

    out->keys_delivered = rt->input.delivered;
    out->keys_dropped = rt->input.dropped;
    out->timers_fired = rt->time.fired;
    out->fs_opens = rt->fs.opens;
    out->fs_errors = rt->fs.errors;
    out->res_bytes = rt->res.bytes_read;
    out->res_cache_hits = rt->res.cache_hits;
    out->res_cache_misses = rt->res.cache_misses;

    out->api_implemented = mcr_api_implemented_count();
    {
        u16 n = 0;
        (void)mcr_api_table(&n);
        out->api_total = n;
    }
    out->api_calls = rt->api.calls;

    {
        int pick = rt->current;
        if (pick < 0 || pick >= MCR_MAX_APPS || !rt->apps[pick].used) {
            /* Nothing running: report the first slot that exists, so a refused
             * app still shows its reason instead of a blank line. */
            pick = -1;
            for (i = 0; i < MCR_MAX_APPS; i++) {
                if (rt->apps[i].used) {
                    pick = i;
                    break;
                }
            }
        }
        if (pick >= 0) {
        const mcr_app_slot *a = &rt->apps[pick];
        u32 k;
        out->app_state = a->state;
        for (k = 0; k + 1 < MCR_APP_NAME_MAX && a->name[k] != '\0'; k++) {
            out->app_name[k] = a->name[k];
        }
        out->app_name[k] = '\0';
        out->app_refusal = a->refusal;
        out->app_backend = a->backend != MOS_NULL ? a->backend->name : MOS_NULL;
        out->app_restarts = a->starts;
        out->app_crashes = a->crashes;
        }
    }
    for (i = 0; i < MCR_MAX_APPS; i++) {
        if (rt->apps[i].used) {
            out->apps_loaded++;
        }
    }
}

u32 mcr_diag_report(const mcr_runtime *rt, char *buf, u32 cap)
{
    mcr_diag_snapshot s;
    writer w;

    if (buf == MOS_NULL || cap < 2) {
        return 0;
    }
    w.buf = buf;
    w.cap = cap;
    w.len = 0;
    w.full = 0;

    mcr_diag_snapshot_get(rt, &s);

    w_str(&w, "mcr.version=");
    w_u32(&w, MCR_VERSION_MAJOR);
    w_ch(&w, '.');
    w_u32(&w, MCR_VERSION_MINOR);
    w_ch(&w, '.');
    w_u32(&w, MCR_VERSION_PATCH);
    w_ch(&w, '\n');
    w_str(&w, "mcr.profile=");
    w_str(&w, s.profile_name);
    w_ch(&w, '\n');

    w_kv(&w, "mem.used", s.mem_used);
    w_kv(&w, "mem.peak", s.mem_peak);
    w_kv(&w, "mem.cap", s.mem_cap);
    w_kv(&w, "mem.allocs", s.mem_allocs);
    w_kv(&w, "mem.failures", s.mem_fails);
    w_kv(&w, "mem.pool_live", s.pool_live);
    w_kv(&w, "mem.pool_peak", s.pool_peak);
    w_kv(&w, "mem.low", s.low_memory);

    w_kv(&w, "gfx.layers", s.gfx_layers);
    w_kv(&w, "gfx.pixels", s.gfx_pixels);
    w_kv(&w, "gfx.flush_calls", s.gfx_flush_calls);
    w_kv(&w, "gfx.pixels_flushed", s.gfx_pixels_flushed);

    w_kv(&w, "input.delivered", s.keys_delivered);
    w_kv(&w, "input.dropped", s.keys_dropped);
    w_kv(&w, "timer.fired", s.timers_fired);
    w_kv(&w, "fs.opens", s.fs_opens);
    w_kv(&w, "fs.errors", s.fs_errors);
    w_kv(&w, "res.bytes", s.res_bytes);
    w_kv(&w, "res.cache_hits", s.res_cache_hits);
    w_kv(&w, "res.cache_misses", s.res_cache_misses);

    w_kv(&w, "api.implemented", s.api_implemented);
    w_kv(&w, "api.total", s.api_total);
    w_kv(&w, "api.calls", s.api_calls);

    w_kv(&w, "app.loaded", s.apps_loaded);
    w_kv(&w, "app.state", s.app_state);
    w_str(&w, "app.name=");
    w_str(&w, s.app_name[0] != '\0' ? s.app_name : "-");
    w_ch(&w, '\n');
    w_str(&w, "app.backend=");
    w_str(&w, s.app_backend != MOS_NULL ? s.app_backend : "-");
    w_ch(&w, '\n');
    w_str(&w, "app.refusal=");
    w_str(&w, s.app_refusal != MOS_NULL ? s.app_refusal : "-");
    w_ch(&w, '\n');
    w_kv(&w, "app.restarts", s.app_restarts);
    w_kv(&w, "app.crashes", s.app_crashes);

    buf[w.len] = '\0';
    return w.len;
}

u16 mcr_diag_api_lines(char *buf, u32 cap)
{
    const mcr_api_entry *t;
    u16 n = 0, i, count = 0;
    writer w;

    if (buf == MOS_NULL || cap < 2) {
        return 0;
    }
    t = mcr_api_table(&count);
    w.buf = buf;
    w.cap = cap;
    w.len = 0;
    w.full = 0;
    for (i = 0; i < count; i++) {
        w_str(&w, t[i].name);
        w_ch(&w, '=');
        w_str(&w, mcr_api_status_name(t[i].status));
        w_ch(&w, '\n');
        n++;
        if (w.full) {
            break;
        }
    }
    buf[w.len] = '\0';
    return n;
}
