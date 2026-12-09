/* MasstelOS - hardware detection & capability manager (HDCM).
 *
 * One small, static registry answers the only question the UI and the JVM are
 * allowed to ask: "is this piece of hardware usable, and if not, why not?".
 *
 * It sits ABOVE mos_platform, never beside it: this file holds no register
 * address, no bus transaction and no peripheral operation. A driver does the
 * hardware work and calls mos_hw_set_status() to record the result; everything
 * else reads the record. See docs/HARDWARE_DETECTION_DESIGN.md.
 *
 * The states are deliberately not a boolean. "This phone has no camera" and
 * "this build has no camera driver" are different answers and the user must be
 * able to read the difference:
 *
 *   UNKNOWN    no evidence at all - the default, and the honest answer while
 *              the UMS9117 peripherals are still un-reversed
 *   DETECTED   hardware present and a driver is bound, but its init has not run
 *   INITIALIZING transient, only ever visible inside mos_hw_start()
 *   AVAILABLE  init ran, self-test passed: the only state that may be offered
 *              to the user
 *   DRIVER_MISSING  hardware present (positive evidence), no driver in this build
 *   INITIALIZATION_FAILED driver bound, init returned a specific error
 *   ERROR      was AVAILABLE, then failed at run time (bus error, card pulled)
 *   UNAVAILABLE     hardware is not on this board (negative evidence)
 */
#ifndef MOS_HW_H
#define MOS_HW_H

#include "mos_platform.h"
#include "mos_types.h"

enum {
    MOS_HW_UNKNOWN = 0,
    MOS_HW_DETECTED,
    MOS_HW_INITIALIZING,
    MOS_HW_AVAILABLE,
    MOS_HW_DRIVER_MISSING,
    MOS_HW_INITIALIZATION_FAILED,
    MOS_HW_ERROR,
    MOS_HW_UNAVAILABLE,
    MOS_HW_STATE_COUNT
};

/* Why a device is in its state. Separate from the state so the UI can say
 * something specific instead of one generic "N/A". */
enum {
    MOS_HW_WHY_NONE = 0,
    MOS_HW_WHY_NO_BOARD_DATA,   /* board table has no entry for it          */
    MOS_HW_WHY_NOT_ON_BOARD,    /* board table says this board has no such HW */
    MOS_HW_WHY_NO_DRIVER,       /* hardware present, driver not in this build */
    MOS_HW_WHY_NO_FIRMWARE,     /* controller present, firmware missing       */
    MOS_HW_WHY_NO_CHANNEL,      /* the bus/clock/channel it needs is missing  */
    MOS_HW_WHY_PROBE_TIMEOUT,
    MOS_HW_WHY_BUS_ERROR,
    MOS_HW_WHY_SELF_TEST_FAILED,
    MOS_HW_WHY_REMOVED,         /* card pulled, device unplugged             */
    MOS_HW_WHY_COUNT
};

/* How sure the board table is that the hardware exists. UNKNOWN is the only
 * safe default: a model number is not evidence about a peripheral. */
enum {
    MOS_HW_EV_UNKNOWN = 0,
    MOS_HW_EV_PRESENT,  /* positive evidence: dump, datasheet, measurement */
    MOS_HW_EV_ABSENT    /* negative evidence: board does not have it      */
};

/* Init order. Learned from Zephyr init levels / NuttX board hooks: without an
 * explicit order, a driver that needs the bus runs before the bus driver and
 * the only symptom is a black screen and an empty log. */
enum {
    MOS_HW_LEVEL_CORE = 0, /* no dependencies: timer, rng                  */
    MOS_HW_LEVEL_BUS,      /* needs core: lcd, keypad, nand, uart, rtc ... */
    MOS_HW_LEVEL_SERVICE,  /* needs other devices: audio, bluetooth        */
    MOS_HW_LEVELS
};

/* Devices known to this OS. Not every one exists on every board. */
enum {
    MOS_DEV_LCD = 0,
    MOS_DEV_BACKLIGHT,
    MOS_DEV_KEYPAD,
    MOS_DEV_UART,
    MOS_DEV_RTC,
    MOS_DEV_BATTERY,
    MOS_DEV_AUDIO,
    MOS_DEV_NAND,
    MOS_DEV_SDCARD,
    MOS_DEV_BT,
    MOS_DEV_TIMER,
    MOS_DEV_RNG,
    MOS_DEV_CAMERA,
    MOS_DEV_COUNT
};

