/* MasstelOS - MCR AppManager, AppLoader and AppLifecycle.
 *
 * One runtime object owns every bridge, so there is exactly one allocator, one
 * framebuffer and one keyboard handler in the system, and "close the app" is a
 * single function that returns every resource:
 *
 *   mcr_app_close(): stop backend -> drop resource cache -> free layers ->
 *                    drop file handles -> reset the arena -> leak check.
 *
 * States are explicit because the UI has to say something true. The reason a
 * start failed is kept in the slot (refusal) and shown by the diagnostics dump.
 *
 * Memory rule from the brief: an app never gets 48/64 MB. It gets the profile's
 * arena plus slots; the AppManager refuses a second running app, so the cap is
 * per device, not per app multiplied by four.
 */
#ifndef MCR_APP_H
#define MCR_APP_H

#include "mcr.h"
#include "mcr_api.h"
#include "mcr_audio.h"
#include "mcr_backend.h"
#include "mcr_fs.h"
#include "mcr_gfx.h"
#include "mcr_input.h"
#include "mcr_mem.h"
#include "mcr_res.h"
#include "mcr_time.h"
#include "mcr_vxp.h"
#include "mos_fb.h"
#include "mos_platform.h"

#define MCR_APP_NAME_MAX 64

typedef enum {
    MCR_APP_FREE = 0,
    MCR_APP_LOADED,    /* parsed + validated, backend chosen, not started  */
    MCR_APP_RUNNING,
    MCR_APP_PAUSED,
    MCR_APP_STOPPED,   /* ran, then stopped; resources still held          */
    MCR_APP_FAILED      /* open or start refused; reason in .refusal        */
} mcr_app_state;

typedef struct {
    u8 used;
    u8 state;
    u16 reserved;
    char name[MCR_APP_NAME_MAX];
    mcr_meta meta;
    u32 file_size;
    u32 mem_before;
    u32 mem_peak;
    u32 starts;
    u32 crashes;
    u32 started_ms;
    u32 ran_ms;
    const mcr_backend *backend;
    const char *refusal;
} mcr_app_slot;

typedef struct {
    const mos_platform *plat;
    const mcr_profile *prof;
    mcr_mem mem;
    mcr_gfx gfx;
    mcr_input input;
    mcr_time time;
    mcr_fs fs;
    mcr_res res;
    mcr_api api;
    mcr_audio audio;
    mcr_backend_registry backends;
    /* Backend descriptors live here, not on the stack of init: the registry
     * holds pointers to them for the whole life of the runtime. */
    mcr_backend be_elf;
    mcr_backend be_test;
    mcr_backend be_none;
    mcr_app_slot apps[MCR_MAX_APPS];
    mcr_fs_source image;      /* the mounted app image (read-only)          */
    int current;              /* slot index or -1                           */
    int allow_test_backend;
    u8 ready;
} mcr_runtime;

/* backing must outlive the runtime. It is split into arena + slots by the
 * profile; see mcr_mem_init. fb is the MasstelOS framebuffer. */
mcr_status mcr_runtime_init(mcr_runtime *rt, const mos_platform *plat,
                            const mcr_profile *prof, void *backing, u32 backing_bytes,
                            mos_fb *fb);
void mcr_runtime_shutdown(mcr_runtime *rt);

/* Mounts the image the file bridge reads resources from. One image at a time;
 * mounting a new one invalidates handles that pointed at the old one. */
mcr_status mcr_runtime_mount(mcr_runtime *rt, const u8 *data, u32 size);

/* Enables the test-only backend (host tests, no guest code). Never call this
 * from a build that runs on the phone. */
mcr_status mcr_runtime_allow_test(mcr_runtime *rt, int allow);

/* Loader: parse + validate + pick a backend. No guest code runs here, so a
 * malformed file costs no runtime state beyond the slot. */
int mcr_app_open(mcr_runtime *rt, const char *name, const u8 *data, u32 size);
mcr_status mcr_app_start(mcr_runtime *rt, int slot);
mcr_status mcr_app_pause(mcr_runtime *rt, int slot);
mcr_status mcr_app_resume(mcr_runtime *rt, int slot);
mcr_status mcr_app_tick(mcr_runtime *rt);
/* Forces a registered backend by name on a loaded slot. Host tests and the
 * diagnostics tool use it; a normal launch never calls it. */
mcr_status mcr_app_set_backend(mcr_runtime *rt, int slot, const char *backend_name);

/* Close returns every bridge resource and resets the arena. Returns MCR_OK, or
 * MCR_ERR_LEAK when a pool slot is still held (the diagnostics dump then shows
 * which module). */
mcr_status mcr_app_close(mcr_runtime *rt, int slot);

const char *mcr_app_state_name(int state);
const mcr_app_slot *mcr_app_get(const mcr_runtime *rt, int slot);
int mcr_app_current(const mcr_runtime *rt);

#endif /* MCR_APP_H */
