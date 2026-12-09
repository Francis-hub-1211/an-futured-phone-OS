/* MasstelOS - capability registry.
 *
 * A capability is what an application asks about; a device is what the manager
 * tracks. The capability's state is the worst state of the devices it needs, so
 * "audio" cannot be READY when the amplifier has no driver.
 *
 * Rank, worst first (docs/HARDWARE_DETECTION_DESIGN.md §5.3):
 *   UNAVAILABLE < ERROR < INITIALIZATION_FAILED < DRIVER_MISSING
 *               < UNKNOWN < DETECTED < INITIALIZING/AVAILABLE
 *
 * DRIVER_MISSING outranks UNKNOWN on purpose: "this phone has a screen but the
 * driver is missing" is more useful than "not checked yet", and it is the truth
 * on the TA-1272 today.
 */
#ifndef MOS_CAP_H
#define MOS_CAP_H

#include "mos_hw.h"
#include "mos_types.h"

enum {
    MOS_CAP_DISPLAY = 0,
    MOS_CAP_BACKLIGHT,
    MOS_CAP_KEYPAD,
    MOS_CAP_UART,
    MOS_CAP_RTC,
    MOS_CAP_BATTERY,
    MOS_CAP_AUDIO,
    MOS_CAP_STORAGE_INTERNAL,
    MOS_CAP_STORAGE_EXTERNAL,
    MOS_CAP_BLUETOOTH,
    MOS_CAP_TIMER,
    MOS_CAP_RNG,
    MOS_CAP_COUNT
};

/* MOS_HW_UNKNOWN for an out-of-range capability. */
int mos_cap_get(int cap);
int mos_cap_is_available(int cap);
/* Reason of the device that holds the capability's state down. */
int mos_cap_why(int cap);
/* "DISPLAY", "BLUETOOTH", ...; "" for an out-of-range capability. */
const char *mos_cap_label(int cap);
/* Per-state text for the UI - five different strings, never one "N/A". */
const char *mos_cap_text(int cap);

#endif /* MOS_CAP_H */
