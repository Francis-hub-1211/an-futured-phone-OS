/* MasstelOS - Nokia 215 4G (TA-1272) board table.
 *
 * This file is the whole truth the OS has about its own hardware, and today the
 * truth is mostly "not known":
 *
 *   verified   the phone has a 240x320 panel, 12 keys and no camera
 *              (GSMArena, see docs/hardware/MASSTELOS_HARDWARE_REPORT.md §2.2)
 *   not known  which LCD controller, which SPI/bus, the keypad matrix, the
 *              backlight control, the RTC, the battery ADC, the audio routing,
 *              the NAND layout, the SD controller, the Bluetooth firmware
 *
 * So every row is MOS_HW_EV_UNKNOWN except the camera, which has negative
 * evidence. Nobody may fill in an address here to "make it work": a wrong
 * register can hang the SoC bus, and there is no dump to check against yet.
 *
 * drivers = 0 everywhere: this build has no LCD, keypad, audio, storage, RTC,
 * battery or Bluetooth driver. The result - every capability UNKNOWN or
 * DRIVER_MISSING and never AVAILABLE - is the correct one.
 */
#include "mos_board.h"

static const mos_hw_desc k_ta1272_devices[] = {
    {MOS_DEV_LCD, MOS_HW_LEVEL_BUS, MOS_HW_EV_UNKNOWN, 0, "LCD", MOS_NULL},
    {MOS_DEV_BACKLIGHT, MOS_HW_LEVEL_BUS, MOS_HW_EV_UNKNOWN, 0, "BACKLIGHT", MOS_NULL},
    {MOS_DEV_KEYPAD, MOS_HW_LEVEL_BUS, MOS_HW_EV_UNKNOWN, 0, "KEYPAD", MOS_NULL},
    {MOS_DEV_UART, MOS_HW_LEVEL_BUS, MOS_HW_EV_UNKNOWN, 0, "UART", MOS_NULL},
    {MOS_DEV_RTC, MOS_HW_LEVEL_BUS, MOS_HW_EV_UNKNOWN, 0, "RTC", MOS_NULL},
    {MOS_DEV_BATTERY, MOS_HW_LEVEL_BUS, MOS_HW_EV_UNKNOWN, 0, "BATTERY", MOS_NULL},
    {MOS_DEV_AUDIO, MOS_HW_LEVEL_SERVICE, MOS_HW_EV_UNKNOWN, 0, "AUDIO", MOS_NULL},
    {MOS_DEV_NAND, MOS_HW_LEVEL_BUS, MOS_HW_EV_UNKNOWN, 0, "NAND", MOS_NULL},
    {MOS_DEV_SDCARD, MOS_HW_LEVEL_BUS, MOS_HW_EV_UNKNOWN, 0, "SDCARD", MOS_NULL},
    {MOS_DEV_BT, MOS_HW_LEVEL_SERVICE, MOS_HW_EV_UNKNOWN, 0, "BLUETOOTH", MOS_NULL},
    {MOS_DEV_TIMER, MOS_HW_LEVEL_CORE, MOS_HW_EV_UNKNOWN, 0, "TIMER", MOS_NULL},
    {MOS_DEV_RNG, MOS_HW_LEVEL_CORE, MOS_HW_EV_UNKNOWN, 0, "RNG", MOS_NULL},
    /* Negative evidence: the TA-1272 has no camera. */
    {MOS_DEV_CAMERA, MOS_HW_LEVEL_BUS, MOS_HW_EV_ABSENT, 0, "CAMERA", MOS_NULL},
};

const mos_board mos_board_ta1272 = {
    "NOKIA 215 4G (TA-1272)",
    k_ta1272_devices,
    MOS_ARRAY_LEN(k_ta1272_devices),
};
