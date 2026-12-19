/* Francis's OS - SC2720 PMIC (inside the UMS9117 / T117): battery voltage and
 * charger presence.
 *
 * Evidence (docs/hardware/TA1272_BATTERY.md has the full list):
 *   - The phone's own firmware names the SC2720 (sc2720 codec strings) and its
 *     charge manager reads the battery through the fuel gauge
 *     (_CHGMNG_Fgu_Get_Vbat_Ocv). RESEARCHED.
 *   - Register offsets, bit meanings and the voltage formula: read from FPLinux
 *     (GPL-2.0, platforms/ums9117, sc2720-fgu / sc2720-charger / sc27xx-efuse
 *     patch) and the mainline sc27xx-efuse driver. Facts only; this code is
 *     written here. RESEARCHED, not DEVICE VERIFIED.
 *
 * The PMIC is reached through a register bus (offsets as the PMIC sees them,
 * 16-bit values). On the T117 that bus is the ADI at 0x40608000 + offset
 * (src/platform/arm/t117_hw.c); host tests use a fake PMIC.
 *
 * Safety: the eFuse controller can also burn fuses, which cannot be undone.
 * This code only ever reads them: it never writes the data-write register,
 * the global control register or the timing registers, and every write to
 * the mode register has the program-start bit forced to 0. If the controller
 * shows any sign of a programming state it stops and touches nothing more. */
#ifndef MOS_PMIC_H
#define MOS_PMIC_H

#include "mos_time.h"
#include "mos_types.h"

typedef struct {
    /* 0 on success, -1 when the bus did not answer. */
    int (*read)(void *ctx, u32 reg, u32 *value);
    int (*write)(void *ctx, u32 reg, u32 value);
    u32 (*millis)(void *ctx);
    void *ctx;
} mos_pmic_bus;

/* Results. */
#define MOS_PMIC_OK 0
#define MOS_PMIC_NODATA 1       /* the gauge has no valid sample yet: try later */
#define MOS_PMIC_ERR (-1)       /* bus error, wrong chip, timeout */
#define MOS_PMIC_UNSAFE (-2)    /* eFuse controller not idle: left alone */

/* Chip identity (0xc00 / 0xc04). */
#define SC2720_CHIP_ID_LOW 0xc00u
#define SC2720_CHIP_ID_HIGH 0xc04u
#define SC2720_ID_LOW 0xa003u
#define SC2720_ID_HIGH 0x2720u
/* Global control. */
#define SC2720_MODULE_EN0 0xc08u
#define SC2720_RTC_CLK_EN0 0xc10u
#define SC2720_SOFT_RST0 0xc14u
#define SC2720_MODULE_EN0_EFUSE (1u << 6)
#define SC2720_MODULE_EN0_FGU (1u << 7)
#define SC2720_RTC_CLK_EN0_FGU (1u << 6)
#define SC2720_RTC_CLK_EN0_EFUSE (1u << 11)
#define SC2720_SOFT_RST0_FGU (1u << 4)
/* eFuse controller at 0x300. */
#define SC2720_EFUSE_BASE 0x300u
#define SC2720_EFUSE_GLB_CTRL (SC2720_EFUSE_BASE + 0x00u)
#define SC2720_EFUSE_DATA_RD (SC2720_EFUSE_BASE + 0x04u)
#define SC2720_EFUSE_DATA_WR (SC2720_EFUSE_BASE + 0x08u)   /* never written */
#define SC2720_EFUSE_BLOCK_INDEX (SC2720_EFUSE_BASE + 0x0cu)
#define SC2720_EFUSE_MODE_CTRL (SC2720_EFUSE_BASE + 0x10u)
#define SC2720_EFUSE_STATUS (SC2720_EFUSE_BASE + 0x14u)
#define SC2720_EFUSE_BLOCK_MASK 0x1fu
#define SC2720_EFUSE_PG_START (1u << 0)                     /* never set */
#define SC2720_EFUSE_RD_START (1u << 1)
#define SC2720_EFUSE_CLR_RDDONE (1u << 2)
#define SC2720_EFUSE_PGM_BUSY (1u << 0)
#define SC2720_EFUSE_READ_BUSY (1u << 1)
#define SC2720_EFUSE_STANDBY (1u << 2)
#define SC2720_EFUSE_RD_DONE (1u << 4)
/* The gauge's voltage trim sits in eFuse block 3, bits 8:0. */
#define SC2720_FGU_CALIB_BLOCK 3u
#define SC2720_FGU_TRIM_MASK 0x1ffu
#define SC2720_FGU_ADC_4200_BASE 2611u
/* Fuel gauge. */
#define SC2720_FGU_CONFIG 0xa04u
#define SC2720_FGU_ADC_CONFIG 0xa08u
#define SC2720_FGU_STATUS 0xa0cu
#define SC2720_FGU_INT_RAW 0xa18u
#define SC2720_FGU_VOLTAGE 0xa20u
#define SC2720_CHGR_DET_FGU_CTRL 0xe18u
#define SC2720_FGU_CONFIG_VOLT_H_VALID (1u << 12)
#define SC2720_FGU_CONFIG_DISABLE (1u << 11)
#define SC2720_FGU_ADC_CONFIG_RESET (1u << 1)
#define SC2720_FGU_ADC_CONFIG_POWER_DOWN (1u << 0)
#define SC2720_FGU_STATUS_TOP_SELECTED (1u << 6)
#define SC2720_FGU_INT_RAW_VOLTAGE_VALID (1u << 6)
#define SC2720_FGU_VOLTAGE_RESERVED 0xf000u
#define SC2720_CHGR_DET_FGU_ANALOG_MASK (3u << 12)
/* Charger. */
#define SC2720_CHGR_STATUS 0xe14u
#define SC2720_CHGR_STATUS_CHARGER_ON (1u << 3)

