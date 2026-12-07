/* MasstelOS - C bridge exposed to Java as class "mos/native".
 *
 * Java games call these through invokestatic. Keeping the surface tiny and
 * integer-only is deliberate: every one of these can be implemented in a few
 * hundred bytes of ARM and cannot stall the panel for long.
 *
 *   mos/native.clear(I)V            fill framebuffer with an RGB565 colour
 *   mos/native.fillRect(IIIII)V     colour, x, y, w, h
 *   mos/native.frame(IIIII)V        1px rectangle outline
 *   mos/native.text(II)V            x, y then a packed ASCII string in an int?
 *                                   -> not supported; use drawGlyph below
 *   mos/native.print(I)V            decimal to the log channel
 *   mos/native.ticks()I             milliseconds since boot
 *   mos/native.key()I               next key code, MOS_KEY_NONE when empty
 *   mos/native.rand()I              deterministic xorshift
 *   mos/native.present()V           push the framebuffer to the panel
 *   mos/native.exit()V              leave the game loop
 */
#ifndef MOS_NATIVES_H
#define MOS_NATIVES_H

#include "mos_fb.h"
#include "mos_vm.h"

/* The framebuffer natives draw into this. NULL disables drawing (headless). */
void mos_natives_set_fb(mos_fb *fb);

/* Set by mos/native.exit so the launcher can return to the menu. */
void mos_natives_reset(void);
int mos_natives_exit_requested(void);

/* The table to hand to mos_vm_set_natives(). */
const mos_native *mos_natives_table(int *out_count);

#endif /* MOS_NATIVES_H */
