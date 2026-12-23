/* Francis's OS - what the OS remembers in small hidden files on the memory
 * card, since nothing is ever written to the phone's flash:
 *
 *   MOS_SD_STATE     the alarm, the Snake record and the sound volume (this
 *                    file's format). The shell keeps it on every platform with
 *                    a card.
 *   MOS_SD_SETTINGS  the unchanged 29-byte Settings blob (mos_settings.h), for
 *                    a platform with no store of its own: the phone plugs
 *                    mos_card_settings_read / _write into mos_platform while a
 *                    card is mounted.
 *
 * Like the game shortcuts, both belong to the card and leave with it. A file
 * is written only when its content changes, and through mos_fat_write a power
 * cut leaves the old content or the new one.
 */
#ifndef MOS_STORE_H
#define MOS_STORE_H

#include "mos_types.h"

#define MOS_SD_STATE ".state"
#define MOS_SD_SETTINGS ".settings"

typedef struct {
    int alarm_on;
    int alarm_hour, alarm_minute;
    int snake_best;
    int volume;                 /* 0..9, mos_audio_level */
} mos_state;

/* "MSTA", version 2, alarm on / hour / minute, record (16 bits), volume,
 * CRC-16 of all before it; numbers little endian. Version 1 had no volume
 * (12 bytes) and is still read: the volume in *s then stays. A new layout
 * gets a new version, never a new meaning for an old one. */
#define MOS_STATE_LEN 13
#define MOS_STATE_LEN_V1 12
void mos_state_encode(const mos_state *s, u8 out[MOS_STATE_LEN]);
/* 1 when intact and every value is in range; on 0 *s is untouched. */
int mos_state_decode(mos_state *s, const u8 *src, int len);

/* Load returns 1 when the card holds a valid state. Save returns 1 when the
 * card holds it afterwards. */
int mos_state_load(mos_state *s);
int mos_state_save(const mos_state *s);

/* The mos_platform settings hooks on the card (0 when there is none). */
int mos_card_settings_read(u8 *dst, int cap);
int mos_card_settings_write(const u8 *src, int len);

#endif /* MOS_STORE_H */