/* Torch (flashlight) LED current sink, 0xdf4: bit 15 on, bits 3:0 level
 * 0..15. Source: Nokia-2660-RE docs/flashlight.md (UMS9117 + SC2720, tested
 * on that phone; read for the fact only). The TA-1272 has a torch (HMD user
 * guide, "Flashlight") and its firmware prints the same "FLASHLIGHT open"
 * messages, but that this sink drives its LED is INFERRED, not verified. */
#define SC2720_TORCH 0xdf4u
#define SC2720_TORCH_EN (1u << 15)
#define SC2720_TORCH_LEVEL 0x000fu

/* Real-time clock at 0x200, in the always-on domain (keeps time while the
 * phone is off). Facts from mainline rtc-sc27xx.c and FPLinux's SC2720 data
 * (shared patch 0007, ums9117 patch 0033): counters sec/min/hour/day at
 * +0x00..+0x0c, days counted from 1980-01-01 (SC2720 epoch in FPLinux),
 * a read is kept only when the seconds read again afterwards match;
 * +0x5c reading 0x96 means the RTC lost power and its time is invalid.
 * Writes go to the update registers (+0x10..+0x1c) and finish when bits
 * 11:8 of +0x34 are set (about 125 ms), which +0x38 then clears. Clocks:
 * 0xc08 bit 1, 0xc10 bit 1. Whether MOCOR keeps local time or UTC there is
 * INFERRED (local, as feature phones have no time zone). */
