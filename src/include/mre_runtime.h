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
#define MRE_MAX_IMPORTS 256
#define MRE_NAME_MAX 48
#define MRE_MAX_TIMERS 32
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
/* The RGB565 screen is mapped into guest memory so the guest can draw through
 * vm_graphic_get_layer_buffer(0) / vm_graphic_blt, as it does on the phone. */
#define MRE_FB_BASE       0x03000000u
/* vmgraph.h MAX_LAYER is 16; the games seen use 1 to 3. */
#define MRE_MAX_LAYERS    16
/* vmgraph.h: VM_CANVAS_DATA_OFFSET 32 = signature + frame_prop, pixels after. */
#define MRE_CANVAS_HDR    32u
#define MRE_CANVAS_PROP   8u
#define MRE_NO_TRANS      (-1)

#define MRE_IMAGE_MAX     (512u * 1024u)
#define MRE_CONTEXT_SZ    0x1000u
#define MRE_DATA_SZ       0x10000u
#define MRE_STACK_SZ      0x10000u
/* The VXP tag 0x0F asks for 800 KB in the games measured; Assassin's Creed
 * asks vm_malloc for 2 MiB at once. 4 MiB covers both with room for canvases. */
#define MRE_HEAP_SZ       (4u * 1024u * 1024u)
/* The heap is whatever the host's backing block has left after the other
 * regions (mre_loader.c); these bound it. */
#define MRE_HEAP_MIN      (512u * 1024u)
#define MRE_HEAP_LIMIT    (32u * 1024u * 1024u)
#define MRE_STUB_SZ       0x4000u
/* Loads below this address read 0 instead of stopping the app (stores still
 * stop). Gmobi's GUI reads [NULL + 0xc] after a key-up and checks the result
 * for 0; fpmre runs these games natively on SC6531, where such a read does not
 * trap. What a real MRE phone returns there is UNKNOWN (0 or ROM bytes); 0 is
 * the value the game's own check expects. Counted in cpu.null_reads. */
#define MRE_NULL_PAGE     0x1000u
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
    const void *row;      /* registry row, looked up once when resolved */
} mre_import;

typedef struct {
    mre_import imports[MRE_MAX_IMPORTS];
    u16 count;
    u32 calls;
    u32 unanswered;       /* calls answered with a bare 0 and no evidence */
    mre_log_fn log;
    void *log_user;
} mre_api_state;

/* Guest heap blocks, kept host-side so the guest cannot corrupt them.
 * Blocks tile the heap in address order; free neighbours are merged.
 * 8 bytes each: sizes are multiples of 8, so bit 0 of size_used is the
 * "in use" flag. The most seen in 12 games is 652 blocks. */
#define MRE_MEM_BLOCKS 2048
typedef struct {
    u32 addr;
    u32 size_used;
} mre_mem_block;
typedef struct {
    u32 base;
    u32 limit;
    u32 ptr;              /* highest address handed out so far (statistics) */
    u32 allocations;
    u32 failures;
    u32 in_use;           /* bytes currently allocated */
    u32 peak;
    u32 count;
    mre_mem_block blocks[MRE_MEM_BLOCKS];
} mre_mem_state;

/* A canvas lives in guest memory as the SDK lays it out: the handle IS its
 * guest address (vmgraph.h: frame_buffer = hcanvas + signature + frame_prop),
 * frame_prop at +8, RGB565 pixels at +MRE_CANVAS_HDR. Everything the runtime
 * needs (size, transparent colour) is in that header, so there is no canvas
 * table and no canvas limit: an mre_canvas is only a view read from it. */
typedef struct {
    u32 base;             /* handle = guest address of the canvas header   */
    u32 w, h;
    s32 trans;            /* transparent RGB565 colour, or MRE_NO_TRANS    */
} mre_canvas;

/* A layer: an RGB565 buffer in guest memory placed at (x, y) on the screen.
 * vm_graphic_flush_layer composites layers onto the display. */
typedef struct {
    u32 buf;
    s32 x, y, w, h;
    s32 trans;
    u8 used;
    u8 owns_canvas;       /* created with VM_CREATE_CANVAS                 */
    u32 canvas;
} mre_layer;

