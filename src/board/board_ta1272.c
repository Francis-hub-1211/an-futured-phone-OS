/* MasstelOS - Nokia 215 4G (TA-1272) board table.
 *
 * This file is the whole truth the OS has about its own hardware:
 *
 *   present    LCD: a GC9305 SPI panel, 240x320 (stock firmware has only that
 *              panel driver; docs/TA1272_LCD_GC9305_ANALYSIS.md, level A).
 *              KEYPAD: a 4x5 matrix with a known keymap
 *              (docs/hardware/TA1272_FIRMWARE_FINDINGS.md, STRONGLY_SUPPORTED).
 *   absent     camera.
 *   not known  backlight control, UART, RTC, battery ADC, audio routing, NAND
 *              layout, SD controller, Bluetooth firmware - and the SPI / KPD
 *              controller register layouts the two drivers need.
 *
 * LCD and KEYPAD have drivers (src/drivers, src/board/ta1272_drivers.c), but
 * no bus backend exists on the phone yet, so their init reports NO_CHANNEL and
 * they end INITIALIZATION_FAILED. Nothing reaches AVAILABLE without a real bus.
 * Nobody may fill in an address here to "make it work": a wrong register can
 * hang the SoC bus.
 */
#include "mos_board.h"
#include "mos_ta1272.h"

static const mos_hw_desc k_ta1272_devices[] = {
    {MOS_DEV_LCD, MOS_HW_LEVEL_BUS, MOS_HW_EV_PRESENT, 1, "LCD", ta1272_lcd_hw_init},
    {MOS_DEV_BACKLIGHT, MOS_HW_LEVEL_BUS, MOS_HW_EV_UNKNOWN, 0, "BACKLIGHT", MOS_NULL},
    {MOS_DEV_KEYPAD, MOS_HW_LEVEL_BUS, MOS_HW_EV_PRESENT, 1, "KEYPAD", ta1272_kpd_hw_init},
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
