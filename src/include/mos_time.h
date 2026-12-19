/* Francis's OS - calendar arithmetic shared by drivers and the shell. */
#ifndef MOS_TIME_H
#define MOS_TIME_H

#include "mos_types.h"

typedef struct {
    int year, month, day;       /* 1980..2099, 1..12, 1..31 */
    int hour, minute, second;
} mos_datetime;

/* Days from 1980-01-01 (day 0) to the given date; -1 when out of range or
 * not a real date. */
s32 mos_days_since_1980(int year, int month, int day);
/* The reverse, for days >= 0. */
void mos_date_from_days_1980(s32 days, int *year, int *month, int *day);
/* 1 when every field is in range (year 1980..2099). */
int mos_datetime_valid(const mos_datetime *t);
/* Minutes since 1980-01-01 00:00, for comparing moments; -1 when invalid. */
s32 mos_datetime_minutes(const mos_datetime *t);
/* Seconds since 1980-01-01 00:00 (fits in u32 until 2116); adds secs (may be
 * negative) and writes the result back. Returns 0 when t was invalid. */
int mos_datetime_add_seconds(mos_datetime *t, s32 secs);

#endif /* MOS_TIME_H */
