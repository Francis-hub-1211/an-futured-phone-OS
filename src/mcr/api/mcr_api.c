/* MasstelOS - MCR MREApi implementation. */
#include "mcr_api.h"

static mcr_api *g_bound;

mcr_status mcr_api_init(mcr_api *api, mcr_gfx *gfx, mcr_input *input)
{
    if (api == MOS_NULL || gfx == MOS_NULL || input == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    api->gfx = gfx;
    api->input = input;
    api->calls = 0;
    api->refusals = 0;
    api->ready = 1;
    return MCR_OK;
}

void mcr_api_shutdown(mcr_api *api)
{
    if (api == MOS_NULL) {
        return;
    }
    if (g_bound == api) {
        g_bound = MOS_NULL;
    }
    api->ready = 0;
}

int mcr_api_bind(mcr_api *api)
{
    if (api == MOS_NULL || !api->ready) {
        return 0;
    }
    g_bound = api;
    return 1;
}

mcr_api *mcr_api_bound(void)
{
    return g_bound;
}

/* Table of what MCR knows about each name. The "note" text is what appears in
 * the diagnostics dump, so a user can see WHY a function is missing. */
static const mcr_api_entry g_api_table[] = {
    { "vm_graphic_get_screen_width",  "verified signature, returns framebuffer width",  MCR_API_IMPLEMENTED, 1 },
    { "vm_graphic_get_screen_height", "verified signature, returns framebuffer height", MCR_API_IMPLEMENTED, 1 },
    { "vm_graphic_create_layer",      "verified signature, arena-backed layer",          MCR_API_IMPLEMENTED, 1 },
    { "vm_graphic_delete_layer",      "verified signature",                             MCR_API_IMPLEMENTED, 1 },
    { "vm_graphic_flush_layer",       "verified signature (VMINT*, count)",             MCR_API_IMPLEMENTED, 1 },
    { "vm_reg_keyboard_callback",     "verified signature, single handler slot",        MCR_API_IMPLEMENTED, 1 },
    { "vm_file_open",                 "signature verified; UCS-2 path mapping absent",  MCR_API_NOT_IMPLEMENTED, 0 },
    { "vm_file_read",                 "signature verified; needs the file table",       MCR_API_NOT_IMPLEMENTED, 0 },
    { "vm_file_write",                "signature verified; no writable store on HAL",   MCR_API_BLOCKED, 0 },
    { "vm_load_resource",             "name seen in VXP imports, no header found",      MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_audio_play_bytes",          "name seen in VXP imports, no header found",      MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_midi_play_by_bytes",        "name seen in VXP imports, no header found",      MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_timer_create",              "name seen in VXP imports, no header found",      MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_reg_sysevt_callback",       "event loop exists, message set not verified",    MCR_API_INTERFACE_ONLY, 0 },
    /* Every name below was read as a NUL-terminated string in the code blob of
     * Tank City 240x320.vxp (59 distinct names). They are listed so the
     * diagnostics dump can answer "does MCR know this import?" without hiding
     * the ones it cannot run. No prototype is invented: a name alone is not a
     * signature, so the default is UNKNOWN_SIGNATURE. */
    { "vm_app_log", "listed in Tank City imports; no MRE header read yet", MCR_API_INTERFACE_ONLY, 0 },
    { "vm_ascii_to_ucs2", "listed in Tank City imports; no MRE header read yet", MCR_API_NOT_IMPLEMENTED, 0 },
    { "vm_audio_stop", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_calloc", "signature unknown; MCR owns one arena, no per-app malloc", MCR_API_BLOCKED, 0 },
    { "vm_create_timer", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_exit_app", "listed in Tank City imports; no MRE header read yet", MCR_API_INTERFACE_ONLY, 0 },
    { "vm_file_commit", "listed in Tank City imports; no MRE header read yet", MCR_API_NOT_IMPLEMENTED, 0 },
    { "vm_font_set_font_style", "listed in Tank City imports; no MRE header read yet", MCR_API_NOT_IMPLEMENTED, 0 },
    { "vm_free", "signature unknown; MCR owns one arena, no per-app malloc", MCR_API_BLOCKED, 0 },
    { "vm_get_malloc_stat", "listed in Tank City imports; no MRE header read yet", MCR_API_NOT_IMPLEMENTED, 0 },
    { "vm_get_tick_count", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_get_time", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_active_layer", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_blt", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_canvas_set_trans_color", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_create_canvas", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_create_layer_ex", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_draw_image_from_memory", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_fill_rect_ex", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_fill_roundrect_ex", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_get_canvas_buffer", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_get_character_height", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_get_character_width", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_get_img_property", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_get_img_property_ex", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_get_layer_buffer", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_get_pixel", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_get_string_baseline", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_get_string_width", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_line_ex", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_load_image", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_mirror", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_rect_ex", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_release_canvas", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_rotate", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_roundrect_ex", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_set_clip", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_set_font", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_set_pixel", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_set_pixel_ex", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_setcolor", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_graphic_textout_to_layer", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_main", "listed in Tank City imports; no MRE header read yet", MCR_API_INTERFACE_ONLY, 0 },
    { "vm_midi_stop", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 },
    { "vm_realloc", "signature unknown; MCR owns one arena, no per-app malloc", MCR_API_BLOCKED, 0 },
    { "vm_reg_pen_callback", "listed in Tank City imports; no MRE header read yet", MCR_API_INTERFACE_ONLY, 0 },
    { "vm_vibrator_once", "listed in Tank City imports; no MRE header read yet", MCR_API_UNKNOWN_SIGNATURE, 0 }
};

const mcr_api_entry *mcr_api_table(u16 *count)
{
    if (count != MOS_NULL) {
        *count = (u16)MOS_ARRAY_LEN(g_api_table);
    }
    return g_api_table;
}

const char *mcr_api_status_name(int status)
{
    switch (status) {
    case MCR_API_IMPLEMENTED:     return "IMPLEMENTED";
    case MCR_API_PARTIAL:         return "PARTIAL";
    case MCR_API_INTERFACE_ONLY:  return "INTERFACE_ONLY";
    case MCR_API_NOT_IMPLEMENTED: return "NOT_IMPLEMENTED";
    case MCR_API_BLOCKED:         return "BLOCKED";
    case MCR_API_UNKNOWN_SIGNATURE: return "UNKNOWN_SIGNATURE";
    default:                      return "UNKNOWN";
    }
}

u16 mcr_api_implemented_count(void)
{
    u16 i, n = 0;
    for (i = 0; i < (u16)MOS_ARRAY_LEN(g_api_table); i++) {
        if (g_api_table[i].implemented) {
            n++;
        }
    }
    return n;
}

/* ---- exported MRE entry points ------------------------------------------ */

int vm_graphic_get_screen_width(void)
{
    if (g_bound == MOS_NULL || g_bound->gfx == MOS_NULL) {
        return -MCR_ERR_STATE;
    }
    g_bound->calls++;
    return g_bound->gfx->fb->width;
}

int vm_graphic_get_screen_height(void)
{
    if (g_bound == MOS_NULL || g_bound->gfx == MOS_NULL) {
        return -MCR_ERR_STATE;
    }
    g_bound->calls++;
    return g_bound->gfx->fb->height;
}

int vm_graphic_create_layer(int x, int y, int width, int height, int trans_color)
{
    int r;
    if (g_bound == MOS_NULL || g_bound->gfx == MOS_NULL) {
        return -MCR_ERR_STATE;
    }
    g_bound->calls++;
    r = mcr_gfx_create_layer(g_bound->gfx, x, y, width, height, trans_color);
    if (r < 0) {
        g_bound->refusals++;
    }
    return r;   /* handle >= 0, or negative mcr_status */
}

int vm_graphic_delete_layer(int handle)
{
    mcr_status st;
    if (g_bound == MOS_NULL || g_bound->gfx == MOS_NULL) {
        return -MCR_ERR_STATE;
    }
    g_bound->calls++;
    st = mcr_gfx_delete_layer(g_bound->gfx, handle);
    if (st != MCR_OK) {
        g_bound->refusals++;
        return -(int)st;
    }
    return 0;   /* VM_GDI_SUCCEED */
}

int vm_graphic_flush_layer(int *layer_handles, int count)
{
    mcr_status st;
    if (g_bound == MOS_NULL || g_bound->gfx == MOS_NULL) {
        return -MCR_ERR_STATE;
    }
    g_bound->calls++;
    st = mcr_gfx_flush(g_bound->gfx, layer_handles, count);
    if (st != MCR_OK) {
        g_bound->refusals++;
        return -(int)st;
    }
    return 0;
}

void vm_reg_keyboard_callback(mcr_key_handler handler)
{
    if (g_bound == MOS_NULL || g_bound->input == MOS_NULL) {
        return;
    }
    g_bound->calls++;
    mcr_input_set_handler(g_bound->input, handler);
}
