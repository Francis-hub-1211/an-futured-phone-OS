/* MasstelOS - built-in applications.
 *
 * The S60 feature-phone essentials, written for a 240x320 keypad device: an
 * integer calculator, a month calendar, a stopwatch and a unit converter.
 * Everything is integer/fixed-point math (no libm in the freestanding build)
 * and no platform call except the monotonic millisecond clock the stopwatch
 * needs. The screens live in src/ui/shell.c; this file is only the state and
 * the key logic, so the host tests can drive every app.
 */
#ifndef MOS_APPS_H
#define MOS_APPS_H

#include "mos_types.h"

/* Day of week, 0 = Sunday; -1 when the date is out of range. */
int mos_app_weekday(int year, int month, int day);
int mos_app_days_in_month(int year, int month);
int mos_app_is_leap(int year);

/* ------------------------------------------------------------- calculator --
 * Integer-only, like the S60 calculator in "standard" mode: values are typed
 * digit by digit, an operator applies the pending operation, '=' finishes it.
 */
#define MOS_CALC_DIGITS 9

typedef struct {
    char entry[MOS_CALC_DIGITS + 1];
    int len;
    long acc;
    char op;    /* pending '+', '-', '*' or '/'; 0 = none */
    int fresh;  /* the next digit starts a new number */
    int error;  /* divide by zero: show ERR until the next digit */
} mos_calc;

void mos_calc_init(mos_calc *c);
/* Returns 1 when the key did something. 0-9 type a digit, UP/DOWN/LEFT/RIGHT
 * pick +,-,*,/, '#' or OK evaluates, STAR clears the entry. */
int mos_calc_key(mos_calc *c, int key);
int mos_calc_text(const mos_calc *c, char *out, int cap);

/* --------------------------------------------------------------- calendar -- */

typedef struct {
    int year, month, day;
} mos_cal;

void mos_cal_set(mos_cal *cal, int year, int month, int day);
/* Moves the selected day by `days`, crossing months and years. */
void mos_cal_step_days(mos_cal *cal, int days);
int mos_cal_month_text(const mos_cal *cal, char *out, int cap); /* "DEC 2026" */

/* -------------------------------------------------------------- stopwatch -- */

typedef struct {
    u32 start_ms;
    u32 base_ms;
    int running;
} mos_stopwatch;

void mos_stopwatch_init(mos_stopwatch *sw, u32 now_ms);
void mos_stopwatch_toggle(mos_stopwatch *sw, u32 now_ms);
void mos_stopwatch_reset(mos_stopwatch *sw, u32 now_ms);
u32 mos_stopwatch_elapsed(const mos_stopwatch *sw, u32 now_ms);
/* "MM:SS.CC" (minutes stop at 99). */
int mos_stopwatch_text(u32 ms, char *out, int cap);

/* -------------------------------------------------------------- converter --
 * Three fixed pairs, shown as "CM -> IN", "KG -> LB", "C -> F". Values are
 * typed as whole numbers; the result keeps two decimals.
 */
enum { MOS_CONV_LEN = 0, MOS_CONV_MASS, MOS_CONV_TEMP, MOS_CONV_MODES };
#define MOS_CONV_DIGITS 6

typedef struct {
    int mode;
    char entry[MOS_CONV_DIGITS + 1];
    int len;
} mos_conv;

void mos_conv_init(mos_conv *cv);
/* Digits type the value; LEFT/RIGHT change the pair. Returns 1 when handled. */
int mos_conv_key(mos_conv *cv, int key);
/* Writes "25 CM" and "9.84 IN" (or "77 F"). Returns 1, or 0 when empty. */
int mos_conv_text(const mos_conv *cv, char *from, int from_cap, char *to, int to_cap);
int mos_conv_input(const mos_conv *cv);

#endif /* MOS_APPS_H */
