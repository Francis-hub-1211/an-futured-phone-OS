/* Francis's OS - SC2720 PMIC: eFuse (read only), fuel gauge, charger.
 * See mos_pmic.h for the evidence and the safety rules. */
#include "mos_pmic.h"

#define POLL_MS 300u        /* every wait below gives up after this */

static int rd(const mos_pmic_bus *bus, u32 reg, u32 *v)
{
    *v = 0;
    return bus->read(bus->ctx, reg, v) == 0 ? 0 : -1;
}

static int wr(const mos_pmic_bus *bus, u32 reg, u32 v)
{
    /* The fuse-burning paths are unreachable from here: no write to the
     * data-write, global-control or timing registers, ever. */
    if (reg == SC2720_EFUSE_DATA_WR || reg == SC2720_EFUSE_GLB_CTRL ||
        (reg >= SC2720_EFUSE_BASE + 0x20u && reg < SC2720_EFUSE_BASE + 0x30u)) {
        return -1;
    }
    if (reg == SC2720_EFUSE_MODE_CTRL) {
        v &= ~SC2720_EFUSE_PG_START;
    }
    return bus->write(bus->ctx, reg, v) == 0 ? 0 : -1;
}

static int set_bits(const mos_pmic_bus *bus, u32 reg, u32 mask, u32 value)
{
    u32 v;
    if (rd(bus, reg, &v) != 0) {
        return -1;
    }
    return wr(bus, reg, (v & ~mask) | (value & mask));
}

int mos_sc2720_probe(const mos_pmic_bus *bus)
{
    u32 lo;
    u32 hi;
    if (bus == MOS_NULL || rd(bus, SC2720_CHIP_ID_LOW, &lo) != 0 ||
        rd(bus, SC2720_CHIP_ID_HIGH, &hi) != 0) {
        return 0;
    }
    return (lo & 0xffffu) == SC2720_ID_LOW && (hi & 0xffffu) == SC2720_ID_HIGH;
}

/* ------------------------------------------------------------------ eFuse -- */

/* Idle and not programming: global control 0, no program in progress. */
static int efuse_guard(const mos_pmic_bus *bus)
{
    u32 glb;
    u32 st;
    if (rd(bus, SC2720_EFUSE_GLB_CTRL, &glb) != 0 || rd(bus, SC2720_EFUSE_STATUS, &st) != 0) {
        return MOS_PMIC_ERR;
    }
    if ((st & SC2720_EFUSE_PGM_BUSY) || glb != 0) {
        return MOS_PMIC_UNSAFE;
    }
    return MOS_PMIC_OK;
}

static int efuse_poll(const mos_pmic_bus *bus, u32 required, u32 forbidden)
{
    const u32 t0 = bus->millis(bus->ctx);
    for (;;) {
        u32 st;
        if (rd(bus, SC2720_EFUSE_STATUS, &st) != 0) {
            return MOS_PMIC_ERR;
        }
        if (st & SC2720_EFUSE_PGM_BUSY) {
            return MOS_PMIC_UNSAFE;         /* never wait through a program */
        }
        if ((st & required) == required && !(st & forbidden)) {
            return MOS_PMIC_OK;
        }
        if (bus->millis(bus->ctx) - t0 > POLL_MS) {
            return MOS_PMIC_ERR;
        }
    }
}

static int efuse_clear_read_done(const mos_pmic_bus *bus)
{
    int rc = efuse_poll(bus, SC2720_EFUSE_STANDBY,
                        SC2720_EFUSE_PGM_BUSY | SC2720_EFUSE_READ_BUSY);
    if (rc != MOS_PMIC_OK) {
        return rc;
    }
    if (set_bits(bus, SC2720_EFUSE_MODE_CTRL, SC2720_EFUSE_CLR_RDDONE,
                 SC2720_EFUSE_CLR_RDDONE) != 0) {
        return MOS_PMIC_ERR;
    }
    return efuse_poll(bus, SC2720_EFUSE_STANDBY,
                      SC2720_EFUSE_PGM_BUSY | SC2720_EFUSE_READ_BUSY | SC2720_EFUSE_RD_DONE);
}

