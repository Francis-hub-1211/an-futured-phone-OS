/* Francis's OS - matrix keypad driver (hardware independent part).
 *
 * The driver scans a row x column matrix through a backend, debounces every
 * key, and turns state changes into DOWN / UP / REPEAT events carrying both the
 * raw Unisoc key code and the OS key (MOS_KEY_*).
 *
 *   backend   reads the raw matrix: one byte per row, bit c = column c pressed.
 *             The TA-1272 register backend does not exist yet (KPD controller
 *             base UNKNOWN, see docs/hardware/TA1272_DRIVER_RESEARCH.md); tests
 *             and emulators plug in a mock.
 *   layout    row/col -> Unisoc key code, e.g. ta1272_keymap from the stock
 *             firmware (STRONGLY_SUPPORTED).
 *   mapping   Unisoc code -> MOS_KEY_* (mos_kpd_unisoc_to_mos).
 *
 * Freestanding: no libc, no allocation; all state lives in mos_kpd.
 */
#ifndef MOS_KPD_H
#define MOS_KPD_H

#include "mos_types.h"

#define MOS_KPD_MAX_ROWS 8
#define MOS_KPD_MAX_COLS 8
#define MOS_KPD_QUEUE 16
/* Code stored in a layout cell that has no key wired. */
#define MOS_KPD_NO_KEY 0xFFFFu

enum { MOS_KPD_DOWN = 1, MOS_KPD_UP = 2, MOS_KPD_REPEAT = 3 };

enum {
    MOS_KPD_OK = 0,
    MOS_KPD_ERR_ARG = -1,
    MOS_KPD_ERR_BUS = -2 /* backend read failed */
};

typedef struct {
    int rows;
    int cols;
    int stride;       /* codes per row in `codes` (>= cols) */
    const u16 *codes; /* rows * stride Unisoc key codes */
} mos_kpd_layout;

typedef struct {
    /* Fill rows[0..rows-1]; bit c set = key at (row, c) is down. Return 0 on
     * success, nonzero on a bus error. */
    int (*read)(void *ctx, u8 *rows, int count);
    void *ctx;
} mos_kpd_backend;

typedef struct {
    u8 action;  /* MOS_KPD_DOWN / UP / REPEAT */
    u8 row;
    u8 col;
    u16 code;   /* Unisoc key code from the layout */
    int key;    /* MOS_KEY_*, MOS_KEY_NONE when the code has no mapping */
} mos_kpd_event;

/* Matrix state for a controller that reports presses and releases as events
 * and scans by itself (the UMS9117's). A key tapped and let go between two
 * reads, while the OS was drawing, would never show in the state; here a
 * press stays visible for `hold` reads, enough for the debounce above it, and
 * a release that came earlier takes effect after them. */
typedef struct {
    u8 down[MOS_KPD_MAX_ROWS];
    u8 released[MOS_KPD_MAX_ROWS];  /* let go already, still shown */
    u8 hold[MOS_KPD_MAX_ROWS][MOS_KPD_MAX_COLS];
} mos_kpd_latch;

void mos_kpd_latch_event(mos_kpd_latch *l, int row, int col, int pressed, int hold);
/* Copies the state to rows[0..count-1]; counts one read. */
void mos_kpd_latch_read(mos_kpd_latch *l, u8 *rows, int count);

typedef struct {
    mos_kpd_layout layout;
    mos_kpd_backend backend;
    int debounce;        /* consecutive equal scans before a change is accepted */
    u32 repeat_delay;    /* ms held before the first REPEAT, 0 = no repeat */
    u32 repeat_rate;     /* ms between REPEATs */
    u8 stable[MOS_KPD_MAX_ROWS];  /* debounced state */
    u8 count[MOS_KPD_MAX_ROWS][MOS_KPD_MAX_COLS]; /* scans the raw state differed */
    u32 next_repeat[MOS_KPD_MAX_ROWS][MOS_KPD_MAX_COLS];
    mos_kpd_event queue[MOS_KPD_QUEUE];
    int head;
    int tail;
    u32 dropped;         /* events lost to a full queue */
    u32 bus_errors;
    u32 scans;
} mos_kpd;

/* Unisoc key code (as in the stock keymap) -> MOS_KEY_*. MOS_KEY_NONE for a
 * code the OS does not use. */
int mos_kpd_unisoc_to_mos(u16 code);

/* Validates the layout (rows/cols within limits, stride >= cols) and clears
 * all state. debounce < 1 is taken as 1. Returns MOS_KPD_OK or ERR_ARG. */
int mos_kpd_init(mos_kpd *k, const mos_kpd_layout *layout, const mos_kpd_backend *backend,
                 int debounce, u32 repeat_delay_ms, u32 repeat_rate_ms);

/* One scan: read the matrix, debounce, queue events. Returns the number of
 * events queued, or ERR_BUS (state unchanged) / ERR_ARG. */
int mos_kpd_scan(mos_kpd *k, u32 now_ms);

/* Pops the oldest event. Returns 1 when one was returned, 0 when empty. */
int mos_kpd_next(mos_kpd *k, mos_kpd_event *out);

/* 1 when the debounced state has the key at (row, col) down. */
int mos_kpd_is_down(const mos_kpd *k, int row, int col);

#endif /* MOS_KPD_H */
