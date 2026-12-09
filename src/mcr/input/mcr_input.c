/* MasstelOS - MCR KeypadBridge implementation. */
#include "mcr_input.h"

mcr_status mcr_input_init(mcr_input *in)
{
    if (in == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    in->handler = MOS_NULL;
    in->delivered = 0;
    in->dropped = 0;
    in->ready = 1;
    return MCR_OK;
}

void mcr_input_shutdown(mcr_input *in)
{
    if (in == MOS_NULL) {
        return;
    }
    in->handler = MOS_NULL;
    in->ready = 0;
}

mcr_status mcr_input_set_handler(mcr_input *in, mcr_key_handler handler)
{
    if (in == MOS_NULL || !in->ready) {
        return MCR_ERR_ARG;
    }
    in->handler = handler;
    return MCR_OK;
}

int mcr_input_map_key(int mos_key)
{
    switch (mos_key) {
    case MOS_KEY_UP:         return MCR_KEY_UP;
    case MOS_KEY_DOWN:       return MCR_KEY_DOWN;
    case MOS_KEY_LEFT:       return MCR_KEY_LEFT;
    case MOS_KEY_RIGHT:      return MCR_KEY_RIGHT;
    case MOS_KEY_OK:         return MCR_KEY_OK;
    case MOS_KEY_SOFT_LEFT:  return MCR_KEY_LEFT_SOFTKEY;
    case MOS_KEY_SOFT_RIGHT: return MCR_KEY_RIGHT_SOFTKEY;
    case MOS_KEY_BACK:       return MCR_KEY_BACK;
    case MOS_KEY_0:          return MCR_KEY_NUM0;
    case MOS_KEY_1:          return MCR_KEY_NUM0 + 1;
    case MOS_KEY_2:          return MCR_KEY_NUM0 + 2;
    case MOS_KEY_3:          return MCR_KEY_NUM0 + 3;
    case MOS_KEY_4:          return MCR_KEY_NUM0 + 4;
    case MOS_KEY_5:          return MCR_KEY_NUM0 + 5;
    case MOS_KEY_6:          return MCR_KEY_NUM0 + 6;
    case MOS_KEY_7:          return MCR_KEY_NUM0 + 7;
    case MOS_KEY_8:          return MCR_KEY_NUM0 + 8;
    case MOS_KEY_9:          return MCR_KEY_NUM9;
    case MOS_KEY_STAR:       return MCR_KEY_STAR;
    case MOS_KEY_HASH:       return MCR_KEY_POUND;
    default:                 return 0;
    }
}

mcr_status mcr_input_post(mcr_input *in, int mos_key, int down)
{
    int code;

    if (in == MOS_NULL || !in->ready) {
        return MCR_ERR_ARG;
    }
    if (in->handler == MOS_NULL) {
        in->dropped++;
        return MCR_ERR_STATE;
    }
    code = mcr_input_map_key(mos_key);
    if (code == 0) {
        in->dropped++;
        return MCR_ERR_UNSUPPORTED;
    }
    /* The handler belongs to the app: it must not call back into MCR while we
     * are inside it, which is why the count is bumped before the call. */
    in->delivered++;
    in->handler(down ? MCR_KEY_EVENT_DOWN : MCR_KEY_EVENT_UP, code);
    return MCR_OK;
}

int mcr_input_poll(mcr_input *in, const mos_platform *plat)
{
    int delivered = 0;
    int guard = 0;

    if (in == MOS_NULL || plat == MOS_NULL || plat->key_poll == MOS_NULL) {
        return -MCR_ERR_ARG;
    }
    /* Bounded drain: a broken hook that never returns MOS_KEY_NONE must not
     * spin the main loop forever. */
    while (guard < 32) {
        int key = plat->key_poll();
        if (key == MOS_KEY_NONE) {
            break;
        }
        guard++;
        if (mcr_input_post(in, key, 1) == MCR_OK) {
            delivered++;
            mcr_input_post(in, key, 0);
            delivered++;
        }
    }
    return delivered;
}