int mos_sc2720_efuse_read(const mos_pmic_bus *bus, u32 block, u32 *out)
{
    if (bus == MOS_NULL || out == MOS_NULL || block > SC2720_EFUSE_BLOCK_MASK) {
        return MOS_PMIC_ERR;
    }
    u32 module_en;
    u32 rtc_clk;
    u32 old_index = 0;
    u32 data = 0;
    if (rd(bus, SC2720_MODULE_EN0, &module_en) != 0 || rd(bus, SC2720_RTC_CLK_EN0, &rtc_clk) != 0) {
        return MOS_PMIC_ERR;
    }
    /* Look before turning anything on: a controller that is programming or
     * configured for it is left exactly as found. */
    int rc = efuse_guard(bus);
    if (rc != MOS_PMIC_OK) {
        return rc;
    }
    if (set_bits(bus, SC2720_MODULE_EN0, SC2720_MODULE_EN0_EFUSE, SC2720_MODULE_EN0_EFUSE) != 0 ||
        set_bits(bus, SC2720_RTC_CLK_EN0, SC2720_RTC_CLK_EN0_EFUSE, SC2720_RTC_CLK_EN0_EFUSE) != 0) {
        rc = MOS_PMIC_ERR;
        goto restore_clocks;
    }
    rc = efuse_guard(bus);
    if (rc == MOS_PMIC_UNSAFE) {
        return rc;                      /* as FPLinux: leave the gate alone */
    }
    if (rc != MOS_PMIC_OK) {
        goto restore_clocks;
    }
    rc = efuse_clear_read_done(bus);
    if (rc != MOS_PMIC_OK) {
        goto restore_clocks;
    }
    if (rd(bus, SC2720_EFUSE_BLOCK_INDEX, &old_index) != 0 ||
        (old_index & ~SC2720_EFUSE_BLOCK_MASK) != 0) {
        rc = MOS_PMIC_ERR;
        goto restore_clocks;
    }
    if (set_bits(bus, SC2720_EFUSE_BLOCK_INDEX, SC2720_EFUSE_BLOCK_MASK, block) != 0 ||
        set_bits(bus, SC2720_EFUSE_MODE_CTRL, SC2720_EFUSE_RD_START, SC2720_EFUSE_RD_START) != 0) {
        rc = MOS_PMIC_ERR;
    } else {
        rc = efuse_poll(bus, SC2720_EFUSE_RD_DONE, SC2720_EFUSE_PGM_BUSY);
        if (rc == MOS_PMIC_OK && rd(bus, SC2720_EFUSE_DATA_RD, &data) != 0) {
            rc = MOS_PMIC_ERR;
        }
    }
    if (rc == MOS_PMIC_UNSAFE) {
        return rc;
    }
    /* Put the controller back the way it was found. */
    {
        int r2 = efuse_clear_read_done(bus);
        if (r2 == MOS_PMIC_OK && set_bits(bus, SC2720_EFUSE_BLOCK_INDEX, SC2720_EFUSE_BLOCK_MASK,
                                          old_index) != 0) {
            r2 = MOS_PMIC_ERR;
        }
        if (r2 == MOS_PMIC_UNSAFE) {
            return r2;
        }
        if (rc == MOS_PMIC_OK) {
            rc = r2;
        }
    }
restore_clocks:
    if (set_bits(bus, SC2720_MODULE_EN0, SC2720_MODULE_EN0_EFUSE, module_en) != 0 ||
        set_bits(bus, SC2720_RTC_CLK_EN0, SC2720_RTC_CLK_EN0_EFUSE, rtc_clk) != 0) {
        rc = MOS_PMIC_ERR;
    }
    if (rc == MOS_PMIC_OK) {
        *out = data & 0xffffu;
    }
    return rc;
}

/* ------------------------------------------------------------ fuel gauge -- */