#define SC2720_RTC_BASE 0x200u
#define SC2720_RTC_SEC (SC2720_RTC_BASE + 0x00u)
#define SC2720_RTC_MIN (SC2720_RTC_BASE + 0x04u)
#define SC2720_RTC_HOUR (SC2720_RTC_BASE + 0x08u)
#define SC2720_RTC_DAY (SC2720_RTC_BASE + 0x0cu)
#define SC2720_RTC_SEC_UPD (SC2720_RTC_BASE + 0x10u)
#define SC2720_RTC_MIN_UPD (SC2720_RTC_BASE + 0x14u)
#define SC2720_RTC_HOUR_UPD (SC2720_RTC_BASE + 0x18u)
#define SC2720_RTC_DAY_UPD (SC2720_RTC_BASE + 0x1cu)
#define SC2720_RTC_INT_RAW (SC2720_RTC_BASE + 0x34u)
#define SC2720_RTC_INT_CLR (SC2720_RTC_BASE + 0x38u)
#define SC2720_RTC_PWR_CTRL (SC2720_RTC_BASE + 0x58u)
#define SC2720_RTC_PWR_STS (SC2720_RTC_BASE + 0x5cu)
#define SC2720_RTC_TIME_UPD_DONE 0x0f00u
#define SC2720_RTC_POWER_RESET 0x96u
#define SC2720_RTC_POWER_VALID 0x6900u      /* (~0x96 << 8), 16 bits */
#define SC2720_MODULE_EN0_RTC (1u << 1)
#define SC2720_RTC_CLK_EN0_RTC (1u << 1)

/* Vibrator: LDO_VIBR at 0xe00. Bit 8 powers the LDO down, bit 9 also in
 * sleep; bits 2:0 the voltage, 0 (2.8 V) .. 7 (3.5 V). From mainline
 * sc27xx-vibra.c, FPLinux (SC2720: voltage bits 2:0, at most 5 s on) and the
 * Nokia 2660 notes (motor fed from VBAT: no rumble without a battery).
 * Whether the TA-1272 has a motor is UNKNOWN: its firmware has vibrator code
 * (GPIO_SetVibrator) but no public source confirms the part. */
#define SC2720_VIBR 0xe00u
#define SC2720_VIBR_PD (1u << 8)
#define SC2720_VIBR_SLP_PD (1u << 9)
#define SC2720_VIBR_V 0x0007u
#define SC2720_VIBR_MAX_ON_MS 5000u

/* 1 when the chip answers with the SC2720 identity. */
int mos_sc2720_probe(const mos_pmic_bus *bus);

/* Reads one 16-bit eFuse block (0..31) into *out, read-only, restoring the
 * controller's gate, clock and block index afterwards. */
int mos_sc2720_efuse_read(const mos_pmic_bus *bus, u32 block, u32 *out);

typedef struct {
    const mos_pmic_bus *bus;
    u32 codes_per_1000mv;   /* from the eFuse trim; 0 = not calibrated */
    int ready;
} mos_sc2720_battery;

/* Probes the chip, reads the trim and turns the gauge's clock on (only when
 * the gauge is out of reset and its analog part is not held). */
int mos_sc2720_battery_init(mos_sc2720_battery *b, const mos_pmic_bus *bus);

/* Battery voltage in millivolts: the median of three readings. */
int mos_sc2720_battery_mv(const mos_sc2720_battery *b, int *mv);

/* 1 charger connected, 0 not, MOS_PMIC_ERR when the bus failed. */
int mos_sc2720_charger_on(const mos_pmic_bus *bus);

/* Torch on at level 0..15, or off (level kept). Only on an SC2720; other
 * bits of the register are kept. raw gets the register after the write when
 * not NULL. */
int mos_sc2720_torch_set(const mos_pmic_bus *bus, int on, int level, u32 *raw);

/* RTC: clocks on; then read (MOS_PMIC_NODATA when the RTC lost power) or
 * write a time (1980..2099; marks the time valid). */
int mos_sc2720_rtc_init(const mos_pmic_bus *bus);
int mos_sc2720_rtc_read(const mos_pmic_bus *bus, mos_datetime *out);
int mos_sc2720_rtc_write(const mos_pmic_bus *bus, const mos_datetime *in);

/* Vibrator on (voltage level 0..7) or off. The caller keeps each run under
 * SC2720_VIBR_MAX_ON_MS. */
int mos_sc2720_vibrate(const mos_pmic_bus *bus, int on, int level);

/* Rough charge left for a resting Li-ion cell, 0..100 (ESTIMATE: a typical
 * open-circuit voltage curve, not this battery's). Reads high while
 * charging. */
int mos_battery_percent(int mv);

#endif /* MOS_PMIC_H */
