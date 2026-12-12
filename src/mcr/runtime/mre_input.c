/* MasstelOS - MRE input bridge.
 *
 * The runtime records key presses in a small ring so a future event pump can
 * hand them to the guest. It does NOT call the guest keyboard callback: MRE
 * passes a key-event structure whose layout is not verified, and a wrong
 * pointer would corrupt the app. mre_input_push() therefore only queues.
 *
 * The key codes are the MasstelOS ones (mos_keypad.h); the mapping to MRE key
 * codes is deliberately absent until a header states it.
 */
#include "mre_internal.h"

void mre_input_reset(mre_runtime *rt)
{
    u32 i;

    if (rt == MOS_NULL) {
        return;
    }
    for (i = 0; i < MRE_INPUT_QUEUE; i++) {
        rt->in.keys[i] = 0;
    }
    rt->in.head = 0;
    rt->in.tail = 0;
    rt->in.pushed = 0;
    rt->in.dropped = 0;
}

void mre_input_push(mre_runtime *rt, int key)
{
    u8 next;

    if (rt == MOS_NULL) {
        return;
    }
    next = (u8)((rt->in.tail + 1u) % MRE_INPUT_QUEUE);
    if (next == rt->in.head) {
        rt->in.dropped++;
        return;
    }
    rt->in.keys[rt->in.tail] = key;
    rt->in.tail = next;
    rt->in.pushed++;
}

u32 mre_input_pending(const mre_runtime *rt)
{
    if (rt == MOS_NULL) {
        return 0;
    }
    return (u32)((rt->in.tail + MRE_INPUT_QUEUE - rt->in.head) % MRE_INPUT_QUEUE);
}

int mre_input_pop(mre_runtime *rt)
{
    int key;

    if (rt == MOS_NULL || rt->in.head == rt->in.tail) {
        return 0;
    }
    key = rt->in.keys[rt->in.head];
    rt->in.head = (u8)((rt->in.head + 1u) % MRE_INPUT_QUEUE);
    return key;
}
