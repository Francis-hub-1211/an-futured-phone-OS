/* Francis's OS - small hidden files on the memory card (see mos_store.h). */
#include "mos_store.h"

#include "mos_sd.h"
#include "mos_settings.h"
#include "mos_snake.h"
#include "mos_string.h"

#define SMALL_MAX 32

/* The whole of a small file; its size, or 0 when it is missing, empty, larger
 * than cap or unreadable. */
static int read_small(const char *name, u8 *dst, int cap)
{
    u32 size = 0;
    if (!mos_sd_find(name, &size) || size == 0 || size > (u32)cap) {
        return 0;
    }
    return mos_sd_read(name, 0, dst, size) == (int)size ? (int)size : 0;
}

/* Writes a small file unless the card already holds exactly this. */
static int write_small(const char *name, const u8 *src, int len)
{
    u8 now[SMALL_MAX];
    if (read_small(name, now, (int)sizeof(now)) == len &&
        mos_memcmp(now, src, (size_t)len) == 0) {
        return 1;
    }
    return mos_sd_write(name, src, (u32)len) == 0;
}

/* CRC-16/CCITT-FALSE: polynomial 0x1021, start 0xffff. */
static u32 crc16(const u8 *p, int n)
{
    u32 crc = 0xffffu;
    while (n--) {
        crc ^= (u32)*p++ << 8;
        for (int i = 0; i < 8; i++) {
            crc = crc & 0x8000u ? (crc << 1 ^ 0x1021u) & 0xffffu : crc << 1;
        }
    }
    return crc;
}

void mos_state_encode(const mos_state *s, u8 out[MOS_STATE_LEN])
{
    out[0] = 'M';
    out[1] = 'S';
    out[2] = 'T';
    out[3] = 'A';
    out[4] = 2;
    out[5] = s->alarm_on ? 1 : 0;
    out[6] = (u8)s->alarm_hour;
    out[7] = (u8)s->alarm_minute;
    out[8] = (u8)s->snake_best;
    out[9] = (u8)(s->snake_best >> 8);
    out[10] = (u8)s->volume;
    const u32 crc = crc16(out, 11);
    out[11] = (u8)crc;
    out[12] = (u8)(crc >> 8);
}

int mos_state_decode(mos_state *s, const u8 *src, int len)
{
    if (s == MOS_NULL || src == MOS_NULL || len < MOS_STATE_LEN_V1 || src[0] != 'M' ||
        src[1] != 'S' || src[2] != 'T' || src[3] != 'A' ||
        !((src[4] == 1 && len == MOS_STATE_LEN_V1) || (src[4] == 2 && len == MOS_STATE_LEN))) {
        return 0;
    }
    const int volume = src[4] == 2 ? src[10] : s->volume;
    const int best = src[8] | src[9] << 8;
    if (crc16(src, len - 2) != ((u32)src[len - 2] | (u32)src[len - 1] << 8) || src[5] > 1 ||
        src[6] > 23 || src[7] > 59 || best > MOS_SNAKE_CELLS || volume > 9) {
        return 0;
    }
    s->alarm_on = src[5];
    s->alarm_hour = src[6];
    s->alarm_minute = src[7];
    s->snake_best = best;
    s->volume = volume;
    return 1;
}

int mos_state_load(mos_state *s)
{
    u8 b[MOS_STATE_LEN];
    return mos_state_decode(s, b, read_small(MOS_SD_STATE, b, (int)sizeof(b)));
}

int mos_state_save(const mos_state *s)
{
    u8 b[MOS_STATE_LEN];
    mos_state_encode(s, b);
    return write_small(MOS_SD_STATE, b, (int)sizeof(b));
}

int mos_card_settings_read(u8 *dst, int cap)
{
    return dst != MOS_NULL ? read_small(MOS_SD_SETTINGS, dst, cap) : 0;
}

int mos_card_settings_write(const u8 *src, int len)
{
    if (src == MOS_NULL || len <= 0 || len > SMALL_MAX) {
        return 0;
    }
    return write_small(MOS_SD_SETTINGS, src, len) ? len : 0;
}
