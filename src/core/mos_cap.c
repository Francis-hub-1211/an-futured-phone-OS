/* MasstelOS - capability registry: the 12 things an application may ask about.
 *
 * A capability has no storage of its own. It is computed from the device
 * records, so there is exactly one source of truth and no way for the two to
 * disagree (docs/HARDWARE_DETECTION_DESIGN.md §4.4).
 */
#include "mos_cap.h"

/* Which devices each capability needs. Bit n = MOS_DEV_* with id n. A u16 is
 * enough for the 13 ids and keeps the table at 24 bytes in .rodata. */
static const u16 k_cap_devs[MOS_CAP_COUNT] = {
    1u << MOS_DEV_LCD,       /* MOS_CAP_DISPLAY          */
    1u << MOS_DEV_BACKLIGHT, /* MOS_CAP_BACKLIGHT        */
    1u << MOS_DEV_KEYPAD,    /* MOS_CAP_KEYPAD           */
    1u << MOS_DEV_UART,      /* MOS_CAP_UART             */
    1u << MOS_DEV_RTC,       /* MOS_CAP_RTC              */
    1u << MOS_DEV_BATTERY,   /* MOS_CAP_BATTERY          */
    1u << MOS_DEV_AUDIO,     /* MOS_CAP_AUDIO            */
    1u << MOS_DEV_NAND,      /* MOS_CAP_STORAGE_INTERNAL */
    1u << MOS_DEV_SDCARD,    /* MOS_CAP_STORAGE_EXTERNAL */
    1u << MOS_DEV_BT,        /* MOS_CAP_BLUETOOTH        */
    1u << MOS_DEV_TIMER,     /* MOS_CAP_TIMER            */
    1u << MOS_DEV_RNG,       /* MOS_CAP_RNG              */
};

static const char *const k_cap_labels[MOS_CAP_COUNT] = {
    "DISPLAY",   "BACKLIGHT", "KEYPAD",      "UART",       "RTC",  "BATTERY",
    "AUDIO",     "STORAGE",   "MEMORY CARD", "BLUETOOTH",  "TIMER", "RNG",
};

/* Device index that owns the capability's current state, or -1 when none of
 * its devices is registered. */
static int worst_device(int cap)
{
    const u16 mask = k_cap_devs[cap];
    int worst_idx = -1;
    int worst_rank = 0;

    for (int d = 0; d < MOS_DEV_COUNT; d++) {
        if ((mask & (u16)(1u << d)) == 0u) {
            continue;
        }
        if (mos_hw_describe(d) == MOS_NULL) {
            continue; /* not registered: cannot hold the capability down */
        }
        const int rank = mos_hw_state_rank(mos_hw_get_status(d));
        if (worst_idx < 0 || rank < worst_rank) {
            worst_idx = d;
            worst_rank = rank;
        }
    }
    return worst_idx;
}

int mos_cap_get(int cap)
{
    if (cap < 0 || cap >= MOS_CAP_COUNT) {
        return MOS_HW_UNKNOWN;
    }
    const int dev = worst_device(cap);
    return dev < 0 ? (int)MOS_HW_UNKNOWN : mos_hw_get_status(dev);
}

int mos_cap_is_available(int cap)
{
    return mos_cap_get(cap) == MOS_HW_AVAILABLE;
}

int mos_cap_why(int cap)
{
    if (cap < 0 || cap >= MOS_CAP_COUNT) {
        return MOS_HW_WHY_NO_BOARD_DATA;
    }
    const int dev = worst_device(cap);
    return dev < 0 ? (int)MOS_HW_WHY_NO_BOARD_DATA : mos_hw_get_reason(dev);
}

const char *mos_cap_label(int cap)
{
    if (cap < 0 || cap >= MOS_CAP_COUNT) {
        return "";
    }
    return k_cap_labels[cap];
}

const char *mos_cap_text(int cap)
{
    if (cap < 0 || cap >= MOS_CAP_COUNT) {
        return "";
    }
    return mos_hw_state_short(mos_cap_get(cap));
}
