/* Francis's OS - calendar arithmetic (proleptic Gregorian, 1980..2099). */
#include "mos_time.h"

static int leap(int y)
{
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

static int month_days(int y, int m)
{
    static const u8 k_days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return m == 2 && leap(y) ? 29 : k_days[m - 1];
}

s32 mos_days_since_1980(int year, int month, int day)
{
    if (year < 1980 || year > 2099 || month < 1 || month > 12 || day < 1 ||
        day > month_days(year, month)) {
        return -1;
    }
    s32 days = 0;
    for (int y = 1980; y < year; y++) {
        days += leap(y) ? 366 : 365;
    }
    for (int m = 1; m < month; m++) {
        days += month_days(year, m);
    }
    return days + day - 1;
}

void mos_date_from_days_1980(s32 days, int *year, int *month, int *day)
{
    int y = 1980;
    if (days < 0) {
        days = 0;
    }
    for (;;) {
        const s32 n = leap(y) ? 366 : 365;
        if (days < n) {
            break;
        }
        days -= n;
        y++;
    }
    int m = 1;
    while (days >= month_days(y, m)) {
        days -= month_days(y, m);
        m++;
    }
    *year = y;
    *month = m;
    *day = (int)days + 1;
}

int mos_datetime_valid(const mos_datetime *t)
{
    return t != MOS_NULL && mos_days_since_1980(t->year, t->month, t->day) >= 0 &&
           t->hour >= 0 && t->hour < 24 && t->minute >= 0 && t->minute < 60 && t->second >= 0 &&
           t->second < 60;
}

s32 mos_datetime_minutes(const mos_datetime *t)
{
    if (!mos_datetime_valid(t)) {
        return -1;
    }
    return mos_days_since_1980(t->year, t->month, t->day) * 1440 + t->hour * 60 + t->minute;
}

int mos_datetime_add_seconds(mos_datetime *t, s32 secs)
{
    if (!mos_datetime_valid(t)) {
        return 0;
    }
    s32 days = mos_days_since_1980(t->year, t->month, t->day);
    s32 sod = t->hour * 3600 + t->minute * 60 + t->second + secs % 86400;
    days += secs / 86400;
    while (sod < 0) {
        sod += 86400;
        days--;
    }
    while (sod >= 86400) {
        sod -= 86400;
        days++;
    }
    if (days < 0) {
        days = 0;
        sod = 0;
    }
    mos_date_from_days_1980(days, &t->year, &t->month, &t->day);
    t->hour = (int)(sod / 3600);
    t->minute = (int)(sod / 60 % 60);
    t->second = (int)(sod % 60);
    return 1;
}