int mos_sc2720_battery_init(mos_sc2720_battery *b, const mos_pmic_bus *bus)
{
    if (b == MOS_NULL) {
        return MOS_PMIC_ERR;
    }
    b->bus = bus;
    b->codes_per_1000mv = 0;
    b->ready = 0;
    if (!mos_sc2720_probe(bus)) {
        return MOS_PMIC_ERR;
    }
    u32 efuse3;
    const int rc = mos_sc2720_efuse_read(bus, SC2720_FGU_CALIB_BLOCK, &efuse3);
    if (rc != MOS_PMIC_OK) {
        return rc;
    }
    const u32 adc_4200 = (efuse3 & SC2720_FGU_TRIM_MASK) + SC2720_FGU_ADC_4200_BASE;
    b->codes_per_1000mv = (adc_4200 * 10u + 21u) / 42u;     /* round(adc_4200 / 4.2) */

    /* Gauge clock on, keeping its counters; only when it is out of reset and
     * its analog part is not held. */
    u32 rst;
    u32 det;
    if (rd(bus, SC2720_SOFT_RST0, &rst) != 0 || rd(bus, SC2720_CHGR_DET_FGU_CTRL, &det) != 0) {
        return MOS_PMIC_ERR;
    }
    if ((rst & SC2720_SOFT_RST0_FGU) || (det & SC2720_CHGR_DET_FGU_ANALOG_MASK)) {
        return MOS_PMIC_NODATA;
    }
    if (set_bits(bus, SC2720_RTC_CLK_EN0, SC2720_RTC_CLK_EN0_FGU, SC2720_RTC_CLK_EN0_FGU) != 0 ||
        set_bits(bus, SC2720_MODULE_EN0, SC2720_MODULE_EN0_FGU, SC2720_MODULE_EN0_FGU) != 0) {
        return MOS_PMIC_ERR;
    }
    b->ready = 1;
    return MOS_PMIC_OK;
}

static u32 median3(u32 a, u32 b, u32 c)
{
    if (a > b) {
        const u32 t = a;
        a = b;
        b = t;
    }
    if (b > c) {
        b = c;
    }
    return a > b ? a : b;
}

int mos_sc2720_battery_mv(const mos_sc2720_battery *b, int *mv)
{
    if (b == MOS_NULL || mv == MOS_NULL || !b->ready || b->codes_per_1000mv == 0) {
        return MOS_PMIC_ERR;
    }
    const mos_pmic_bus *bus = b->bus;
    if (!mos_sc2720_probe(bus)) {
        return MOS_PMIC_ERR;
    }
    u32 en;
    u32 clk;
    u32 rst;
    u32 det;
    u32 cfg;
    u32 adc;
    u32 st;
    u32 raw;
    u32 v[3];
    if (rd(bus, SC2720_MODULE_EN0, &en) != 0 || rd(bus, SC2720_RTC_CLK_EN0, &clk) != 0 ||
        rd(bus, SC2720_SOFT_RST0, &rst) != 0 || rd(bus, SC2720_CHGR_DET_FGU_CTRL, &det) != 0 ||
        rd(bus, SC2720_FGU_CONFIG, &cfg) != 0 || rd(bus, SC2720_FGU_ADC_CONFIG, &adc) != 0 ||
        rd(bus, SC2720_FGU_STATUS, &st) != 0 || rd(bus, SC2720_FGU_INT_RAW, &raw) != 0 ||
        rd(bus, SC2720_FGU_VOLTAGE, &v[0]) != 0 || rd(bus, SC2720_FGU_VOLTAGE, &v[1]) != 0 ||
        rd(bus, SC2720_FGU_VOLTAGE, &v[2]) != 0) {
        return MOS_PMIC_ERR;
    }
    if (!(en & SC2720_MODULE_EN0_FGU)) {
        return MOS_PMIC_ERR;
    }
    if (!(clk & SC2720_RTC_CLK_EN0_FGU) || (rst & SC2720_SOFT_RST0_FGU) ||
        (det & SC2720_CHGR_DET_FGU_ANALOG_MASK) ||
        (cfg & (SC2720_FGU_CONFIG_VOLT_H_VALID | SC2720_FGU_CONFIG_DISABLE)) ||
        (adc & (SC2720_FGU_ADC_CONFIG_RESET | SC2720_FGU_ADC_CONFIG_POWER_DOWN)) ||
        !(st & SC2720_FGU_STATUS_TOP_SELECTED) || !(raw & SC2720_FGU_INT_RAW_VOLTAGE_VALID)) {
        return MOS_PMIC_NODATA;
    }
    for (int i = 0; i < 3; i++) {
        if (v[i] == 0 || (v[i] & SC2720_FGU_VOLTAGE_RESERVED) != 0) {
            return MOS_PMIC_NODATA;
        }
    }
    const u32 code = median3(v[0] & 0xffffu, v[1] & 0xffffu, v[2] & 0xffffu);
    *mv = (int)((code * 1000u + b->codes_per_1000mv / 2u) / b->codes_per_1000mv);
    return MOS_PMIC_OK;
}

