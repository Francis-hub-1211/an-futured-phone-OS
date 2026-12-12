/* MasstelOS - MRE Runtime subsystem (public API).
 *
 * This is the runtime that runs a MediaTek MRE/VXP application: it unpacks the
 * container, lays the guest memory out the way the phone's MRE kernel does,
 * executes the ARM code with mcr_arm, and answers the vm_* imports from our own
 * bridges (graphics, memory, resource, timer, event, input).
 *
 * Module map (one concern per C file, see docs/mcr/MRE_RUNTIME_ARCHITECTURE.md):
 *   mre_runtime.c    Runtime Manager: states, SVC entry, run loop, close
 *   mre_loader.c     server. VXP loader: container -> guest regions
 *   mre_api.c        server. API registry + trampolines + dispatch
 *   mre_mem.c        guest heap (bump allocator, reset on close)
 *   mre_gfx.c        graphics bridge: screen buffer, clip, fill, rect
 *   mre_event.c      callback registry + event queue
 *   mre_input.c      keypad events for the guest
 *   mre_timer.c      timer service
 *   mre_res.c        resource manager (by name, from the container)
 *   mre_lifecycle.c  application lifecycle transitions
 *
 * Honesty rules kept from the earlier phases:
 *   - a vm_* import with no verified signature gets no invented ABI: it is
 *     recorded, counts as unanswered, and returns 0;
 *   - Thumb, coprocessor and MMU stay stopped with a named error;
 *   - nothing here touches hardware directly. Pixels land in the runtime's own
 *     screen buffer, which the caller blits to mos_fb.
 */
#ifndef MRE_RUNTIME_H
#define MRE_RUNTIME_H

#include "mcr.h"
#include "mcr_arm.h"
#include "mcr_container.h"

#define MRE_SCREEN_W 240
#define MRE_SCREEN_H 320
#define MRE_MAX_IMPORTS 96
#define MRE_NAME_MAX 48
#define MRE_MAX_TIMERS 8
#define MRE_INPUT_QUEUE 16

/* Guest layout. Every number is the one the working host harness uses
 * (tools/mcr_host/mcr_host.py); see docs/mcr/MRE_RUNTIME_ARCHITECTURE.md §3. */
#define MRE_IMAGE_BASE    0x00100000u
#define MRE_CONTEXT_PAGE  0x01FFF000u
#define MRE_DATA_BASE     0x02000000u
#define MRE_STACK_BASE    0x02100000u
#define MRE_HEAP_BASE     0x04000000u
#define MRE_STUB_PAGE     0x00200000u
#define MRE_IDLE_ADDR     0x002F0000u

#define MRE_IMAGE_MAX     (512u * 1024u)
#define MRE_CONTEXT_SZ    0x1000u
#define MRE_DATA_SZ       0x10000u
#define MRE_STACK_SZ      0x10000u
#define MRE_HEAP_SZ       (1024u * 1024u)
#define MRE_STUB_SZ       0x4000u
/* RGB565 screen, kept in the backing block so an idle runtime owns no pixels. */
#define MRE_SCREEN_BYTES  ((u32)MRE_SCREEN_W * MRE_SCREEN_H * 2u)

/* What the runtime is doing right now. */
typedef enum {
    MRE_STATE_EMPTY = 0,   /* no image, no memory claimed            */
    MRE_STATE_LOADED,      /* image mapped, no instruction executed  */
    MRE_STATE_RUNNING,     /* inside mre_runtime_run                 */
    MRE_STATE_STOPPED,     /* the app returned or called SYS_EXIT    */
    MRE_STATE_FAULT        /* the run stopped on an error            */
} mre_state;

/* Which subsystem answers an import. Used by the API matrix. */
typedef enum {
    MRE_SUB_NONE = 0,
    MRE_SUB_SYSTEM,
    MRE_SUB_GRAPHICS,
    MRE_SUB_MEMORY,
    MRE_SUB_RESOURCE,
    MRE_SUB_TIMER,
    MRE_SUB_EVENT,
    MRE_SUB_INPUT,
    MRE_SUB_SOUND,
    MRE_SUB_FILE
} mre_subsystem;

/* How much evidence stands behind a registry row. */
typedef enum {
    MRE_EV_UNKNOWN = 0,          /* name only, nothing else             */
    MRE_EV_INFERRED,             /* behaviour read from the guest code  */
    MRE_EV_STRONGLY_SUPPORTED,   /* two independent sources agree       */
    MRE_EV_CONFIRMED             /* header or harness proves it         */
} mre_evidence;

