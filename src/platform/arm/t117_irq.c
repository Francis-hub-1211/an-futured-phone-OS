/* Francis's OS - UMS9117 interrupts: vectors, GIC-400, tick timer, idle, and
 * the report of a CPU fault. See mos_t117.h.
 *
 * Facts and their sources:
 *   - GIC-400 at 0x12001000 / 0x12002000: FPLinux's ums9117.dtsi, and read on
 *     a Nokia 215 4G by FP_Symbian's probes (symprobe: GICD_IIDR 0100143b,
 *     160 lines, off after loading, code runs in the secure world).
 *   - "pike2" timer at 0x40050000, 32,768 Hz, GIC interrupt 60; its clock
 *     gates are off after loading, and touching it then is a data abort:
 *     FPLinux mach-ums9117, and FP_Symbian symtick, which took 99 interrupts
 *     in a second at 100 Hz on that phone.
 *   - The Cortex-A7's Generic Timer does not count on that phone (CNTFRQ 0,
 *     CNTPCT stays 0), so nothing here uses it.
 * Those projects' code is not copied. Evidence for this driver: CODE
 * IMPLEMENTED, run in emulation (tools/t117_emu.py).
 */
#include "mos_platform.h"
#include "mos_string.h"
#include "mos_t117.h"
#include "t117_regs.h"

#define GICD(x) MEM4(0x12001000u + (x))
#define GICC(x) MEM4(0x12002000u + (x))
#define GIC_LINES 160u

#define PIKE2(x) MEM4(0x40050000u + (x))
#define PIKE2_LOAD 0x00u
#define PIKE2_CTL 0x10u             /* bit 0 periodic, bit 1 on */
#define PIKE2_INT 0x14u             /* bit 0 enable, bit 3 clear */
#define PIKE2_ID 60u

/* r0-r12, sp, lr of the code that failed (vectors.S). */
u32 g_t117_fault[15];
volatile u32 g_t117_probe;          /* 1 probing, 2 the probe read aborted */
u32 g_t117_fault_stack[1024] __attribute__((aligned(8)));
__asm__(".global g_t117_fault_stack_top\n"
        ".set g_t117_fault_stack_top, g_t117_fault_stack + 4096\n");

extern const u32 t117_vectors[];

static volatile u32 g_ticks;
static u32 g_users;                 /* TICK_* now wanting the tick */
static u32 g_period;                /* of the running timer, 0 = stopped */
static void (*g_audio_tick)(void);
static u32 g_stray;                 /* interrupts nobody asked for */

static void irq_on(void) { __asm__ volatile("cpsie i" ::: "memory"); }
static void irq_off(void) { __asm__ volatile("cpsid i" ::: "memory"); }
static void barrier(void) { __asm__ volatile("dsb\n\tisb" ::: "memory"); }

void t117_vectors_install(void)
{
    u32 sctlr;
    __asm__ volatile("mcr p15, 0, %0, c12, c0, 0" ::"r"((u32)(uintptr_t)t117_vectors)); /* VBAR */
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
    /* vectors at VBAR, no vectored interrupts, exceptions little-endian ARM */
    sctlr &= ~(1u << 13 | 1u << 24 | 1u << 25 | 1u << 30);
    __asm__ volatile("mcr p15, 0, %0, c1, c0, 0" ::"r"(sctlr) : "memory");
    barrier();
}

int t117_probe_read(u32 addr, u32 *value)
{
    g_t117_probe = 1;
    barrier();
    const u32 v = MEM4(addr);
    barrier();
    const int ok = g_t117_probe == 1;
    g_t117_probe = 0;
    if (ok) {
        *value = v;
    }
    return ok ? 0 : -1;
}

/* ----------------------------------------------------------------- tick -- */

void t117_irq_dispatch(void)
{
    const u32 iar = GICC(0x00cu);
    const u32 id = iar & 0x3ffu;
    if (id >= 1020u) {
        return;                     /* gone already */
    }
    if (id == PIKE2_ID) {
        PIKE2(PIKE2_INT) = 1u << 3 | 1u;
        g_ticks++;
        if (g_audio_tick != MOS_NULL) {
            g_audio_tick();
        }
    } else if (id < GIC_LINES) {
        GICD(0x180u + id / 32u * 4u) = 1u << (id % 32u);    /* off for good */
        g_stray++;
    }
    barrier();
    GICC(0x010u) = iar;
}

