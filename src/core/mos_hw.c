/* MasstelOS - hardware detection manager implementation.
 *
 * Static storage only: one 4-byte record and one description pointer per
 * device, no malloc anywhere (the ARM payload links with -nostdlib). See
 * docs/HARDWARE_DETECTION_DESIGN.md for the state machine this implements.
 */
#include "mos_hw.h"

#include "mos_printf.h"
#include "mos_string.h"

static mos_hw_rec g_rec[MOS_HW_MAX_DEV];
static const mos_hw_desc *g_desc[MOS_HW_MAX_DEV];
static int g_count;
static int g_started;
/* Guards against an observer calling back into the manager. */
static int g_in_notify;

static const mos_platform *g_plat;

static mos_hw_observer g_obs_fn[MOS_HW_MAX_OBS];
static void *g_obs_ctx[MOS_HW_MAX_OBS];

int mos_hw_state_rank(int state)
{
    /* Lower is worse. UNKNOWN sits below DETECTED but above DRIVER_MISSING:
     * "present but no driver" is a fact, "not checked" is the absence of one. */
    switch (state) {
    case MOS_HW_UNAVAILABLE:
        return 0;
    case MOS_HW_ERROR:
        return 1;
    case MOS_HW_INITIALIZATION_FAILED:
        return 2;
    case MOS_HW_DRIVER_MISSING:
        return 3;
    case MOS_HW_UNKNOWN:
        return 4;
    case MOS_HW_DETECTED:
        return 5;
    case MOS_HW_INITIALIZING:
        return 6;
    case MOS_HW_AVAILABLE:
        return 7;
    default:
        return 4;
    }
}

static int index_of(int id)
{
    for (int i = 0; i < g_count; i++) {
        if (g_desc[i] != MOS_NULL && (int)g_desc[i]->id == id) {
            return i;
        }
    }
    return -1;
}

static int move_allowed(int from, int to)
{
    if (from == to) {
        return 1;
    }
    switch (from) {
    case MOS_HW_UNKNOWN:
        return to == MOS_HW_DRIVER_MISSING || to == MOS_HW_UNAVAILABLE || to == MOS_HW_DETECTED;
    case MOS_HW_DETECTED:
        return to == MOS_HW_INITIALIZING || to == MOS_HW_AVAILABLE ||
               to == MOS_HW_INITIALIZATION_FAILED || to == MOS_HW_DRIVER_MISSING;
    case MOS_HW_INITIALIZING:
        return to == MOS_HW_AVAILABLE || to == MOS_HW_INITIALIZATION_FAILED;
    case MOS_HW_AVAILABLE:
        return to == MOS_HW_ERROR || to == MOS_HW_DETECTED;
    case MOS_HW_INITIALIZATION_FAILED:
        return to == MOS_HW_DETECTED;
    case MOS_HW_ERROR:
        return to == MOS_HW_DETECTED;
    case MOS_HW_DRIVER_MISSING:
        return to == MOS_HW_DETECTED;
    default:
        return 0; /* a device that is not on this board cannot come back */
    }
}

/* The one place where a claim is checked against the HAL instead of trusted.
 * A display cannot be AVAILABLE on a platform that has no way to push pixels. */
static int can_reach(int id)
{
    if (id != MOS_DEV_LCD) {
        return 1;
    }
    return g_plat != MOS_NULL && g_plat->panel_present != MOS_NULL;
}

static void notify(int id, int old_state)
{
    if (g_in_notify) {
        return;
    }
    g_in_notify = 1;
    for (int i = 0; i < MOS_HW_MAX_OBS; i++) {
        if (g_obs_fn[i] != MOS_NULL) {
            g_obs_fn[i](id, old_state, g_obs_ctx[i]);
        }
    }
    g_in_notify = 0;
}

static int set_state(int idx, int state, int why, int do_notify)
{
    if (idx < 0 || idx >= g_count) {
        return 0;
    }
    if (state < 0 || state >= MOS_HW_STATE_COUNT || why < 0 || why >= MOS_HW_WHY_COUNT) {
        return 0;
    }

    const int old_state = (int)g_rec[idx].state;
    if (old_state == state) {
        g_rec[idx].why = (u8)why;
        return 1;
    }
    if (!move_allowed(old_state, state)) {
        return 0;
    }
    if (state == MOS_HW_AVAILABLE && !can_reach((int)g_desc[idx]->id)) {
        return 0;
    }

    g_rec[idx].state = (u8)state;
    g_rec[idx].why = (u8)why;
    if (do_notify) {
        notify((int)g_desc[idx]->id, old_state);
    }
    return 1;
}