int mos_sc2720_charger_on(const mos_pmic_bus *bus)
{
    u32 st;
    if (bus == MOS_NULL || rd(bus, SC2720_CHGR_STATUS, &st) != 0) {
        return MOS_PMIC_ERR;
    }
    return (st & SC2720_CHGR_STATUS_CHARGER_ON) ? 1 : 0;
}

/* ------------------------------------------------------------------ torch -- */

int mos_sc2720_torch_set(const mos_pmic_bus *bus, int on, int level, u32 *raw)
{
    if (!mos_sc2720_probe(bus)) {
        return MOS_PMIC_ERR;
    }
    if (level < 0) {
        level = 0;
    } else if (level > 15) {
        level = 15;
    }
    u32 v;
    if (rd(bus, SC2720_TORCH, &v) != 0) {
        return MOS_PMIC_ERR;
    }
    if (on) {
        v = (v & ~(SC2720_TORCH_EN | SC2720_TORCH_LEVEL)) | SC2720_TORCH_EN | (u32)level;
    } else {
        v &= ~SC2720_TORCH_EN;
    }
    if (wr(bus, SC2720_TORCH, v & 0xffffu) != 0) {
        return MOS_PMIC_ERR;
    }
    if (raw != MOS_NULL && rd(bus, SC2720_TORCH, raw) != 0) {
        return MOS_PMIC_ERR;
    }
    return MOS_PMIC_OK;
}

/* -------------------------------------------------------------------- RTC -- */

int mos_sc2720_rtc_init(const mos_pmic_bus *bus)
{
    if (!mos_sc2720_probe(bus)) {
        return MOS_PMIC_ERR;
    }
    if (set_bits(bus, SC2720_MODULE_EN0, SC2720_MODULE_EN0_RTC, SC2720_MODULE_EN0_RTC) != 0 ||
        set_bits(bus, SC2720_RTC_CLK_EN0, SC2720_RTC_CLK_EN0_RTC, SC2720_RTC_CLK_EN0_RTC) != 0) {
        return MOS_PMIC_ERR;
    }
    return MOS_PMIC_OK;
}

int mos_sc2720_rtc_read(const mos_pmic_bus *bus, mos_datetime *out)
{
    if (bus == MOS_NULL || out == MOS_NULL) {
        return MOS_PMIC_ERR;
    }
    u32 pwr;
    if (rd(bus, SC2720_RTC_PWR_STS, &pwr) != 0) {
        return MOS_PMIC_ERR;
    }
    if ((pwr & 0xffffu) == SC2720_RTC_POWER_RESET) {
        return MOS_PMIC_NODATA;             /* lost power: time not set */
    }
    for (int attempt = 0; attempt < 3; attempt++) {
        u32 sec;
        u32 min;
        u32 hour;
        u32 day;
        u32 again;
        if (rd(bus, SC2720_RTC_SEC, &sec) != 0 || rd(bus, SC2720_RTC_MIN, &min) != 0 ||
            rd(bus, SC2720_RTC_HOUR, &hour) != 0 || rd(bus, SC2720_RTC_DAY, &day) != 0 ||
            rd(bus, SC2720_RTC_SEC, &again) != 0) {
            return MOS_PMIC_ERR;
        }
        sec &= 0x3fu;
        min &= 0x3fu;
        hour &= 0x1fu;
        day &= 0xffffu;
        if (sec > 59 || min > 59 || hour > 23) {
            return MOS_PMIC_NODATA;
        }
        if ((again & 0x3fu) != sec) {
            continue;                       /* a carry ran between the reads */
        }
        int y;
        int mo;
        int d;
        mos_date_from_days_1980((s32)day, &y, &mo, &d);
        if (y > 2099) {
            return MOS_PMIC_NODATA;
        }
        out->year = y;
        out->month = mo;
        out->day = d;
        out->hour = (int)hour;
        out->minute = (int)min;
        out->second = (int)sec;
        return MOS_PMIC_OK;
    }
    return MOS_PMIC_ERR;
}

