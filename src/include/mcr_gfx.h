/* MasstelOS - MCR GraphicsBridge.
 *
 * MRE apps draw on layers (verified: vm_graphic_create_layer returns a handle,
 * layers are flushed to the LCD with vm_graphic_flush_layer(handles, count)).
 * MCR keeps the same model but the pixels are allocated from the MCR arena and
 * flushed into the MasstelOS framebuffer (mos_fb), so the app never owns a
 * pointer the OS did not hand out.
 *
 * Optimisation that matters at 240x320 on a Cortex-A7:
 *   - a layer is allocated once and reused across flush cycles,
 *   - flush copies only the intersection of the layer and the screen,
 *   - a dirty rectangle is tracked so the panel hook can skip unchanged rows,
 *   - the pixel budget comes from the profile, so 48 MB mode cannot create a
 *     second full-screen layer by accident.
 */
#ifndef MCR_GFX_H
#define MCR_GFX_H

#include "mcr.h"
#include "mcr_mem.h"
#include "mos_fb.h"

#define MCR_GFX_NO_LAYER (-1)
#define MCR_GFX_NO_TRANS  (-1)   /* same value as VM_NO_TRANS_COLOR */

typedef struct {
    u8 used;
    u8 opaque;
    u8 visible;
    u8 reserved;
    int x, y, w, h;
    int trans;
    u16 *pixels;      /* w*h RGB565, owned by the arena */
    u32 pixel_count;
} mcr_layer;

typedef struct {
    mcr_mem *mem;
    const mcr_profile *profile;
    mos_fb *fb;
    mcr_layer layers[MCR_MAX_LAYERS];
    u32 pixels_used;
    /* Dirty rectangle, half-open in x/y. x0 >= x1 means "nothing dirty". */
    int dx0, dy0, dx1, dy1;
    u32 flush_calls;
    u32 pixels_flushed;
    u32 layers_created;
    u8 ready;
} mcr_gfx;

mcr_status mcr_gfx_init(mcr_gfx *g, mcr_mem *mem, const mcr_profile *prof, mos_fb *fb);
void mcr_gfx_shutdown(mcr_gfx *g);

/* Returns a handle >= 0, or a negative mcr_status-as-negative value:
 * -1 bad argument, -2 out of memory, -3 budget/layer limit. */
int mcr_gfx_create_layer(mcr_gfx *g, int x, int y, int w, int h, int trans);
mcr_status mcr_gfx_delete_layer(mcr_gfx *g, int handle);
const mcr_layer *mcr_gfx_layer(const mcr_gfx *g, int handle);
u16 *mcr_gfx_layer_pixels(mcr_gfx *g, int handle);

/* Fills a rectangle with one colour (the common case in MRE apps). */
mcr_status mcr_gfx_fill(mcr_gfx *g, int handle, int x, int y, int w, int h, u16 color);
mcr_status mcr_gfx_clear(mcr_gfx *g, int handle, u16 color);

/* Flattens the listed layers, in order, into the framebuffer and records the
 * dirty rectangle. Returns the number of bytes the caller should push, 0 when
 * nothing changed. */
mcr_status mcr_gfx_flush(mcr_gfx *g, const int *handles, int count);

/* Dirty rectangle query. Returns 1 and fills the rect when something changed
 * since the last clear; returns 0 when nothing is dirty. */
int mcr_gfx_take_dirty(mcr_gfx *g, int *x, int *y, int *w, int *h);

#endif /* MCR_GFX_H */
