/* Francis's OS - MRE imports for phone services the OS does not have yet.
 *
 * Found by running open-source MRE apps (BitcoinMRE, RDZDX's Nokia S30+ tools,
 * see docs/mcr/MRE_ELF_AND_COMPAT.md): before these rows the calls were
 * "unanswered" and returned an invented 0. Every answer below follows the
 * prototype and return values in the MRE SDK headers (vmstdlib.h, vmio.h,
 * vmgraph.h, vmsim.h, vmsms.h, vmpromng.h, vmcamera.h, vmeditor.h), and says
 * the truth about this OS: no camera, no SIM/SMS stack, no browser, no
 * system file selector or text editor screen yet, one app at a time. An app
 * that checks the result then takes its own "not available" path instead of
 * waiting for a callback that never comes.
 *
 * Two are real implementations: vm_get_filename (string work) and
 * vm_graphic_get_layer_count (the runtime's layer table).
 */
#include "mre_internal.h"

/* vmstdlib.h: void vm_get_filename(VMWSTR path, VMWSTR filename);
 * UCS-2 in and out: the part after the last '\' or '/'. */
u32 mre_h_get_filename(mre_runtime *rt, const u32 *a)
{
    u32 i, start = 0, n = 0;
    u8 raw[2];
    if (a[0] == 0 || a[1] == 0) {
        return 0;
    }
    for (i = 0; i < 1024u; i++) {
        u32 c;
        if (!mcr_arm_read_bytes(&rt->cpu, a[0] + i * 2u, raw, 2)) {
            return 0;
        }
        c = (u32)raw[0] | ((u32)raw[1] << 8);
        if (c == 0) {
            break;
        }
        if (c == '\\' || c == '/') {
            start = i + 1u;
        }
        n = i + 1u;
    }
    for (i = start; i <= n; i++) {     /* copies the terminator too */
        if (!mcr_arm_read_bytes(&rt->cpu, a[0] + i * 2u, raw, 2)) {
            return 0;
        }
        if (i == n) {
            raw[0] = raw[1] = 0;
        }
        if (!mcr_arm_write_bytes(&rt->cpu, a[1] + (i - start) * 2u, raw, 2)) {
            return 0;
        }
    }
    return 0;
}

/* vmgraph.h: VMINT vm_graphic_get_layer_count(void); layers in use. */
u32 mre_h_layer_count(mre_runtime *rt, const u32 *a)
{
    u32 i, n = 0;
    (void)a;
    for (i = 0; i < MRE_MAX_LAYERS; i++) {
        n += rt->gfx.layer[i].used ? 1u : 0u;
    }
    return n;
}

/* Answers that are constants. */
#define VM_SELECTOR_ERR_NOT_SUPPORT ((u32)-2)  /* vmio.h vm_selector_error_t */
#define VM_SIM_NO 0u                           /* vmsim.h */
#define VM_PMNG_PROCESS_NO_EXISTS ((u32)-1)    /* vmpromng.h */
#define VM_PMNG_NO_OP_IN_STATUS ((u32)-2)      /* vmpromng.h */
#define VM_BROWSER_NOT_SUPPORTED ((u32)-2)     /* vmio.h vm_start_native_browser */
#define VM_CAM_ERR_INVALID_CAM_HANDLE ((u32)-4) /* vmcamera.h */
#define VM_CAM_ERR_UNSUPPORT_OPERATION ((u32)-5)

u32 mre_h_selector_run(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return VM_SELECTOR_ERR_NOT_SUPPORT; }
/* vm_input_text/2/3: "<0 : If failed" to open the editor screen. */
u32 mre_h_input_text(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return (u32)-1; }
/* vm_input_set_editor_title: FALSE, there is no editor screen to title. */
u32 mre_h_editor_title(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return 0; }
u32 mre_h_sim_count(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return VM_SIM_NO; }
/* vm_sms_get_box_size: no SMS store, so every box holds 0 messages. */
u32 mre_h_sms_box_size(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return 0; }
/* vm_pmng_set_bg: the OS keeps one app in the foreground, so the request is
 * not done; VM_PMNG_NO_OP_IN_STATUS is the only "not done" code it lists. */
u32 mre_h_pmng_set_bg(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return VM_PMNG_NO_OP_IN_STATUS; }
u32 mre_h_pmng_property(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return VM_PMNG_PROCESS_NO_EXISTS; }
/* vm_start_app (void): starting a second app is not supported; no effect. */
u32 mre_h_start_app(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return 0; }
u32 mre_h_browser(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return VM_BROWSER_NOT_SUPPORTED; }
/* vm_create_camera_instance: no camera; the handle is left untouched. */
u32 mre_h_cam_create(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return VM_CAM_ERR_UNSUPPORT_OPERATION; }
/* any other vm_camera_*: there is never a valid handle */
u32 mre_h_cam_other(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return VM_CAM_ERR_INVALID_CAM_HANDLE; }
/* vm_editor_create: NULL = failed to create the editor (vmeditor.h). */
u32 mre_h_editor_create(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return 0; }
/* vm_editor_* setters are void; called with the NULL handle they do nothing.
 * vm_editor_get_softkey_height: no editor, no editor soft-key bar: 0. */
u32 mre_h_editor_void(mre_runtime *rt, const u32 *a) { (void)rt; (void)a; return 0; }