void mos_hw_reset(void)
{
    for (int i = 0; i < MOS_HW_MAX_DEV; i++) {
        g_rec[i].state = MOS_HW_UNKNOWN;
        g_rec[i].why = MOS_HW_WHY_NO_BOARD_DATA;
        g_rec[i].evidence = MOS_HW_EV_UNKNOWN;
        g_rec[i].reserved = 0;
        g_desc[i] = MOS_NULL;
    }
    for (int i = 0; i < MOS_HW_MAX_OBS; i++) {
        g_obs_fn[i] = MOS_NULL;
        g_obs_ctx[i] = MOS_NULL;
    }
    g_count = 0;
    g_started = 0;
    g_in_notify = 0;
}

int mos_hw_register(const mos_hw_desc *desc)
{
    if (desc == MOS_NULL || g_started) {
        return -1;
    }
    if ((int)desc->id >= MOS_DEV_COUNT || (int)desc->level >= MOS_HW_LEVELS) {
        return -1;
    }
    if ((int)desc->evidence > MOS_HW_EV_ABSENT) {
        return -1;
    }
    if (g_count >= MOS_HW_MAX_DEV) {
        return -1;
    }
    if (index_of((int)desc->id) >= 0) {
        return -1;
    }

    const int idx = g_count++;
    g_desc[idx] = desc;
    g_rec[idx].state = MOS_HW_UNKNOWN;
    g_rec[idx].why = MOS_HW_WHY_NO_BOARD_DATA;
    g_rec[idx].evidence = desc->evidence;
    g_rec[idx].reserved = 0;
    return idx;
}

int mos_hw_start(void)
{
    if (g_started) {
        return 0;
    }
    g_started = 1;
    if (g_count == 0) {
        return 0;
    }

    for (int level = 0; level < MOS_HW_LEVELS; level++) {
        for (int i = 0; i < g_count; i++) {
            const mos_hw_desc *d = g_desc[i];
            if (d == MOS_NULL || (int)d->level != level) {
                continue;
            }
            /* No evidence is not evidence of absence. */
            if (d->evidence == MOS_HW_EV_UNKNOWN) {
                set_state(i, MOS_HW_UNKNOWN, MOS_HW_WHY_NO_BOARD_DATA, 0);
                continue;
            }
            if (d->evidence == MOS_HW_EV_ABSENT) {
                set_state(i, MOS_HW_UNAVAILABLE, MOS_HW_WHY_NOT_ON_BOARD, 1);
                continue;
            }
            if (!d->driver) {
                set_state(i, MOS_HW_DRIVER_MISSING, MOS_HW_WHY_NO_DRIVER, 1);
                continue;
            }

            set_state(i, MOS_HW_DETECTED, MOS_HW_WHY_NONE, 0);
            if (d->init == MOS_NULL) {
                continue; /* bound but not started */
            }
            set_state(i, MOS_HW_INITIALIZING, MOS_HW_WHY_NONE, 0);
            const int rc = d->init();
            if (rc == 0) {
                set_state(i, MOS_HW_AVAILABLE, MOS_HW_WHY_NONE, 1);
            } else {
                const int why =
                    (rc > 0 && rc < MOS_HW_WHY_COUNT) ? rc : (int)MOS_HW_WHY_SELF_TEST_FAILED;
                set_state(i, MOS_HW_INITIALIZATION_FAILED, why, 1);
            }
        }
    }
    return 1;
}

int mos_hw_init(const mos_board *board)
{
    mos_hw_reset();

    if (board != MOS_NULL) {
        if (board->count < 0 || board->count > MOS_HW_MAX_DEV) {
            return -1;
        }
        if (board->count > 0 && board->devices == MOS_NULL) {
            return -1;
        }
        for (int i = 0; i < board->count; i++) {
            if (mos_hw_register(&board->devices[i]) < 0) {
                return -1;
            }
        }
    }

    mos_hw_start();

    int available = 0;
    for (int i = 0; i < g_count; i++) {
        if (g_rec[i].state == MOS_HW_AVAILABLE) {
            available++;
        }
    }
    return available;
}

int mos_hw_count(void)
{
    return g_count;
}

int mos_hw_get_status(int id)
{
    const int idx = index_of(id);
    return idx < 0 ? (int)MOS_HW_UNKNOWN : (int)g_rec[idx].state;
}

int mos_hw_get_reason(int id)
{
    const int idx = index_of(id);
    return idx < 0 ? (int)MOS_HW_WHY_NO_BOARD_DATA : (int)g_rec[idx].why;
}

int mos_hw_is_available(int id)
{
    return mos_hw_get_status(id) == MOS_HW_AVAILABLE;
}

const mos_hw_desc *mos_hw_describe(int id)
{
    const int idx = index_of(id);
    return idx < 0 ? MOS_NULL : g_desc[idx];
}

int mos_hw_set_status(int id, int state, int why)
{
    const int idx = index_of(id);
    if (idx < 0) {
        return 0;
    }
    if (!set_state(idx, state, why, 1)) {
        mos_log("hw: refused %s -> %s\n", g_desc[idx]->name, mos_hw_state_name(state));
        return 0;
    }
    return 1;
}

