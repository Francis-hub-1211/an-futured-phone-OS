/* MasstelOS - MCR core: status text, format names, profiles. */
#include "mcr.h"

const char *mcr_status_text(mcr_status st)
{
    switch (st) {
    case MCR_OK:               return "OK";
    case MCR_ERR_ARG:          return "BAD ARGUMENT";
    case MCR_ERR_NO_MEM:       return "OUT OF MEMORY";
    case MCR_ERR_IO:           return "IO ERROR";
    case MCR_ERR_FORMAT:       return "BAD FILE FORMAT";
    case MCR_ERR_RANGE:        return "OFFSET OUT OF RANGE";
    case MCR_ERR_STATE:        return "WRONG STATE";
    case MCR_ERR_UNSUPPORTED:  return "NOT SUPPORTED";
    case MCR_ERR_BUSY:         return "SLOT BUSY";
    case MCR_ERR_LIMIT:        return "LIMIT REACHED";
    case MCR_ERR_LEAK:         return "MEMORY LEAK";
    case MCR_ERR_CRASH:        return "APP CRASHED";
    default:                   return "UNKNOWN ERROR";
    }
}

const char *mcr_format_name(mcr_format f)
{
    switch (f) {
    case MCR_FMT_ELF_VXP:    return "ELF-VXP";
    case MCR_FMT_ELF_OTHER:  return "ELF-OTHER";
    case MCR_FMT_RAW_UNKNOWN:return "RAW-UNKNOWN";
    default:                 return "UNKNOWN";
    }
}

const char *mcr_arch_name(mcr_arch a)
{
    switch (a) {
    case MCR_ARCH_ARM:   return "ARM";
    case MCR_ARCH_THUMB: return "THUMB";
    default:             return "UNKNOWN";
    }
}

/* Profile numbers. They are budgets for MCR only, never for the whole phone:
 * the kernel, HAL, driver stack, framebuffer (153,600 B) and the OS UI are
 * outside every number below. See docs/mcr/MCR_MEMORY_BUDGET.md.
 *
 * 48 MB: one full-screen layer, no double buffer, no optional cache.
 * 64 MB: one full-screen layer plus one smaller layer and a small cache.
 * HOST:  development only; RAM numbers here are not phone numbers.
 */
static const mcr_profile g_profile_48mb = {
    .name = "48MB",
    .app_ram_cap = 1024u * 1024u,
    .arena_bytes = 512u * 1024u,
    .pool_slot_bytes = 16u * 1024u,
    .pool_slots = 24,
    .gfx_max_layers = 2,
    .gfx_pixel_budget = 240u * 320u,
    .res_chunk = 512,
    .allow_double_buffer = 0,
    .cache_enabled = 0,
    .log_level = 1,
    .reserved = 0
};

static const mcr_profile g_profile_64mb = {
    .name = "64MB",
    .app_ram_cap = 2048u * 1024u,
    .arena_bytes = 1024u * 1024u,
    .pool_slot_bytes = 24u * 1024u,
    .pool_slots = 32,
    .gfx_max_layers = 3,
    .gfx_pixel_budget = 240u * 320u * 2u,
    .res_chunk = 1024,
    .allow_double_buffer = 1,
    .cache_enabled = 1,
    .log_level = 1,
    .reserved = 0
};

static const mcr_profile g_profile_host = {
    .name = "HOST",
    .app_ram_cap = 8u * 1024u * 1024u,
    .arena_bytes = 4u * 1024u * 1024u,
    .pool_slot_bytes = 64u * 1024u,
    .pool_slots = 48,
    .gfx_max_layers = 4,
    .gfx_pixel_budget = 240u * 320u * 3u,
    .res_chunk = 4096,
    .allow_double_buffer = 1,
    .cache_enabled = 1,
    .log_level = 3,
    .reserved = 0
};

const mcr_profile *mcr_profile_get(int id)
{
    switch (id) {
    case MCR_PROFILE_48MB: return &g_profile_48mb;
    case MCR_PROFILE_64MB: return &g_profile_64mb;
    case MCR_PROFILE_HOST: return &g_profile_host;
    default:               return MOS_NULL;
    }
}
