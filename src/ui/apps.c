#include "mos_apps.h"

#include "mos_platform.h"
#include "mos_printf.h"

/* Built-in apps for the 240x320 keypad shell. Integer math only: the payload
 * links no libm, and fixed point keeps the converter exact enough to show two
 * decimals. */

static const char *const k_months[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                         "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};

/* --------------------------------------------------------------- calendar -- */

int mos_app_is_leap(int year)
{
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

int mos_app_days_in_month(int year, int month)
{
    static const u8 days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12) {
        return 0;
    }
    if (month == 2 && mos_app_is_leap(year)) {
        return 29;
    }
    return days[month - 1];
}

int mos_app_weekday(int year, int month, int day)
{
    static const int t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (month < 1 || month > 12 || day < 1 || day > mos_app_days_in_month(year, month)) {
        return -1;
    }
    if (month < 3) {
        year -= 1;
    }
    return (year + year / 4 - year / 100 + year / 400 + t[month - 1] + day) % 7;
}

void mos_cal_set(mos_cal *cal, int year, int month, int day)
{
    if (month < 1 || month > 12) {
        month = 1;
        day = 1;
    }
    if (day < 1) {
        day = 1;
    }
    const int last = mos_app_days_in_month(year, month);
    if (day > last) {
        day = last;
    }
    cal->year = year;
    cal->month = month;
    cal->day = day;
}

void mos_cal_step_days(mos_cal *cal, int days)
{
    if (days == 0) {
        return;
    }
    int day = cal->day + days;
    while (day > mos_app_days_in_month(cal->year, cal->month)) {
        day -= mos_app_days_in_month(cal->year, cal->month);
        cal->month++;
        if (cal->month > 12) {
            cal->month = 1;
            cal->year++;
        }
    }
    while (day < 1) {
        cal->month--;
        if (cal->month < 1) {
            cal->month = 12;
            cal->year--;
        }
        day += mos_app_days_in_month(cal->year, cal->month);
    }
    cal->day = day;
}

int mos_cal_month_text(const mos_cal *cal, char *out, int cap)
{
    const int month = cal->month >= 1 && cal->month <= 12 ? cal->month : 1;
    return mos_snprintf(out, (size_t)cap, "%s %d", k_months[month - 1], cal->year);
}

/* ------------------------------------------------------------- calculator -- */

static long entry_value(const mos_calc *c)
{
    int i = 0;
    int negative = 0;
    if (i < c->len && c->entry[i] == '-') {
        negative = 1;
        i++;
    }
    long value = 0;
    for (; i < c->len; i++) {
        if (c->entry[i] < '0' || c->entry[i] > '9') {
            break;
        }
        value = value * 10 + (c->entry[i] - '0');
    }
    return negative ? -value : value;
}

static void set_value(mos_calc *c, long value)
{
    char digits[12];
    int count = 0;
    const int negative = value < 0;
    unsigned long rest = negative ? (unsigned long)(-value) : (unsigned long)value;
    do {
        digits[count++] = (char)('0' + (int)(rest % 10));
        rest /= 10;
    } while (rest != 0 && count < 11);

    int i = 0;
    if (negative) {
        c->entry[i++] = '-';
    }
    while (count > 0) {
        c->entry[i++] = digits[--count];
    }
    c->entry[i] = '\0';
    c->len = i;
}

static void clear_entry(mos_calc *c)
{
    c->entry[0] = '0';
    c->entry[1] = '\0';
    c->len = 1;
    c->fresh = 1;
}

/* Applies the pending operator to acc and rhs. Returns 0 on divide by zero. */
static int compute(mos_calc *c, long rhs, long *out)
{
    switch (c->op) {
    case '+':
        *out = c->acc + rhs;
        return 1;
    case '-':
        *out = c->acc - rhs;
        return 1;
    case '*':
        *out = c->acc * rhs;
        return 1;
    case '/':
        if (rhs == 0) {
            return 0;
        }
        *out = c->acc / rhs;
        return 1;
    default:
        *out = rhs;
        return 1;
    }
}

void mos_calc_init(mos_calc *c)
{
    c->entry[0] = '0';
    c->entry[1] = '\0';
    c->len = 1;
    c->acc = 0;
    c->op = 0;
    c->fresh = 1;
    c->error = 0;
}

int mos_calc_key(mos_calc *c, int key)
{
    if (c->error && !(key >= MOS_KEY_0 && key <= MOS_KEY_9)) {
        return 0;
    }
    if (key >= MOS_KEY_0 && key <= MOS_KEY_9) {
        if (c->error) {
            c->error = 0;
            c->acc = 0;
            c->op = 0;
            clear_entry(c);
        }
        if (c->fresh) {
            c->entry[0] = '\0';
            c->len = 0;
            c->fresh = 0;
        }
        /* A lone leading zero is replaced instead of growing "0005". */
        if (c->len == 1 && c->entry[0] == '0') {
            c->len = 0;
        }
        if (c->len >= MOS_CALC_DIGITS) {
            return 0;
        }
        c->entry[c->len++] = (char)('0' + (key - MOS_KEY_0));
        c->entry[c->len] = '\0';
        return 1;
    }

    char op = 0;
    if (key == MOS_KEY_UP) {
        op = '+';
    } else if (key == MOS_KEY_DOWN) {
        op = '-';
    } else if (key == MOS_KEY_LEFT) {
        op = '*';
    } else if (key == MOS_KEY_RIGHT) {
        op = '/';
    }

    if (op != 0) {
        long result = 0;
        if (!compute(c, entry_value(c), &result)) {
            c->error = 1;
            return 1;
        }
        c->acc = result;
        set_value(c, result);
        c->op = op;
        c->fresh = 1;
        return 1;
    }

    if (key == MOS_KEY_OK || key == MOS_KEY_HASH) {
        long result = 0;
        if (!compute(c, entry_value(c), &result)) {
            c->error = 1;
            return 1;
        }
        c->acc = result;
        c->op = 0;
        set_value(c, result);
        c->fresh = 1;
        return 1;
    }

    if (key == MOS_KEY_STAR) {
        c->error = 0;
        c->op = 0;
        c->acc = 0;
        clear_entry(c);
        return 1;
    }
    return 0;
}

int mos_calc_text(const mos_calc *c, char *out, int cap)
{
    if (c->error) {
        return mos_snprintf(out, (size_t)cap, "ERR");
    }
    return mos_snprintf(out, (size_t)cap, "%s", c->entry);
}

/* -------------------------------------------------------------- stopwatch -- */

void mos_stopwatch_init(mos_stopwatch *sw, u32 now_ms)
{
    sw->start_ms = now_ms;
    sw->base_ms = 0;
    sw->running = 0;
}

void mos_stopwatch_toggle(mos_stopwatch *sw, u32 now_ms)
{
    if (sw->running) {
        sw->base_ms += now_ms - sw->start_ms;
        sw->running = 0;
    } else {
        sw->start_ms = now_ms;
        sw->running = 1;
    }
}

void mos_stopwatch_reset(mos_stopwatch *sw, u32 now_ms)
{
    sw->start_ms = now_ms;
    sw->base_ms = 0;
    sw->running = 0;
}

u32 mos_stopwatch_elapsed(const mos_stopwatch *sw, u32 now_ms)
{
    return sw->base_ms + (sw->running ? now_ms - sw->start_ms : 0u);
}

int mos_stopwatch_text(u32 ms, char *out, int cap)
{
    u32 minutes = ms / 60000u;
    if (minutes > 99u) {
        minutes = 99u;
    }
    const u32 seconds = (ms / 1000u) % 60u;
    const u32 centis = (ms / 10u) % 100u;
    return mos_snprintf(out, (size_t)cap, "%02u:%02u.%02u", (unsigned)minutes,
                        (unsigned)seconds, (unsigned)centis);
}

/* -------------------------------------------------------------- converter -- */

static const char *const k_unit_from[MOS_CONV_MODES] = {"CM", "KG", "C"};
static const char *const k_unit_to[MOS_CONV_MODES] = {"IN", "LB", "F"};

void mos_conv_init(mos_conv *cv)
{
    cv->mode = MOS_CONV_LEN;
    cv->entry[0] = '0';
    cv->entry[1] = '\0';
    cv->len = 1;
}

int mos_conv_input(const mos_conv *cv)
{
    int value = 0;
    for (int i = 0; i < cv->len; i++) {
        value = value * 10 + (cv->entry[i] - '0');
    }
    return value;
}

int mos_conv_key(mos_conv *cv, int key)
{
    if (key == MOS_KEY_LEFT) {
        cv->mode = (cv->mode + MOS_CONV_MODES - 1) % MOS_CONV_MODES;
        return 1;
    }
    if (key == MOS_KEY_RIGHT) {
        cv->mode = (cv->mode + 1) % MOS_CONV_MODES;
        return 1;
    }
    if (key == MOS_KEY_STAR) {
        cv->entry[0] = '0';
        cv->entry[1] = '\0';
        cv->len = 1;
        return 1;
    }
    if (key < MOS_KEY_0 || key > MOS_KEY_9) {
        return 0;
    }
    if (cv->len == 1 && cv->entry[0] == '0') {
        cv->len = 0;
    }
    if (cv->len >= MOS_CONV_DIGITS) {
        return 0;
    }
    cv->entry[cv->len++] = (char)('0' + (key - MOS_KEY_0));
    cv->entry[cv->len] = '\0';
    return 1;
}

int mos_conv_text(const mos_conv *cv, char *from, int from_cap, char *to, int to_cap)
{
    const int mode = cv->mode % MOS_CONV_MODES;
    const int value = mos_conv_input(cv);
    mos_snprintf(from, (size_t)from_cap, "%d %s", value, k_unit_from[mode]);

    if (mode == MOS_CONV_LEN) {
        /* inch = cm / 2.54, kept in hundredths: cm * 10000 / 254 */
        const long hundredths = (long)value * 10000L / 254L;
        mos_snprintf(to, (size_t)to_cap, "%ld.%02ld %s", hundredths / 100,
                     hundredths % 100, k_unit_to[mode]);
    } else if (mode == MOS_CONV_MASS) {
        /* pound = kg * 2.20462, in hundredths: kg * 220462 / 1000 */
        const long hundredths = (long)value * 220462L / 1000L;
        mos_snprintf(to, (size_t)to_cap, "%ld.%02ld %s", hundredths / 100,
                     hundredths % 100, k_unit_to[mode]);
    } else {
        /* f = c * 9 / 5 + 32 */
        const long f = (long)value * 9L / 5L + 32L;
        mos_snprintf(to, (size_t)to_cap, "%ld %s", f, k_unit_to[mode]);
    }
    return 1;
}
