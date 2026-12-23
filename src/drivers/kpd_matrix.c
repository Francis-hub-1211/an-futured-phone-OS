#include "mos_kpd.h"

#include "mos_platform.h"
#include "mos_string.h"

/* Unisoc key codes as they appear in the TA-1272 stock keymap (see
 * src/board/ta1272_hw_extracted.h). The mapping to OS keys is a design choice
 * of this OS, recorded in docs/hardware/TA1272_DRIVER_RESEARCH.md:
 *
 *   LSOFT 0x08 -> SOFT_LEFT     RSOFT 0x09 -> SOFT_RIGHT (the shell's Back)
 *   DIAL  0x01 -> OK            the stock matrix has no centre/select code, so
 *                               the green key is the select key until a
 *                               centre key is found on the device
 *   arrows, 0-9, *, # -> the matching MOS keys
 */
int mos_kpd_unisoc_to_mos(u16 code)
{
    if (code >= 0x30 && code <= 0x39) {
        return MOS_KEY_0 + (code - 0x30);
    }
    switch (code) {
    case 0x01:
        return MOS_KEY_OK;
    case 0x04:
        return MOS_KEY_UP;
    case 0x05:
        return MOS_KEY_DOWN;
    case 0x06:
        return MOS_KEY_LEFT;
    case 0x07:
        return MOS_KEY_RIGHT;
    case 0x08:
        return MOS_KEY_SOFT_LEFT;
    case 0x09:
        return MOS_KEY_SOFT_RIGHT;
    case 0x23:
        return MOS_KEY_HASH;
    case 0x2A:
        return MOS_KEY_STAR;
    default:
        return MOS_KEY_NONE;
    }
}

void mos_kpd_latch_event(mos_kpd_latch *l, int row, int col, int pressed, int hold)
{
    if (l == MOS_NULL || row < 0 || row >= MOS_KPD_MAX_ROWS || col < 0 ||
        col >= MOS_KPD_MAX_COLS) {
        return;
    }
    const u8 bit = (u8)(1u << col);
    if (pressed) {
        l->down[row] |= bit;
        l->released[row] &= (u8)~bit;
        l->hold[row][col] = (u8)(hold < 0 ? 0 : hold > 255 ? 255 : hold);
    } else if (l->hold[row][col] != 0) {
        l->released[row] |= bit;
    } else {
        l->down[row] &= (u8)~bit;
    }
}

void mos_kpd_latch_read(mos_kpd_latch *l, u8 *rows, int count)
{
    for (int r = 0; r < count; r++) {
        rows[r] = r < MOS_KPD_MAX_ROWS ? l->down[r] : 0;
    }
    for (int r = 0; r < MOS_KPD_MAX_ROWS; r++) {
        for (int c = 0; c < MOS_KPD_MAX_COLS; c++) {
            const u8 bit = (u8)(1u << c);
            if (l->hold[r][c] != 0 && --l->hold[r][c] == 0 && (l->released[r] & bit)) {
                l->released[r] &= (u8)~bit;
                l->down[r] &= (u8)~bit;
            }
        }
    }
}

int mos_kpd_init(mos_kpd *k, const mos_kpd_layout *layout, const mos_kpd_backend *backend,
                 int debounce, u32 repeat_delay_ms, u32 repeat_rate_ms)
{
    if (k == MOS_NULL || layout == MOS_NULL || layout->codes == MOS_NULL) {
        return MOS_KPD_ERR_ARG;
    }
    if (layout->rows < 1 || layout->rows > MOS_KPD_MAX_ROWS || layout->cols < 1 ||
        layout->cols > MOS_KPD_MAX_COLS || layout->stride < layout->cols) {
        return MOS_KPD_ERR_ARG;
    }
    mos_memset(k, 0, sizeof(*k));
    k->layout = *layout;
    if (backend != MOS_NULL) {
        k->backend = *backend;
    }
    k->debounce = debounce < 1 ? 1 : debounce;
    k->repeat_delay = repeat_delay_ms;
    k->repeat_rate = repeat_rate_ms == 0 ? 1 : repeat_rate_ms;
    return MOS_KPD_OK;
}

static int push(mos_kpd *k, int action, int row, int col)
{
    const int next = (k->head + 1) % MOS_KPD_QUEUE;
    if (next == k->tail) {
        k->dropped++;
        return 0;
    }
    mos_kpd_event *e = &k->queue[k->head];
    e->action = (u8)action;
    e->row = (u8)row;
    e->col = (u8)col;
    e->code = k->layout.codes[row * k->layout.stride + col];
    e->key = mos_kpd_unisoc_to_mos(e->code);
    k->head = next;
    return 1;
}

int mos_kpd_scan(mos_kpd *k, u32 now_ms)
{
    if (k == MOS_NULL || k->backend.read == MOS_NULL) {
        return MOS_KPD_ERR_ARG;
    }
    u8 raw[MOS_KPD_MAX_ROWS];
    mos_memset(raw, 0, sizeof(raw));
    if (k->backend.read(k->backend.ctx, raw, k->layout.rows) != 0) {
        k->bus_errors++;
        return MOS_KPD_ERR_BUS;
    }
    k->scans++;

    int queued = 0;
    for (int r = 0; r < k->layout.rows; r++) {
        for (int c = 0; c < k->layout.cols; c++) {
            const u16 code = k->layout.codes[r * k->layout.stride + c];
            if (code == MOS_KPD_NO_KEY) {
                continue; /* nothing wired here: ignore noise on that line */
            }
            const u8 bit = (u8)(1u << c);
            const int now_down = (raw[r] & bit) != 0;
            const int was_down = (k->stable[r] & bit) != 0;
            if (now_down != was_down) {
                if (++k->count[r][c] >= k->debounce) {
                    k->count[r][c] = 0;
                    if (now_down) {
                        k->stable[r] |= bit;
                        k->next_repeat[r][c] = now_ms + k->repeat_delay;
                        queued += push(k, MOS_KPD_DOWN, r, c);
                    } else {
                        k->stable[r] &= (u8)~bit;
                        queued += push(k, MOS_KPD_UP, r, c);
                    }
                }
                continue;
            }
            k->count[r][c] = 0; /* a bounce back resets the count */
            if (was_down && k->repeat_delay != 0 && (s32)(now_ms - k->next_repeat[r][c]) >= 0) {
                k->next_repeat[r][c] = now_ms + k->repeat_rate;
                queued += push(k, MOS_KPD_REPEAT, r, c);
            }
        }
    }
    return queued;
}

int mos_kpd_next(mos_kpd *k, mos_kpd_event *out)
{
    if (k == MOS_NULL || out == MOS_NULL || k->tail == k->head) {
        return 0;
    }
    *out = k->queue[k->tail];
    k->tail = (k->tail + 1) % MOS_KPD_QUEUE;
    return 1;
}

int mos_kpd_is_down(const mos_kpd *k, int row, int col)
{
    if (k == MOS_NULL || row < 0 || row >= k->layout.rows || col < 0 || col >= k->layout.cols) {
        return 0;
    }
    return (k->stable[row] >> col) & 1;
}
