/* MasstelOS - MCR KeypadBridge.
 *
 * MRE gives apps exactly one keyboard callback:
 *     typedef void (*vm_key_handler_t)(VMINT event, VMINT keycode);
 *     void vm_reg_keyboard_callback(vm_key_handler_t handler);
 * Both facts and every constant below come from vmio.h in the MRE SDK tree
 * (gtrxAC/mre-makefile, sdk/include/vmio.h), not from memory.
 *
 * MCR maps the 20 keys MasstelOS knows (mos_platform.h) onto those codes. A key
 * MasstelOS has and MRE has no code for stays unmapped and is dropped, so a
 * mapping can never silently mean something else.
 *
 * Implemented today: DOWN and UP. LONG_PRESS and REPEAT are declared in the
 * header because MRE uses them, but MCR does not emit them yet - a timer-based
 * repeat needs a measured debounce, and guessing one would make every app feel
 * wrong on real hardware.
 */
#ifndef MCR_INPUT_H
#define MCR_INPUT_H

#include "mcr.h"
#include "mos_platform.h"

/* Key event codes (vmio.h). */
#define MCR_KEY_EVENT_UP          1
#define MCR_KEY_EVENT_DOWN        2
#define MCR_KEY_EVENT_LONG_PRESS  3
#define MCR_KEY_EVENT_REPEAT      4

/* Key codes (vmio.h). */
#define MCR_KEY_UP               (-1)
#define MCR_KEY_DOWN             (-2)
#define MCR_KEY_LEFT             (-3)
#define MCR_KEY_RIGHT            (-4)
#define MCR_KEY_OK               (-5)
#define MCR_KEY_LEFT_SOFTKEY     (-6)
#define MCR_KEY_RIGHT_SOFTKEY    (-7)
#define MCR_KEY_CLEAR            (-8)
#define MCR_KEY_BACK             (-9)
#define MCR_KEY_NUM0              48
#define MCR_KEY_NUM9              57
#define MCR_KEY_POUND             35
#define MCR_KEY_STAR              42

typedef void (*mcr_key_handler)(int event, int keycode);

typedef struct {
    mcr_key_handler handler;
    u32 delivered;
    u32 dropped;      /* unmapped key or no handler */
    u8 ready;
} mcr_input;

mcr_status mcr_input_init(mcr_input *in);
void mcr_input_shutdown(mcr_input *in);

/* Only one handler at a time, like the MRE API it mirrors. */
mcr_status mcr_input_set_handler(mcr_input *in, mcr_key_handler handler);

/* Maps a MasstelOS key to the MRE code, or 0 when there is no equivalent. */
int mcr_input_map_key(int mos_key);

/* Delivers one key transition now. down != 0 -> VM_KEY_EVENT_DOWN. */
mcr_status mcr_input_post(mcr_input *in, int mos_key, int down);

/* Drains mos_plat->key_poll until it reports MOS_KEY_NONE. Each key seen is
 * delivered as DOWN then UP, because the platform hook reports presses, not
 * transitions. Returns events delivered, or a negative mcr_status. */
int mcr_input_poll(mcr_input *in, const mos_platform *plat);

#endif /* MCR_INPUT_H */
