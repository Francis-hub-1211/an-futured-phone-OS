/* Guest workload for tools/mrebench: one frame of a typical feature-phone
 * game, written the way MRE games draw - the game's own code writes every
 * pixel of a 240x320 RGB565 layer through plain loads and stores.
 *
 * Built twice by tools/mrebench.sh: for ARMv5TE (ARM and Thumb) as the code
 * the interpreter runs, and natively into the benchmark as the reference
 * answer. Freestanding, no libc; division/memcpy come from
 * tests/mcr/armprog/rt.c on the guest side.
 */
typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef unsigned char u8;

#define NOINLINE __attribute__((noinline))
#define W 240
#define H 320
#define TS 16
#define MAP_W (W / TS)
#define MAP_H (H / TS)
#define NENT 48
#define SPR 16
#define TRANS 0xF81Fu

typedef struct {
    s32 x, y;     /* 16.16 fixed point */
    s32 vx, vy;
    u16 hits;
    u8 kind;
    u8 alive;
} ent;

static ent g_ent[NENT];
static u16 g_tile[8][TS * TS];
static u16 g_spr[4][SPR * SPR];
static u8 g_map[MAP_W * MAP_H];
static u32 g_rng;
static u32 g_score;

static NOINLINE u32 rnd(void)
{
    g_rng = g_rng * 1103515245u + 12345u;
    return g_rng >> 8;
}

static u16 rgb(u32 r, u32 g, u32 b)
{
    return (u16)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

u32 game_init(u32 seed)
{
    u32 t, i;
    g_rng = seed;
    g_score = 0;
    for (t = 0; t < 8; t++) {
        for (i = 0; i < TS * TS; i++) {
            const u32 x = i % TS, y = i / TS;
            g_tile[t][i] = rgb(32 * t + 4 * x, 8 * y + 3 * t, 160 - 12 * t + ((x ^ y) & 7));
        }
    }
    for (t = 0; t < 4; t++) {
        for (i = 0; i < SPR * SPR; i++) {
            const s32 x = (s32)(i % SPR) - 8, y = (s32)(i / SPR) - 8;
            /* a disc with a dark rim; outside it is the transparent colour */
            const s32 d = x * x + y * y;
            g_spr[t][i] = d > 56 ? (u16)TRANS : (d > 40 ? rgb(20, 20, 30) : rgb(200, 60 * t, 255 - 50 * t));
        }
    }
    for (i = 0; i < MAP_W * MAP_H; i++) {
        g_map[i] = (u8)(rnd() & 7);
    }
    for (i = 0; i < NENT; i++) {
        g_ent[i].x = (s32)(rnd() % (W - SPR)) << 16;
        g_ent[i].y = (s32)(rnd() % (H - SPR)) << 16;
        g_ent[i].vx = (s32)(rnd() % 0x30000u) - 0x18000;
        g_ent[i].vy = (s32)(rnd() % 0x30000u) - 0x18000;
        g_ent[i].kind = (u8)(i & 3);
        g_ent[i].alive = 1;
        g_ent[i].hits = 0;
    }
    return g_rng;
}

/* Background: every screen pixel copied from its tile (76,800 halfwords). */
static NOINLINE void draw_map(u16 *fb, u32 scroll)
{
    u32 ty, tx, y, x;
    for (ty = 0; ty < MAP_H; ty++) {
        for (tx = 0; tx < MAP_W; tx++) {
            const u16 *src = g_tile[g_map[ty * MAP_W + ((tx + scroll) % MAP_W)]];
            u16 *dst = fb + ty * TS * W + tx * TS;
            for (y = 0; y < TS; y++) {
                for (x = 0; x < TS; x++) {
                    dst[x] = src[x];
                }
                src += TS;
                dst += W;
            }
        }
    }
}

static NOINLINE void update(void)
{
    u32 i, j;
    for (i = 0; i < NENT; i++) {
        ent *e = &g_ent[i];
        e->x += e->vx;
        e->y += e->vy;
        if (e->x < 0 || e->x > ((W - SPR) << 16)) {
            e->vx = -e->vx;
            e->x += e->vx;
        }
        if (e->y < 0 || e->y > ((H - SPR) << 16)) {
            e->vy = -e->vy;
            e->y += e->vy;
        }
    }
    /* pairwise overlap, the usual brute force on a phone */
    for (i = 0; i < NENT; i++) {
        for (j = i + 1; j < NENT; j++) {
            const s32 dx = (g_ent[i].x - g_ent[j].x) >> 16;
            const s32 dy = (g_ent[i].y - g_ent[j].y) >> 16;
            if (dx > -SPR && dx < SPR && dy > -SPR && dy < SPR) {
                g_ent[i].hits++;
                g_ent[j].hits++;
                g_score += (u32)(g_ent[i].kind + g_ent[j].kind + 1);
            }
        }
    }
}

static NOINLINE void draw_sprites(u16 *fb)
{
    u32 i, y, x;
    for (i = 0; i < NENT; i++) {
        const u16 *src = g_spr[g_ent[i].kind];
        u16 *dst = fb + (g_ent[i].y >> 16) * W + (g_ent[i].x >> 16);
        for (y = 0; y < SPR; y++) {
            for (x = 0; x < SPR; x++) {
                const u16 c = src[x];
                if (c != TRANS) {
                    dst[x] = c;
                }
            }
            src += SPR;
            dst += W;
        }
    }
}

/* Score in 7-segment-ish blocks: small rectangles, divides and modulo. */
static NOINLINE void draw_hud(u16 *fb)
{
    u32 v = g_score, d, k, y, x;
    for (d = 0; d < 6; d++) {
        const u32 digit = v % 10u;
        v /= 10u;
        for (k = 0; k <= digit; k++) {
            u16 *p = fb + 4 * W + (W - 12 - 10 * d) + (k & 1) * 3;
            for (y = 0; y < 3; y++) {
                for (x = 0; x < 3; x++) {
                    p[(k >> 1) * 3 * W + y * W + x] = 0xFFFFu;
                }
            }
        }
    }
}

u32 game_frame(u16 *fb, u32 frame)
{
    u32 sum = 0, i;
    draw_map(fb, frame / 4u);
    update();
    draw_sprites(fb);
    draw_hud(fb);
    for (i = 0; i < W * H; i += 97) {
        sum = (sum << 5) + sum + fb[i];
    }
    return sum ^ g_score;
}
