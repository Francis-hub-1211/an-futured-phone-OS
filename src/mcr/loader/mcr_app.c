/* MasstelOS - MCR AppManager, AppLoader, AppLifecycle. */
#include "mcr_app.h"

static void copy_name(char *dst, const char *src)
{
    int i = 0;
    if (src == MOS_NULL) {
        dst[0] = '\0';
        return;
    }
    while (i + 1 < MCR_APP_NAME_MAX && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

const char *mcr_app_state_name(int state)
{
    switch (state) {
    case MCR_APP_FREE:    return "FREE";
    case MCR_APP_LOADED:  return "LOADED";
    case MCR_APP_RUNNING: return "RUNNING";
    case MCR_APP_PAUSED:  return "PAUSED";
    case MCR_APP_STOPPED: return "STOPPED";
    case MCR_APP_FAILED:  return "FAILED";
    default:              return "UNKNOWN";
    }
}

mcr_status mcr_runtime_init(mcr_runtime *rt, const mos_platform *plat,
                            const mcr_profile *prof, void *backing, u32 backing_bytes,
                            mos_fb *fb)
{
    mcr_status st;
    int i;

    if (rt == MOS_NULL || plat == MOS_NULL || prof == MOS_NULL ||
        backing == MOS_NULL || fb == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    {
        u8 *p = (u8 *)rt;
        u32 k;
        for (k = 0; k < (u32)sizeof(*rt); k++) {
            p[k] = 0;
        }
    }
    rt->plat = plat;
    rt->prof = prof;
    rt->current = -1;

    st = mcr_mem_init(&rt->mem, prof, backing, backing_bytes);
    if (st != MCR_OK) {
        return st;
    }
    st = mcr_gfx_init(&rt->gfx, &rt->mem, prof, fb);
    if (st != MCR_OK) {
        return st;
    }
    st = mcr_input_init(&rt->input);
    if (st != MCR_OK) {
        return st;
    }
    st = mcr_time_init(&rt->time, plat);
    if (st != MCR_OK) {
        return st;
    }
    st = mcr_fs_init(&rt->fs, MOS_NULL);
    if (st != MCR_OK) {
        return st;
    }
    st = mcr_res_init(&rt->res, &rt->mem, prof, &rt->fs);
    if (st != MCR_OK) {
        return st;
    }
    st = mcr_api_init(&rt->api, &rt->gfx, &rt->input);
    if (st != MCR_OK) {
        return st;
    }
    st = mcr_audio_init(&rt->audio, MOS_NULL, MOS_NULL);
    if (st != MCR_OK) {
        return st;
    }

    mcr_backend_registry_init(&rt->backends);
    mcr_backend_builtins(&rt->be_elf, &rt->be_test, &rt->be_none);
    /* Order matters: the honest backend is tried first, so enabling the test
     * backend cannot change what a release build does with a real app. */
    mcr_backend_register(&rt->backends, &rt->be_elf);
    mcr_backend_register(&rt->backends, &rt->be_none);

    for (i = 0; i < MCR_MAX_APPS; i++) {
        rt->apps[i].used = 0;
        rt->apps[i].state = MCR_APP_FREE;
        rt->apps[i].backend = MOS_NULL;
        rt->apps[i].refusal = MOS_NULL;
    }
    rt->ready = 1;
    return MCR_OK;
}

void mcr_runtime_shutdown(mcr_runtime *rt)
{
    int i;
    if (rt == MOS_NULL) {
        return;
    }
    for (i = 0; i < MCR_MAX_APPS; i++) {
        if (rt->apps[i].used) {
            mcr_app_close(rt, i);
        }
    }
    mcr_res_shutdown(&rt->res);
    mcr_fs_shutdown(&rt->fs);
    mcr_time_shutdown(&rt->time);
    mcr_input_shutdown(&rt->input);
    mcr_gfx_shutdown(&rt->gfx);
    mcr_api_shutdown(&rt->api);
    mcr_audio_shutdown(&rt->audio);
    mcr_mem_shutdown(&rt->mem);
    rt->ready = 0;
}

mcr_status mcr_runtime_mount(mcr_runtime *rt, const u8 *data, u32 size)
{
    if (rt == MOS_NULL || !rt->ready) {
        return MCR_ERR_ARG;
    }
    if (data == MOS_NULL || size == 0) {
        return MCR_ERR_ARG;
    }
    if (size > MCR_MAX_VXP_BYTES) {
        return MCR_ERR_LIMIT;
    }
    mcr_fs_source_from_memory(&rt->image, data, size);
    rt->fs.root = &rt->image;
    return MCR_OK;
}

mcr_status mcr_runtime_allow_test(mcr_runtime *rt, int allow)
{
    u16 i;

    if (rt == MOS_NULL || !rt->ready) {
        return MCR_ERR_ARG;
    }
    rt->allow_test_backend = allow != 0;
    for (i = 0; i < rt->backends.count; i++) {
        if (rt->backends.items[i] == &rt->be_test) {
            return MCR_OK;   /* already registered */
        }
    }
    if (!allow) {
        return MCR_OK;      /* not present, nothing to remove */
    }
    /* Appended last: a real file still picks mre-elf-arm first and is refused
     * there, so the test backend never changes what happens to a real VXP. */
    return mcr_backend_register(&rt->backends, &rt->be_test);
}

int mcr_app_open(mcr_runtime *rt, const char *name, const u8 *data, u32 size)
{
    int slot;
    mcr_status st;
    mcr_app_slot *a;
    const char *why = MOS_NULL;

    if (rt == MOS_NULL || !rt->ready || data == MOS_NULL || size == 0) {
        return -MCR_ERR_ARG;
    }
    if (size > MCR_MAX_VXP_BYTES) {
        return -MCR_ERR_LIMIT;
    }

    for (slot = 0; slot < MCR_MAX_APPS; slot++) {
        if (!rt->apps[slot].used) {
            break;
        }
    }
    if (slot == MCR_MAX_APPS) {
        return -MCR_ERR_LIMIT;
    }

    a = &rt->apps[slot];
    a->used = 1;
    a->state = MCR_APP_FAILED;
    a->file_size = size;
    a->starts = 0;
    a->crashes = 0;
    a->mem_before = mcr_mem_used(&rt->mem);
    a->mem_peak = a->mem_before;
    a->backend = MOS_NULL;
    copy_name(a->name, name);

    st = mcr_vxp_parse(data, size, &a->meta);
    if (st != MCR_OK) {
        a->refusal = mcr_status_text(st);
        return slot;   /* the slot exists so diagnostics can explain the file */
    }
    st = mcr_vxp_validate(data, size, &a->meta, MOS_NULL);
    if (st != MCR_OK) {
        a->refusal = mcr_status_text(st);
        return slot;
    }

    a->backend = mcr_backend_pick(&rt->backends, &a->meta, &why);
    if (a->backend == MOS_NULL) {
        a->refusal = why != MOS_NULL ? why : "no backend";
        return slot;
    }
    a->state = MCR_APP_LOADED;
    a->refusal = MOS_NULL;
    return slot;
}

mcr_status mcr_app_set_backend(mcr_runtime *rt, int slot, const char *backend_name)
{
    u16 i;
    mcr_app_slot *a;

    if (rt == MOS_NULL || slot < 0 || slot >= MCR_MAX_APPS || backend_name == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    a = &rt->apps[slot];
    if (!a->used) {
        return MCR_ERR_ARG;
    }
    for (i = 0; i < rt->backends.count; i++) {
        const mcr_backend *b = rt->backends.items[i];
        const char *n = b->name;
        const char *w = backend_name;
        if (b == MOS_NULL || n == MOS_NULL) {
            continue;
        }
        while (*n != '\0' && *n == *w) {
            n++;
            w++;
        }
        if (*n == '\0' && *w == '\0') {
            a->backend = b;
            a->state = MCR_APP_LOADED;
            a->refusal = MOS_NULL;
            return MCR_OK;
        }
    }
    return MCR_ERR_ARG;
}

mcr_status mcr_app_start(mcr_runtime *rt, int slot)
{
    mcr_app_slot *a;
    mcr_status st;

    if (rt == MOS_NULL || slot < 0 || slot >= MCR_MAX_APPS) {
        return MCR_ERR_ARG;
    }
    a = &rt->apps[slot];
    if (!a->used) {
        return MCR_ERR_ARG;
    }
    if (a->state != MCR_APP_LOADED && a->state != MCR_APP_STOPPED &&
        a->state != MCR_APP_PAUSED) {
        return MCR_ERR_STATE;
    }
    if (a->backend == MOS_NULL || a->backend->start == MOS_NULL) {
        a->state = MCR_APP_FAILED;
        a->refusal = a->backend != MOS_NULL ? a->backend->why : "no backend";
        return MCR_ERR_UNSUPPORTED;
    }
    if (rt->current >= 0 && rt->current != slot) {
        /* One app at a time: it is a 240x320 phone with one framebuffer. */
        return MCR_ERR_BUSY;
    }

    st = a->backend->start(a, &a->meta);
    if (st != MCR_OK) {
        a->state = MCR_APP_FAILED;
        a->refusal = a->backend->why != MOS_NULL ? a->backend->why : mcr_status_text(st);
        if (st == MCR_ERR_UNSUPPORTED) {
            return st;
        }
        a->crashes++;
        return MCR_ERR_CRASH;
    }
    a->starts++;
    a->state = MCR_APP_RUNNING;
    a->started_ms = mcr_time_now(&rt->time);
    rt->current = slot;
    rt->backends.starts++;
    return MCR_OK;
}

mcr_status mcr_app_pause(mcr_runtime *rt, int slot)
{
    mcr_app_slot *a;
    if (rt == MOS_NULL || slot < 0 || slot >= MCR_MAX_APPS) {
        return MCR_ERR_ARG;
    }
    a = &rt->apps[slot];
    if (!a->used || a->state != MCR_APP_RUNNING) {
        return MCR_ERR_STATE;
    }
    a->state = MCR_APP_PAUSED;
    return MCR_OK;
}

mcr_status mcr_app_resume(mcr_runtime *rt, int slot)
{
    mcr_app_slot *a;
    if (rt == MOS_NULL || slot < 0 || slot >= MCR_MAX_APPS) {
        return MCR_ERR_ARG;
    }
    a = &rt->apps[slot];
    if (!a->used || a->state != MCR_APP_PAUSED) {
        return MCR_ERR_STATE;
    }
    a->state = MCR_APP_RUNNING;
    return MCR_OK;
}

mcr_status mcr_app_tick(mcr_runtime *rt)
{
    mcr_app_slot *a;

    if (rt == MOS_NULL || !rt->ready || rt->current < 0) {
        return MCR_OK;
    }
    a = &rt->apps[rt->current];
    if (!a->used || a->state != MCR_APP_RUNNING) {
        return MCR_OK;
    }
    if (a->backend != MOS_NULL && a->backend->tick != MOS_NULL) {
        mcr_status st = a->backend->tick(a);
        if (st != MCR_OK) {
            a->crashes++;
            a->state = MCR_APP_FAILED;
            a->refusal = "backend tick failed";
            rt->current = -1;
            return MCR_ERR_CRASH;
        }
    }
    mcr_time_tick(&rt->time, mcr_time_now(&rt->time));
    return MCR_OK;
}

mcr_status mcr_app_close(mcr_runtime *rt, int slot)
{
    mcr_app_slot *a;
    mcr_mem_stats st;
    int i;

    if (rt == MOS_NULL || slot < 0 || slot >= MCR_MAX_APPS) {
        return MCR_ERR_ARG;
    }
    a = &rt->apps[slot];
    if (!a->used) {
        return MCR_ERR_STATE;
    }

    if (a->state == MCR_APP_RUNNING || a->state == MCR_APP_PAUSED) {
        a->ran_ms = (u32)(mcr_time_now(&rt->time) - a->started_ms);
        if (a->backend != MOS_NULL && a->backend->stop != MOS_NULL) {
            a->backend->stop(a);
        }
    }
    if (rt->current == slot) {
        rt->current = -1;
    }

    /* Layers, cache and handles first, then the arena, then the leak check: the
     * order is the point of having one owner for all of them. */
    for (i = 0; i < MCR_MAX_LAYERS; i++) {
        if (rt->gfx.layers[i].used) {
            mcr_gfx_delete_layer(&rt->gfx, i);
        }
    }
    mcr_res_cache_drop(&rt->res);
    for (i = 0; i < MCR_MAX_FILES; i++) {
        if (rt->fs.files[i].used) {
            mcr_fs_close(&rt->fs, i);
        }
    }
    a->mem_peak = rt->mem.stats.peak;
    mcr_mem_arena_reset(&rt->mem);

    a->used = 0;
    a->state = MCR_APP_FREE;
    a->backend = MOS_NULL;
    a->refusal = MOS_NULL;

    if (mcr_mem_check_leaks(&rt->mem, &st)) {
        /* A slot left behind is a bug in MCR or in a bridge, not in the app. */
        return MCR_ERR_LEAK;
    }
    return MCR_OK;
}

const mcr_app_slot *mcr_app_get(const mcr_runtime *rt, int slot)
{
    if (rt == MOS_NULL || slot < 0 || slot >= MCR_MAX_APPS) {
        return MOS_NULL;
    }
    if (!rt->apps[slot].used) {
        return MOS_NULL;
    }
    return &rt->apps[slot];
}

int mcr_app_current(const mcr_runtime *rt)
{
    return rt == MOS_NULL ? -1 : rt->current;
}