int mos_sc2720_rtc_write(const mos_pmic_bus *bus, const mos_datetime *in)
{
    if (!mos_datetime_valid(in) || !mos_sc2720_probe(bus)) {
        return MOS_PMIC_ERR;
    }
    const s32 days = mos_days_since_1980(in->year, in->month, in->day);
    u32 pwr;
    if (rd(bus, SC2720_RTC_PWR_STS, &pwr) != 0) {
        return MOS_PMIC_ERR;
    }
    if (wr(bus, SC2720_RTC_SEC_UPD, (u32)in->second) != 0 ||
        wr(bus, SC2720_RTC_MIN_UPD, (u32)in->minute) != 0 ||
        wr(bus, SC2720_RTC_HOUR_UPD, (u32)in->hour) != 0 ||
        wr(bus, SC2720_RTC_DAY_UPD, (u32)days) != 0) {
        return MOS_PMIC_ERR;
    }
    const u32 t0 = bus->millis(bus->ctx);
    for (;;) {
        u32 raw;
        if (rd(bus, SC2720_RTC_INT_RAW, &raw) != 0) {
            return MOS_PMIC_ERR;
        }
        if ((raw & SC2720_RTC_TIME_UPD_DONE) == SC2720_RTC_TIME_UPD_DONE) {
            break;
        }
        if (bus->millis(bus->ctx) - t0 > 400u) {    /* mainline allows 200 ms */
            return MOS_PMIC_ERR;
        }
    }
    if (wr(bus, SC2720_RTC_INT_CLR, SC2720_RTC_TIME_UPD_DONE) != 0) {
        return MOS_PMIC_ERR;
    }
    if ((pwr & 0xffffu) == SC2720_RTC_POWER_RESET) {
        /* first time set after a power loss: mark the time valid */
        if (wr(bus, SC2720_RTC_PWR_CTRL, 0x00ffu) != 0 ||
            wr(bus, SC2720_RTC_PWR_CTRL, SC2720_RTC_POWER_VALID) != 0) {
            return MOS_PMIC_ERR;
        }
    }
    return MOS_PMIC_OK;
}

/* ------------------------------------------------------------- vibrator -- */

int mos_sc2720_vibrate(const mos_pmic_bus *bus, int on, int level)
{
    if (!mos_sc2720_probe(bus)) {
        return MOS_PMIC_ERR;
    }
    level = level < 0 ? 0 : (level > 7 ? 7 : level);
    u32 v;
    if (rd(bus, SC2720_VIBR, &v) != 0) {
        return MOS_PMIC_ERR;
    }
    if (on) {
        v = (v & ~(SC2720_VIBR_PD | SC2720_VIBR_SLP_PD | SC2720_VIBR_V)) | (u32)level;
    } else {
        v |= SC2720_VIBR_PD | SC2720_VIBR_SLP_PD;
    }
    return wr(bus, SC2720_VIBR, v & 0xffffu) == 0 ? MOS_PMIC_OK : MOS_PMIC_ERR;
}

/* ------------------------------------------------------------- % estimate -- */

int mos_battery_percent(int mv)
{
    /* Typical resting Li-ion curve (ESTIMATE). */
    static const short k_mv[] = {3400, 3600, 3700, 3750, 3800, 3850, 3900, 4000, 4100, 4180};
    static const signed char k_pc[] = {0, 8, 20, 35, 50, 60, 70, 82, 92, 100};
    const int n = (int)(sizeof(k_mv) / sizeof(k_mv[0]));
    if (mv <= k_mv[0]) {
        return 0;
    }
    if (mv >= k_mv[n - 1]) {
        return 100;
    }
    for (int i = 1; i < n; i++) {
        if (mv <= k_mv[i]) {
            const int span = k_mv[i] - k_mv[i - 1];
            return k_pc[i - 1] + (k_pc[i] - k_pc[i - 1]) * (mv - k_mv[i - 1]) / span;
        }
    }
    return 100;
}
