/* Francis's OS - Rắn săn mồi (Snake), built into the Games list.
 *
 * The game logic is separate from drawing so it can be tested on its own.
 * The field is MOS_SNAKE_W x MOS_SNAKE_H cells; walls and the snake's own
 * body end the game. Each food adds one point and one cell, and the step
 * gets shorter (MOS_SNAKE_STEP_MS down to MOS_SNAKE_STEP_MIN_MS). */
#ifndef MOS_SNAKE_H_INCLUDED
#define MOS_SNAKE_H_INCLUDED

#include "mos_fb.h"
#include "mos_types.h"

#define MOS_SNAKE_W 19
#define MOS_SNAKE_H 18
#define MOS_SNAKE_CELLS (MOS_SNAKE_W * MOS_SNAKE_H)
#define MOS_SNAKE_STEP_MS 220u
#define MOS_SNAKE_STEP_MIN_MS 90u
#define MOS_SNAKE_STEP_DEC_MS 6u
#define MOS_SNAKE_START_LEN 4

enum { MOS_SNAKE_READY = 0, MOS_SNAKE_RUN, MOS_SNAKE_PAUSE, MOS_SNAKE_OVER, MOS_SNAKE_WON };
enum { MOS_SNAKE_UP = 0, MOS_SNAKE_RIGHT, MOS_SNAKE_DOWN, MOS_SNAKE_LEFT };

typedef struct {
    /* body as a ring: cell i of the snake is at (head - i) mod CELLS */
    u8 bx[MOS_SNAKE_CELLS];
    u8 by[MOS_SNAKE_CELLS];
    int head;
    int len;
    int dir;
    int next_dir;           /* the turn asked for, taken at the next step */
    int queued;             /* a second quick turn, taken one step later; -1 none */
    int food_x, food_y;
    int score;
    int best;
    int state;
    u32 rng;
    u32 step_ms;
    u32 last_step;
} mos_snake;

/* A new game (READY), keeping the best score. seed varies the food. */
void mos_snake_reset(mos_snake *s, u32 seed);
/* A key (MOS_KEY_*). Returns 1 when the state changed. OK / 5 start,
 * pause and resume; arrows and 2/4/6/8 turn (never straight back) and also
 * start or resume. Two quick turns inside one step are both kept, so a
 * U-turn (up, then left) works. */
int mos_snake_key(mos_snake *s, int key, u32 now_ms);
/* Moves the snake when a step is due. Returns 1 when the picture changed. */
int mos_snake_tick(mos_snake *s, u32 now_ms);
/* 1 when (x, y) is part of the snake. */
int mos_snake_occupied(const mos_snake *s, int x, int y);
/* The playfield, inside the rectangle (x, y, w, h). */
void mos_snake_draw(const mos_snake *s, const mos_fb *fb, int x, int y, int w, int h, u16 bg,
                    u16 grid, u16 body, u16 head, u16 food);

#endif /* MOS_SNAKE_H_INCLUDED */
