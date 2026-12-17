/* Francis's OS - display strings in Vietnamese.
 *
 * The settings model and its tests keep short English keys ("WALLPAPER",
 * "ON", "DUSK"); the screens show the Vietnamese text for the same key. Keys
 * stay stable, so the blob, the tests and the logs do not change when a
 * translation does. Unknown keys come back unchanged.
 */
#ifndef MOS_I18N_H
#define MOS_I18N_H

const char *mos_tr(const char *key);

/* "Thứ Năm" style weekday (0 = Sunday) and "CN".."T7" column initials. */
const char *mos_tr_weekday(int wd);
const char *mos_tr_weekday_short(int wd);

#endif /* MOS_I18N_H */