static void gic_open(void)
{
    GICD(0x000u) = 0;
    GICC(0x000u) = 0;
    for (u32 i = 0; i < GIC_LINES / 32u; i++) {
        GICD(0x180u + i * 4u) = 0xffffffffu;    /* nothing enabled */
        GICD(0x280u + i * 4u) = 0xffffffffu;    /* nothing pending */
        GICD(0x080u + i * 4u) = 0;              /* group 0: IRQ to the secure world */
    }
    MEM1(0x12001400u + PIKE2_ID) = 0xa0u;       /* priority */
    MEM1(0x12001800u + PIKE2_ID) = 1u;          /* to this CPU */
    GICD(0x100u + PIKE2_ID / 32u * 4u) = 1u << (PIKE2_ID % 32u);
    GICC(0x004u) = 0xf0u;                       /* let every priority through */
    GICC(0x008u) = 0;
    GICC(0x000u) = 1u;                          /* group 0, as IRQ and not FIQ */
    GICD(0x000u) = 1u;
    barrier();
}

static void tick_stop(void)
{
    irq_off();
    if (g_period != 0) {
        PIKE2(PIKE2_CTL) &= ~3u;
        PIKE2(PIKE2_INT) = 1u << 3;
        GICC(0x000u) = 0;
        GICD(0x000u) = 0;
        barrier();
    }
    g_period = 0;
}

static int tick_start(u32 period)
{
    if (g_period == period) {
        return 0;
    }
    tick_stop();
    /* its clocks first: without them the timer's registers do not answer */
    APB_CR(0x1000u) = 1u << 11 | 1u << 10;
    APB_CR(0x1010u) = 1u << 4 | 1u << 3;
    APB_CR(0x1134u) = 1u << 11;
    u32 v;
    if (t117_probe_read(0x40050000u + PIKE2_CTL, &v) != 0) {
        return -1;
    }
    PIKE2(PIKE2_CTL) = v & ~3u;
    PIKE2(PIKE2_INT) = 1u << 3;
    PIKE2(PIKE2_LOAD) = period;
    PIKE2(PIKE2_INT) = 1u;
    gic_open();
    g_period = period;
    PIKE2(PIKE2_CTL) |= 3u;
    irq_on();
    return 0;
}

/* 32,768 Hz units: 2 ms for sound (the FIFO holds 6.7 ms), 10 ms to wake the
 * main loop. */
#define PERIOD_AUDIO 66u
#define PERIOD_IDLE 328u

static int tick_apply(void)
{
    if (g_users & T117_TICK_AUDIO) {
        return tick_start(PERIOD_AUDIO);
    }
    if (g_users & T117_TICK_IDLE) {
        return tick_start(PERIOD_IDLE);
    }
    tick_stop();
    return 0;
}

int t117_tick_use(u32 user, int on, void (*audio_tick)(void))
{
    irq_off();
    if (user == T117_TICK_AUDIO) {
        g_audio_tick = on ? audio_tick : MOS_NULL;
    }
    g_users = on ? g_users | user : g_users & ~user;
    if (tick_apply() != 0) {
        g_users &= ~user;
        if (user == T117_TICK_AUDIO) {
            g_audio_tick = MOS_NULL;
        }
        return -1;
    }
    if (!on) {
        if (g_period != 0) {
            irq_on();
        }
        return 0;
    }
    irq_on();
    /* proof that interrupts arrive, before anything relies on them */
    const u32 n = g_ticks, t0 = t117_millis();
    while (g_ticks - n < 2u) {
        if (t117_millis() - t0 > 60u) {
            g_users &= ~user;
            if (user == T117_TICK_AUDIO) {
                g_audio_tick = MOS_NULL;
            }
            (void)tick_apply();
            return -2;
        }
    }
    return 0;
}

u32 t117_ticks(void) { return g_ticks; }
u32 t117_stray_irqs(void) { return g_stray; }

void t117_idle(void)
{
    if (g_period != 0) {
        __asm__ volatile("dsb\n\twfi" ::: "memory");    /* the next tick wakes it */
    }
}

/* ---------------------------------------------------------------- fault -- */

static void (*g_fault_fn)(const t117_fault_info *);

void t117_on_fault(void (*fn)(const t117_fault_info *)) { g_fault_fn = fn; }

__attribute__((noreturn)) void t117_fault(u32 kind, u32 pc, u32 spsr)
{
    static volatile int nested;
    irq_off();
    if (nested++ == 0 && g_fault_fn != MOS_NULL) {
        t117_fault_info f;
        f.kind = kind;
        f.pc = pc;
        f.cpsr = spsr;
        f.regs = g_t117_fault;
        __asm__ volatile("mrc p15, 0, %0, c5, c0, 0" : "=r"(f.status));      /* DFSR */
        __asm__ volatile("mrc p15, 0, %0, c6, c0, 0" : "=r"(f.address));     /* DFAR */
        if (kind == 3u) {
            __asm__ volatile("mrc p15, 0, %0, c5, c0, 1" : "=r"(f.status));  /* IFSR */
            f.address = pc;
        }
        g_fault_fn(&f);
    }
    for (;;) {
        __asm__ volatile("wfi");
    }
}
