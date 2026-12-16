#include "mos_game.h"

#include "mos_classfile.h"
#include "mos_natives.h"
#include "mos_platform.h"
#include "mos_string.h"
#include "mos_vm.h"

static const char *g_last_vm_error = "ok";

const char *mos_game_last_vm_error(void)
{
    return g_last_vm_error;
}

static void set_err(char *err, size_t cap, const char *msg)
{
    if (err != MOS_NULL && cap > 0) {
        mos_strlcpy(err, msg, cap);
    }
}

int mos_game_run_blob(const u8 *blob, u32 size, mos_fb *fb, char *err, size_t err_cap)
{
    static mos_class cls;
    static mos_vm vm;
    char parse_error[64];

    g_last_vm_error = "ok";
    if (err != MOS_NULL && err_cap > 0) {
        err[0] = '\0';
    }
    mos_natives_reset();
    mos_natives_set_fb(fb);

    if (!mos_class_parse(&cls, blob, size, parse_error, sizeof(parse_error))) {
        mos_log("game: %s\n", parse_error);
        set_err(err, err_cap, parse_error);
        return MOS_GAME_ERR_CLASS;
    }
    mos_log("game: class %s (%u methods, major %u)\n", cls.this_name,
            (unsigned)cls.method_count, (unsigned)cls.major);

    int entry = mos_class_find_method(&cls, "run", "()I");
    const int is_void_main = entry < 0;
    if (entry < 0) {
        entry = mos_class_find_method(&cls, "main", "()V");
    }
    if (entry < 0) {
        /* Real J2ME games ship a MIDlet: the lifecycle entry is startApp() and
         * the class extends javax/microedition/midlet/MIDlet. Report that gap by
         * name instead of a bare "no entry point". */
        const int is_midlet =
            (cls.super_name != MOS_NULL &&
             mos_strcmp(cls.super_name, "javax/microedition/midlet/MIDlet") == 0) ||
            mos_class_find_method(&cls, "startApp", "()V") >= 0;
        if (is_midlet) {
            mos_log("game: %s is a MIDlet (startApp), needs the MIDP class library\n",
                    cls.this_name);
            set_err(err, err_cap, "MIDlet: needs the MIDP class library (startApp)");
            return MOS_GAME_ERR_ENTRY;
        }
        set_err(err, err_cap, "no run()I or main()V entry point");
        return MOS_GAME_ERR_ENTRY;
    }

    mos_vm_init(&vm);
    int native_count = 0;
    /* Two statements on purpose: C leaves argument evaluation order
     * unspecified, so reading native_count in the same call as the
     * function that fills it gave 0 under GCC (right-to-left). */
    const mos_native *natives = mos_natives_table(&native_count);
    mos_vm_set_natives(&vm, natives, native_count);
    if (!mos_vm_add_class(&vm, &cls)) {
        g_last_vm_error = mos_vm_error_text(vm.error);
        set_err(err, err_cap, g_last_vm_error);
        return MOS_GAME_ERR_VM;
    }

    const char *method = is_void_main ? "main" : "run";
    const char *desc = is_void_main ? "()V" : "()I";
    const s32 result = mos_vm_call_static(&vm, cls.this_name, method, desc, MOS_NULL, 0);
    if (vm.error != MOS_VM_OK) {
        g_last_vm_error = mos_vm_error_text(vm.error);
        mos_log("game: fault: %s\n", g_last_vm_error);
        set_err(err, err_cap, g_last_vm_error);
        return MOS_GAME_ERR_VM;
    }
    if (!is_void_main) {
        mos_log("game: run() = %d\n", (int)result);
    }
    if (mos_natives_exit_requested()) {
        return MOS_GAME_ERR_EXIT;
    }
    return MOS_GAME_OK;
}
