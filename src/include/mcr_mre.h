/* MasstelOS - MCR MRE host: load a packed VXP and run it on mcr_arm.
 *
 * This is the piece that turns the interpreter into something that can open the
 * real game file: it unpacks the container we already parse, lays the guest
 * memory out exactly as the working host harness does (r9 = data base, the
 * 5-word context block, an idle address in LR), and answers the vm_* calls the
 * app makes.
 *
 * What is real here: the container, the memory layout, the SVC bridge, the
 * bump allocator, the framebuffer drawing and the resource lookup.
 * What is not: the return values of APIs with no verified signature are
 * diagnostic placeholders, and the caller is told so (stub_returns_invented).
 */
#ifndef MCR_MRE_H
#define MCR_MRE_H

#include "mcr.h"
#include "mcr_arm.h"
#include "mcr_container.h"

#define MCR_MRE_SCREEN_W 240
#define MCR_MRE_SCREEN_H 320
#define MCR_MRE_MAX_IMPORTS 96
#define MCR_MRE_NAME_MAX 48

#define MCR_MRE_IMAGE_BASE  0x00100000u
#define MCR_MRE_CONTEXT_PAGE 0x01FFF000u
#define MCR_MRE_DATA_BASE   0x02000000u
#define MCR_MRE_STACK_BASE  0x02100000u
#define MCR_MRE_HEAP_BASE   0x04000000u
#define MCR_MRE_STUB_PAGE   0x00200000u
#define MCR_MRE_IDLE_ADDR   0x002F0000u

#define MCR_MRE_IMAGE_MAX  (512u * 1024u)
#define MCR_MRE_CONTEXT_SZ 0x1000u
#define MCR_MRE_DATA_SZ    0x10000u
#define MCR_MRE_STACK_SZ   0x10000u
#define MCR_MRE_HEAP_SZ    (1024u * 1024u)
#define MCR_MRE_STUB_SZ    0x4000u

typedef struct {
    char name[MCR_MRE_NAME_MAX];
    u32 addr;             /* trampoline address handed to the app */
    u32 calls;
    u32 last_r0, last_r1, last_r2, last_r3;
} mcr_mre_import;

typedef struct {
    mcr_arm cpu;
    mcr_container container;
    const u8 *file;
    u32 file_size;

    u32 image_size;
    u32 ro_size, rw_size, zi_size;
    u32 heap_ptr;
    u32 heap_failures;

    u32 pending_size_ptr;  /* vm_load_resource wrote the size here */

    u16 screen[MCR_MRE_SCREEN_W * MCR_MRE_SCREEN_H];
    int clip_x0, clip_y0, clip_x1, clip_y1;
    u16 color;
    u32 pixels_written;

    mcr_mre_import imports[MCR_MRE_MAX_IMPORTS];
    u16 import_count;

    u32 api_calls;
    u32 svc_unknown;
    u32 last_unknown_imm;
    u32 last_unknown_pc;
    u32 semihost_exit;
    u32 timers_created;
    u32 callbacks_registered;

    u8 *image;      /* caller memory */
    u8 *context;
    u8 *data;
    u8 *stack;
    u8 *heap;
    u8 *stubs;

    u8 ready;
    u8 running;
    u8 stub_returns_invented;
    char stop_reason[64];
} mcr_mre;

/* Backing must hold every region; mcr_mre_backing_bytes() says how much. */
u32 mcr_mre_backing_bytes(void);

/* Unpacks the container and sets the guest up. Returns a status; on success the
 * app is ready to run but no instruction has executed. */
mcr_status mcr_mre_load(mcr_mre *m, const u8 *file, u32 size, u8 *backing, u32 backing_bytes);

/* Runs up to max_insns. Returns the interpreter status; m->stop_reason says why. */
mcr_status mcr_mre_run(mcr_mre *m, u32 max_insns);

/* The framebuffer the app drew into, RGB565, top-down. */
const u16 *mcr_mre_screen(const mcr_mre *m);
u32 mcr_mre_pixels_written(const mcr_mre *m);
const char *mcr_mre_stop_reason(const mcr_mre *m);
const mcr_container *mcr_mre_container(const mcr_mre *m);

#endif /* MCR_MRE_H */