#define MOS_HW_MAX_DEV 16
#define MOS_HW_MAX_OBS 4

/* Static description, lives in .rodata (board table or a test). */
typedef struct {
    u8 id;       /* MOS_DEV_*                                       */
    u8 level;    /* MOS_HW_LEVEL_*                                  */
    u8 evidence; /* MOS_HW_EV_*                                     */
    u8 driver;   /* 1 = this build has a driver for it              */
    const char *name;
    /* Optional. Called once by mos_hw_start() for a device that is present and
     * has a driver. Returns 0 on success, or a positive MOS_HW_WHY_* value to
     * report a specific failure. MOS_NULL means "bound but not started", which
     * leaves the device DETECTED. This is the only function pointer the manager
     * holds: it starts a driver, it never touches hardware itself. */
    int (*init)(void);
} mos_hw_desc;

/* Board table: points at a const array, owns nothing. */
typedef struct {
    const char *name;
    const mos_hw_desc *devices;
    int count;
} mos_board;

/* Runtime record, 4 bytes per device. */
typedef struct {
    u8 state;    /* MOS_HW_*        */
    u8 why;      /* MOS_HW_WHY_*    */
    u8 evidence; /* copied from desc */
    u8 reserved;
} mos_hw_rec;

/* Called after a state change, on the caller's thread, synchronously. */
typedef void (*mos_hw_observer)(int id, int old_state, void *ctx);

/* --- init ----------------------------------------------------------------- */

/* Clear the registry, register every device of the board, then start them.
 * Returns the number of devices that reached AVAILABLE, or -1 on a bad table
 * (null board with a count, duplicate id, id out of range, table too big). */
int mos_hw_init(const mos_board *board);

/* Clear the registry (records, descriptions, observers, started flag). The
 * platform note from mos_hw_note_platform() survives: it describes the process,
 * not the board. */
void mos_hw_reset(void);

/* Add one description. Returns its index, or -1 when the table is full, the id
 * is out of range, the id is already registered, or the manager already
 * started. Only board tables and tests call this. */
int mos_hw_register(const mos_hw_desc *desc);

/* Run init for every registered device, in MOS_HW_LEVEL_* order. Returns 1 on
 * the first call, 0 when already started (nothing is re-initialised) or when
 * there is nothing to start. */
int mos_hw_start(void);

/* --- query ---------------------------------------------------------------- */

int mos_hw_count(void);
/* MOS_HW_UNKNOWN for an id that is not registered - never a panic. */
int mos_hw_get_status(int id);
int mos_hw_get_reason(int id);
int mos_hw_is_available(int id);
/* MOS_NULL for an unknown id. */
const mos_hw_desc *mos_hw_describe(int id);

const char *mos_hw_state_name(int state);
/* Severity order used to fold several devices into one capability: lower is
 * worse. Exposed so mos_cap.c and the tests share one definition. */
int mos_hw_state_rank(int state);
const char *mos_hw_reason_text(int why);
/* Short uppercase text for a 240px screen, one per distinct state. */
const char *mos_hw_state_short(int state);

/* --- driver interface ----------------------------------------------------- */

/* Transition if the move is legal (see docs §5.2). Returns 1 when applied, 0
 * when refused (illegal move, unknown id, or an AVAILABLE claim with no way to
 * reach the hardware). A refused move is logged, never silently rewritten. */
int mos_hw_set_status(int id, int state, int why);
/* Convenience for drivers: INITIALIZATION_FAILED, or ERROR when the device was
 * already AVAILABLE. */
int mos_hw_fail(int id, int why);

/* --- observers ------------------------------------------------------------ */

int mos_hw_observe(mos_hw_observer fn, void *ctx);
void mos_hw_unobserve(int slot);

/* --- HAL seam ------------------------------------------------------------- */

/* Record the platform the OS runs on. Only two facts are used, both safe:
 * whether a panel flush hook exists (a display cannot be AVAILABLE without one)
 * and whether a settings store exists (reported in the summary). No hook
 * presence is ever taken as evidence that the HARDWARE exists. Returns 1 when
 * accepted. */
int mos_hw_note_platform(const mos_platform *plat);
const mos_platform *mos_hw_platform(void);

/* One line per device to the log channel (on ARM: the in-RAM ring, readable
 * from a debugger). Call it once after mos_hw_start() while there is no UART
 * driver - it is the only way to see the table on the phone. */
void mos_hw_log_summary(void);

#endif /* MOS_HW_H */