typedef void (*mre_log_fn)(void *user, const char *name, u32 r0, u32 r1,
                           u32 r2, u32 r3, u32 ret);

/* One row of the registry. `implemented` says a real body answers the call. */
typedef struct {
    const char *name;
    u8 subsystem;     /* mre_subsystem */
    u8 evidence;      /* mre_evidence  */
    u8 implemented;
    const char *note;
} mre_api_desc;

/* One import the guest asked for (name + trampoline). */
typedef struct {
    char name[MRE_NAME_MAX];
    u32 addr;
    u32 calls;
    u32 last_r0, last_r1, last_r2, last_r3;
} mre_import;

typedef struct {
    mre_import imports[MRE_MAX_IMPORTS];
    u16 count;
    u32 calls;
    u32 unanswered;       /* calls answered with a bare 0 and no evidence */
    mre_log_fn log;
    void *log_user;
} mre_api_state;

typedef struct {
    u32 base;
    u32 limit;
    u32 ptr;
    u32 allocations;
    u32 failures;
} mre_mem_state;

typedef struct {
    u16 *screen;          /* points into the backing block, NULL when empty */
    int clip_x0, clip_y0, clip_x1, clip_y1;
    u16 color;
    u32 pixels_written;
    u32 fills;
    u32 rects;
} mre_gfx_state;

typedef struct {
    u32 sysevt_cb;
    u32 keyboard_cb;
    u32 pen_cb;
    u32 registrations;
    u32 unknown_registrations;
} mre_event_state;

typedef struct {
    u32 interval_ms[MRE_MAX_TIMERS];
    u32 callback[MRE_MAX_TIMERS];
    u32 created;
    u32 refused;
} mre_timer_state;

typedef struct {
    char last_name[MRE_NAME_MAX];
    u32 loads;
    u32 misses;
    u32 pending_size_ptr;
} mre_res_state;

typedef struct {
    int keys[MRE_INPUT_QUEUE];
    u8 head;
    u8 tail;
    u32 pushed;
    u32 dropped;
} mre_input_state;

typedef struct {
    mcr_arm cpu;
    mcr_container container;
    const u8 *file;
    u32 file_size;

    u32 image_size;
    u32 ro_size, rw_size, zi_size;

    u8 *image;
    u8 *context;
    u8 *data;
    u8 *stack;
    u8 *heap;
    u8 *stubs;

    mre_api_state api;
    mre_mem_state mem;
    mre_gfx_state gfx;
    mre_event_state ev;
    mre_timer_state timer;
    mre_res_state res;
    mre_input_state in;

    u32 svc_unknown;
    u32 last_unknown_imm;
    u32 last_unknown_pc;
    u32 semihost_exit;
    u32 stop_pc;

    u8 ready;
    u8 stub_returns_invented;
    char stop_reason[64];
    u8 state;                 /* mre_state */
} mre_runtime;

/* Bytes the caller must provide for one loaded app (all guest regions).
 * Nothing is allocated by the runtime itself: no boot-time cost, and close
 * gives every byte back. */
u32 mre_runtime_backing_bytes(void);

/* Zeroes the runtime. No memory is claimed and no VXP is read. */
mcr_status mre_runtime_init(mre_runtime *rt);

/* Parses the container, inflates RO/RW, maps the guest regions in `backing`
 * and sets up SP/LR/context block. State becomes LOADED. */
mcr_status mre_runtime_open(mre_runtime *rt, const u8 *file, u32 size,
                            u8 *backing, u32 backing_bytes);

/* Runs up to max_insns. State becomes STOPPED or FAULT; reason says why. */
mcr_status mre_runtime_run(mre_runtime *rt, u32 max_insns);

/* Drops the image and every guest region reference. State becomes EMPTY. */
void mre_runtime_close(mre_runtime *rt);

mre_state mre_runtime_state(const mre_runtime *rt);
const char *mre_runtime_reason(const mre_runtime *rt);
const u16 *mre_runtime_screen(const mre_runtime *rt);
u32 mre_runtime_pixels_written(const mre_runtime *rt);
const mcr_container *mre_runtime_container(const mre_runtime *rt);
void mre_runtime_set_log(mre_runtime *rt, mre_log_fn fn, void *user);

/* The registry, row by row. Count first, then index 0 .. count-1. */
u16 mre_api_registry_count(void);
const mre_api_desc *mre_api_registry_at(u16 index);
const char *mre_subsystem_name(int id);
const char *mre_evidence_name(int id);

#endif /* MRE_RUNTIME_H */