typedef struct {
    u16 *screen;          /* points into the backing block, NULL when empty */
    int clip_x0, clip_y0, clip_x1, clip_y1;
    u16 color;
    u32 pixels_written;
    u32 fills;
    u32 rects;
    u32 images;          /* images decoded and blitted                     */
    u32 images_refused;  /* images this decoder cannot read (named error)  */
    u32 last_image_w;
    u32 last_image_h;
    u32 last_image_ctype;
    u32 last_image_depth;
    u32 last_image_drawn;   /* pixels that reached the screen */
    u32 texts;              /* text runs drawn */
    u32 font_id;            /* last font id the guest asked for */
    u32 blts;               /* vm_graphic_blt calls that copied pixels */
    u32 canvas_count;       /* live canvases (statistics) */
    u32 next_canvas_handle;
    mre_canvas view;        /* last canvas looked up (see mre_canvas) */
    mre_layer layer[MRE_MAX_LAYERS];
    s32 active_layer;
    u32 flushes;            /* vm_graphic_flush_layer calls that reached the display */
    u32 alpha_layer;        /* handle given to set_alpha_blending_layer, +1 */
    u32 key_color;          /* colour that marks transparent pixels in decoded images */
} mre_gfx_state;

/* RAM file system for vm_file_* (mre_fs.c). Nothing touches the host disk. */
#define MRE_FS_FILES      48
#define MRE_FS_HANDLES    16
#define MRE_FS_NAME       96
typedef struct {
    char name[MRE_FS_NAME];     /* lower-case ASCII path, '\\' separators */
    u32 data;                   /* guest heap address of the bytes         */
    u32 size;
    u32 cap;
    u8 used;
    u8 is_dir;
    u8 attr;
} mre_fs_file;
typedef struct {
    s32 file;                   /* index into files, -1 when free          */
    u32 pos;
    u8 mode;
} mre_fs_handle;
typedef struct {
    mre_fs_file files[MRE_FS_FILES];
    mre_fs_handle handles[MRE_FS_HANDLES];
    s32 find_next;              /* vm_find_first/next cursor               */
    char find_pattern[MRE_FS_NAME];
    u32 opens;
    u32 failures;
} mre_fs_state;

/* Sound of the app (mre_sound.c): one MIDI file and one recording. */
typedef struct {
    u32 provider;               /* vm_reg_res_provider: (resid, *len) -> bytes */
    u32 len_slot;               /* guest word for its second argument */
    u32 last_id;
    u32 midi_id;                /* the app's handle, 0 = none */
    int midi_os;                /* the OS player's handle, 0 = silent */
    u32 midi_cb;                /* (handle, event) at the end */
    u8 midi_as_clip;            /* started by vm_audio_play_*: clip_cb instead */
    u8 res_wanted;              /* vm_midi_play: ask the provider next tick */
    u8 volume;                  /* vm_set_volume, 0..6 */
    u32 res_id, res_repeat;
    int clip_os;                /* mos_clip handle */
    u32 clip_cb;                /* (result) at the end */
    u32 clip_addr, clip_size;   /* playing out of guest memory */
    char clip_file[MRE_FS_NAME];        /* or out of this file */
    u32 later_cb, later_result; /* answer to vm_audio_stop / pause / resume */
} mre_sound_state;

typedef struct {
    u32 sysevt_cb;
    u32 keyboard_cb;
    u32 pen_cb;
    u32 registrations;
    u32 unknown_registrations;
    u32 delivered;        /* callbacks entered (sysevt + key + pen)      */
    u32 faults;           /* callback addresses the interpreter refused  */
} mre_event_state;

