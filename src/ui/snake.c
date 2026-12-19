/* Francis's OS - Rắn săn mồi (see mos_snake.h). */
#include "mos_snake.h"
#include "mos_platform.h"
#include "mos_text.h"

static u32 rnd(mos_snake *s)
{
    s->rng = s->rng * 1103515245u + 12345u;
    return s->rng >> 8;
}

int mos_snake_occupied(const mos_snake *s, int x, int y)
{
    for (int i = 0; i < s->len; i++) {
        const int k = (s->head - i + MOS_SNAKE_CELLS) % MOS_SNAKE_CELLS;
        if (s->bx[k] == x && s->by[k] == y) {
            return 1;
        }
    }
    return 0;
}

/* Food on a free cell, chosen uniformly; 0 when the field is full. */
static int place_food(mos_snake *s)
{
    const int free_cells = MOS_SNAKE_CELLS - s->len;
    if (free_cells <= 0) {
        return 0;
    }
    int n = (int)(rnd(s) % (u32)free_cells);
    for (int y = 0; y < MOS_SNAKE_H; y++) {
        for (int x = 0; x < MOS_SNAKE_W; x++) {
            if (mos_snake_occupied(s, x, y)) {
                continue;
            }
            if (n-- == 0) {
                s->food_x = x;
                s->food_y = y;
                return 1;
            }
        }
    }
    return 0;
}

void mos_snake_reset(mos_snake *s, u32 seed)
{
    const int best = s->best;
    for (int i = 0; i < MOS_SNAKE_CELLS; i++) {
        s->bx[i] = 0;
        s->by[i] = 0;
    }
    s->best = best;
    s->rng = seed ? seed : 0x5eedu;
    s->len = MOS_SNAKE_START_LEN;
    s->head = MOS_SNAKE_START_LEN - 1;
    /* lying in the middle row, heading right */
    const int y = MOS_SNAKE_H / 2;
    for (int i = 0; i < MOS_SNAKE_START_LEN; i++) {
        s->bx[i] = (u8)(MOS_SNAKE_W / 2 - MOS_SNAKE_START_LEN + 1 + i);
        s->by[i] = (u8)y;
    }
    s->dir = MOS_SNAKE_RIGHT;
    s->next_dir = MOS_SNAKE_RIGHT;
    s->queued = -1;
    s->score = 0;
    s->state = MOS_SNAKE_READY;
    s->step_ms = MOS_SNAKE_STEP_MS;
    s->last_step = 0;
    place_food(s);
}

/* READY or PAUSE -> RUN. The first start of a game mixes the time into the
 * seed so the food differs from one game to the next. */
static void start(mos_snake *s, u32 now_ms)
{
    if (s->state == MOS_SNAKE_READY) {
        s->rng ^= now_ms * 2654435761u;
        place_food(s);
    }
    s->state = MOS_SNAKE_RUN;
    s->last_step = now_ms;  /* no jump for the time spent waiting */
}

int mos_snake_key(mos_snake *s, int key, u32 now_ms)
{
    int want = -1;
    switch (key) {
    case MOS_KEY_UP:
    case MOS_KEY_2:
        want = MOS_SNAKE_UP;
        break;
    case MOS_KEY_RIGHT:
    case MOS_KEY_6:
        want = MOS_SNAKE_RIGHT;
        break;
    case MOS_KEY_DOWN:
    case MOS_KEY_8:
        want = MOS_SNAKE_DOWN;
        break;
    case MOS_KEY_LEFT:
    case MOS_KEY_4:
        want = MOS_SNAKE_LEFT;
        break;
    case MOS_KEY_OK:
    case MOS_KEY_5:
        if (s->state == MOS_SNAKE_RUN) {
            s->state = MOS_SNAKE_PAUSE;
        } else if (s->state == MOS_SNAKE_OVER || s->state == MOS_SNAKE_WON) {
            mos_snake_reset(s, s->rng ^ now_ms);
            s->state = MOS_SNAKE_RUN;
            s->last_step = now_ms;
        } else {
            start(s, now_ms);
        }
        return 1;
    default:
        return 0;
    }
    int changed = 0;
    if (s->state == MOS_SNAKE_READY || s->state == MOS_SNAKE_PAUSE) {
        start(s, now_ms);   /* a direction key also starts / resumes */
        changed = 1;
    }
    if (s->state != MOS_SNAKE_RUN) {
        return changed;
    }
    if (s->next_dir == s->dir) {
        if ((want + 2) % 4 != s->dir) {   /* never straight back into the neck */
            s->next_dir = want;
        }
    } else if (want != s->next_dir && (want + 2) % 4 != s->next_dir) {
        s->queued = want;                 /* the second half of a quick U-turn */
    }
    return changed;
}