int mos_hw_fail(int id, int why)
{
    const int failed = mos_hw_get_status(id) == MOS_HW_AVAILABLE ? (int)MOS_HW_ERROR
                                                                : (int)MOS_HW_INITIALIZATION_FAILED;
    return mos_hw_set_status(id, failed, why);
}

int mos_hw_observe(mos_hw_observer fn, void *ctx)
{
    if (fn == MOS_NULL) {
        return -1;
    }
    for (int i = 0; i < MOS_HW_MAX_OBS; i++) {
        if (g_obs_fn[i] == MOS_NULL) {
            g_obs_fn[i] = fn;
            g_obs_ctx[i] = ctx;
            return i;
        }
    }
    return -1;
}

void mos_hw_unobserve(int slot)
{
    if (slot < 0 || slot >= MOS_HW_MAX_OBS) {
        return;
    }
    g_obs_fn[slot] = MOS_NULL;
    g_obs_ctx[slot] = MOS_NULL;
}

int mos_hw_note_platform(const mos_platform *plat)
{
    g_plat = plat;
    return plat != MOS_NULL ? 1 : 0;
}

const mos_platform *mos_hw_platform(void)
{
    return g_plat;
}

const char *mos_hw_state_name(int state)
{
    switch (state) {
    case MOS_HW_UNKNOWN:
        return "UNKNOWN";
    case MOS_HW_DETECTED:
        return "DETECTED";
    case MOS_HW_INITIALIZING:
        return "INITIALIZING";
    case MOS_HW_AVAILABLE:
        return "AVAILABLE";
    case MOS_HW_DRIVER_MISSING:
        return "DRIVER_MISSING";
    case MOS_HW_INITIALIZATION_FAILED:
        return "INITIALIZATION_FAILED";
    case MOS_HW_ERROR:
        return "ERROR";
    case MOS_HW_UNAVAILABLE:
        return "UNAVAILABLE";
    default:
        return "?";
    }
}

const char *mos_hw_state_short(int state)
{
    switch (state) {
    case MOS_HW_UNKNOWN:
        return "NOT CHECKED YET";
    case MOS_HW_DETECTED:
        return "DRIVER NOT STARTED";
    case MOS_HW_INITIALIZING:
        return "STARTING";
    case MOS_HW_AVAILABLE:
        return "READY";
    case MOS_HW_DRIVER_MISSING:
        return "NO DRIVER";
    case MOS_HW_INITIALIZATION_FAILED:
        return "DRIVER FAILED";
    case MOS_HW_ERROR:
        return "DRIVER ERROR";
    case MOS_HW_UNAVAILABLE:
        return "NOT IN THIS DEVICE";
    default:
        return "?";
    }
}

const char *mos_hw_reason_text(int why)
{
    switch (why) {
    case MOS_HW_WHY_NONE:
        return "OK";
    case MOS_HW_WHY_NO_BOARD_DATA:
        return "NOT IN THE BOARD TABLE";
    case MOS_HW_WHY_NOT_ON_BOARD:
        return "THIS DEVICE DOES NOT HAVE IT";
    case MOS_HW_WHY_NO_DRIVER:
        return "NO DRIVER IN THIS BUILD";
    case MOS_HW_WHY_NO_FIRMWARE:
        return "CONTROLLER HAS NO FIRMWARE";
    case MOS_HW_WHY_NO_CHANNEL:
        return "BUS OR CLOCK DRIVER MISSING";
    case MOS_HW_WHY_PROBE_TIMEOUT:
        return "NO ANSWER FROM THE CHIP";
    case MOS_HW_WHY_BUS_ERROR:
        return "BUS ERROR";
    case MOS_HW_WHY_SELF_TEST_FAILED:
        return "SELF TEST FAILED";
    case MOS_HW_WHY_REMOVED:
        return "DEVICE REMOVED";
    default:
        return "?";
    }
}

void mos_hw_log_summary(void)
{
    mos_log("hw: %d device(s), %s\n", g_count, g_started ? "started" : "not started");
    for (int i = 0; i < g_count; i++) {
        const mos_hw_desc *d = g_desc[i];
        mos_log("hw: %s = %s (%s)\n", d->name, mos_hw_state_name((int)g_rec[i].state),
                mos_hw_reason_text((int)g_rec[i].why));
    }
    mos_log("hw: platform panel=%s store=%s\n",
            g_plat != MOS_NULL && g_plat->panel_present != MOS_NULL ? "hook" : "none",
            g_plat != MOS_NULL && g_plat->settings_read != MOS_NULL &&
                    g_plat->settings_write != MOS_NULL
                ? "hook"
                : "none");
}
