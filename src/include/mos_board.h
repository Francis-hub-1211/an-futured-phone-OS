/* MasstelOS - board tables.
 *
 * A board table is data, not code: it says which devices the board has and
 * whether this build has a driver for them. It never contains a register
 * address. Every row whose evidence is not written down in
 * docs/hardware/MASSTELOS_HARDWARE_REPORT.md stays MOS_HW_EV_UNKNOWN - a table
 * full of UNKNOWN is the correct result before the firmware dump, not a bug.
 */
#ifndef MOS_BOARD_H
#define MOS_BOARD_H

#include "mos_hw.h"

/* Nokia 215 4G (TA-1272). What is known: 240x320 panel, 12 keys, no camera
 * (GSMArena). Everything else - which LCD controller, which keypad matrix,
 * which RTC, which NAND - is UNKNOWN until a dump exists, and no driver exists
 * in this build, so nothing can be AVAILABLE. */
extern const mos_board mos_board_ta1272;

#endif /* MOS_BOARD_H */