typedef struct {
    u32 interval_ms[MRE_MAX_TIMERS];
    u32 callback[MRE_MAX_TIMERS];
    u32 due_ms[MRE_MAX_TIMERS];
    u32 created;
    u32 refused;
    u32 fired;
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
    u32 image_window;      /* bytes mapped at MRE_IMAGE_BASE for this app */
    u32 heap_size;         /* bytes mapped at MRE_HEAP_BASE for this app  */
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
    mre_sound_state snd;

    u32 img_scratch;       /* guest heap block reused by the PNG decoder */
    u32 img_scratch_bytes;
    u32 img_scratch2;      /* second block: gathered IDAT / GIF code stream */
    u32 img_scratch2_bytes;

    mre_fs_state fs;
    /* Wall clock the host gives (mre_runtime_set_time); vm_get_time adds the
     * seconds the app has been running. */
    u8 clock_valid;
    s32 clock_year, clock_mon, clock_day, clock_hour, clock_min, clock_sec;
    u8 exit_requested;     /* the app called vm_exit_app */
    u32 stat_block;        /* vm_get_malloc_stat answer, one block */
    u32 imei_str;          /* vm_get_imei / imsi answers, one block each */
    u32 lang2_str;         /* vm_get_gmobi_language answer ("en") */
    u32 ucs2_ring;         /* vm_ucs2_string: two 256-byte result slots */
    u32 ucs2_next;
    u32 imsi_str;

    u32 svc_unknown;
    u32 last_unknown_imm;
    u32 last_unknown_pc;
    u32 semihost_exit;
    u32 stop_pc;
    u32 now_ms;            /* last clock the host passed to mre_runtime_tick */
    u32 lang;              /* vm_mul_lang_set_lang; VM_LANG_ENG (1) at open */

    u8 ready;
    u8 stub_returns_invented;
    char stop_reason[64];
    u8 state;                 /* mre_state */
} mre_runtime;

/* Bytes a host should give for one app: room for the largest image window
 * and a 4 MiB heap. Less also works (the heap shrinks; mre_runtime_open says
 * when it is too little for a given app); more becomes heap. Nothing is
 * allocated by the runtime itself, and close gives every byte back. */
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

/* Event delivery. The host loop drives these after the app parks.
 * The numbers are read from the app's own switch tables (mre_event.c), and
 * docs/mcr/MRE_API_MATRIX.md labels them INFERRED. */
/* vmsys.h VM_MSG_*: PAINT 1, ACTIVE 2, INACTIVE 3, CREATE 4, QUIT 5, HIDE 6.
 * The phone sends CREATE, ACTIVE, PAINT when an app starts. Tank City's own
 * switch reads 2 as start, which is ACTIVE. */
#define MRE_SYSEVT_PAINT      1u
#define MRE_SYSEVT_ACTIVE     2u
#define MRE_SYSEVT_INACTIVE   3u
#define MRE_SYSEVT_CREATE     4u
#define MRE_SYSEVT_QUIT       5u
#define MRE_SYSEVT_HIDE       6u
#define MRE_SYSEVT_APP_START  2u
#define MRE_SYSEVT_APP_PAUSE  3u
#define MRE_SYSEVT_APP_RESUME 4u
#define MRE_SYSEVT_APP_EXIT   6u
/* vmio.h: VM_KEY_EVENT_UP=1, DOWN=2, LONG_PRESS=3, REPEAT=4. */
#define MRE_KEY_UP            1u
#define MRE_KEY_DOWN          2u
#define MRE_KEY_LONG_PRESS    3u
#define MRE_KEY_REPEAT        4u
/* vmio.h key codes: UP -1, DOWN -2, LEFT -3, RIGHT -4, OK -5,
 * LEFT_SOFTKEY -6, RIGHT_SOFTKEY -7, CLEAR -8, BACK -9, digits ASCII spelling,
 * POUND 35, STAR 42. */
#define MRE_PEN_DOWN          1u
#define MRE_PEN_MOVE          2u

mcr_status mre_runtime_deliver(mre_runtime *rt, u32 event, u32 param, u32 budget);
mcr_status mre_runtime_key(mre_runtime *rt, u32 action, int key, u32 budget);
mcr_status mre_runtime_pen(mre_runtime *rt, u32 action, int x, int y, u32 budget);
mcr_status mre_runtime_tick(mre_runtime *rt, u32 now_ms, u32 budget);
/* Sends CREATE, PAINT and ACTIVE when an app starts (order: mre_runtime.c).
 * An app that registered no system callback is not an error. */
mcr_status mre_runtime_start(mre_runtime *rt, u32 budget);
/* Wall clock for vm_get_time (local time). */
void mre_runtime_set_time(mre_runtime *rt, int year, int mon, int day, int hour,
                          int min, int sec);
/* 1 once the app asked to exit (vm_exit_app). */
int mre_runtime_exit_requested(const mre_runtime *rt);
int mre_key_from_mos(int key);

/* The registry, row by row. Count first, then index 0 .. count-1. */
u16 mre_api_registry_count(void);
const mre_api_desc *mre_api_registry_at(u16 index);
const char *mre_subsystem_name(int id);
const char *mre_evidence_name(int id);

#endif /* MRE_RUNTIME_H */