static void step(mos_snake *s)
{
    s->dir = s->next_dir;
    if (s->queued >= 0) {
        s->next_dir = s->queued;
        s->queued = -1;
    }
    const int hk = s->head;
    int x = s->bx[hk];
    int y = s->by[hk];
    switch (s->dir) {
    case MOS_SNAKE_UP:
        y--;
        break;
    case MOS_SNAKE_RIGHT:
        x++;
        break;
    case MOS_SNAKE_DOWN:
        y++;
        break;
    default:
        x--;
        break;
    }
    if (x < 0 || y < 0 || x >= MOS_SNAKE_W || y >= MOS_SNAKE_H) {
        s->state = MOS_SNAKE_OVER;
        return;
    }
    const int eats = x == s->food_x && y == s->food_y;
    /* Moving into the tail's cell is fine when the tail moves away. */
    const int tail = (s->head - s->len + 1 + MOS_SNAKE_CELLS) % MOS_SNAKE_CELLS;
    const int into_tail = !eats && s->bx[tail] == x && s->by[tail] == y;
    if (!into_tail && mos_snake_occupied(s, x, y)) {
        s->state = MOS_SNAKE_OVER;
        return;
    }
    s->head = (s->head + 1) % MOS_SNAKE_CELLS;
    s->bx[s->head] = (u8)x;
    s->by[s->head] = (u8)y;
    if (eats) {
        s->len++;
        s->score++;
        if (s->score > s->best) {
            s->best = s->score;
        }
        if (s->step_ms > MOS_SNAKE_STEP_MIN_MS + MOS_SNAKE_STEP_DEC_MS) {
            s->step_ms -= MOS_SNAKE_STEP_DEC_MS;
        } else {
            s->step_ms = MOS_SNAKE_STEP_MIN_MS;
        }
        if (!place_food(s)) {
            s->state = MOS_SNAKE_WON;
        }
    }
}

int mos_snake_tick(mos_snake *s, u32 now_ms)
{
    if (s->state != MOS_SNAKE_RUN) {
        return 0;
    }
    const u32 since = now_ms - s->last_step;
    if (since < s->step_ms) {
        return 0;
    }
    /* One step per tick; after a long gap (a slow frame) do not race ahead. */
    s->last_step = since > 4u * s->step_ms ? now_ms : s->last_step + s->step_ms;
    step(s);
    return 1;
}

void mos_snake_draw(const mos_snake *s, const mos_fb *fb, int x, int y, int w, int h, u16 bg,
                    u16 grid, u16 body, u16 head, u16 food)
{
    const int cw = w / MOS_SNAKE_W;
    const int ch = h / MOS_SNAKE_H;
    const int c = cw < ch ? cw : ch;
    const int ox = x + (w - c * MOS_SNAKE_W) / 2;
    const int oy = y + (h - c * MOS_SNAKE_H) / 2;
    mos_fb_round(fb, ox - 3, oy - 3, c * MOS_SNAKE_W + 6, c * MOS_SNAKE_H + 6, 6, grid, 256);
    mos_fb_fill(fb, ox, oy, c * MOS_SNAKE_W, c * MOS_SNAKE_H, bg);
    /* food: a round berry */
    mos_fb_disc(fb, ox + s->food_x * c + c / 2, oy + s->food_y * c + c / 2, c / 2 - 1, food, 256);
    for (int i = s->len - 1; i >= 0; i--) {
        const int k = (s->head - i + MOS_SNAKE_CELLS) % MOS_SNAKE_CELLS;
        const int px = ox + s->bx[k] * c;
        const int py = oy + s->by[k] * c;
        mos_fb_round(fb, px + 1, py + 1, c - 2, c - 2, 3, i == 0 ? head : body, 256);
    }
}
