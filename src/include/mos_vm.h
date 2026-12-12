/* MasstelOS - tiny int-only JVM (CLDC-shaped subset).
 *
 * This is the seed of the Java layer, not a finished CLDC/MIDP implementation.
 * It runs real class files with: integer/static methods, control flow, recursion,
 * static fields, invokestatic into both loaded classes and C natives. Objects,
 * arrays, exceptions, strings and longs/floats are not implemented yet.
 *
 * Why a subset first: the phone has no MMU isolation and a payload cannot
 * recover from a runaway allocator. Running pre-verified integer code is the
 * part that can be made safe and tested; the MIDP class library is the part
 * that takes a real port (the small class-file VM in src/jvm).
 */
#ifndef MOS_VM_H
#define MOS_VM_H

#include "mos_classfile.h"
#include "mos_types.h"

#define MOS_VM_MAX_CLASSES 8
#define MOS_VM_MAX_FRAMES 24
#define MOS_VM_STACK_MAX 64
#define MOS_VM_LOCALS_MAX 64
#define MOS_VM_MAX_NATIVES 32
#define MOS_VM_MAX_STATICS 48
#define MOS_VM_NAME_MAX 64

enum {
    MOS_VM_OK = 0,
    MOS_VM_ERR_NO_METHOD,
    MOS_VM_ERR_BAD_OPCODE,
    MOS_VM_ERR_TRUNCATED_CODE,
    MOS_VM_ERR_STACK_OVERFLOW,
    MOS_VM_ERR_STACK_UNDERFLOW,
    MOS_VM_ERR_BAD_LOCAL,
    MOS_VM_ERR_DEPTH,
    MOS_VM_ERR_DIVIDE_BY_ZERO,
    MOS_VM_ERR_STATIC_TABLE_FULL,
    MOS_VM_ERR_BAD_CONSTANT,
    MOS_VM_ERR_NO_NATIVE,
    MOS_VM_ERR_NATIVE_FAILED,
    MOS_VM_ERR_UNSUPPORTED,
    MOS_VM_ERR_CLASS_TABLE_FULL
};

typedef struct mos_vm mos_vm;
typedef s32 (*mos_native_fn)(mos_vm *vm, const s32 *args, int nargs);

typedef struct {
    const char *class_name;   /* e.g. "mos/native" */
    const char *method_name;  /* e.g. "fillRect" */
    const char *descriptor;   /* e.g. "(IIIII)V" */
    mos_native_fn fn;
    u8 has_result;
    u8 nargs;                 /* int argument count, must match descriptor */
} mos_native;

typedef struct {
    char class_name[MOS_VM_NAME_MAX];
    char field_name[MOS_VM_NAME_MAX];
    s32 value;
} mos_static_field;

struct mos_vm {
    mos_class *classes[MOS_VM_MAX_CLASSES];
    int class_count;
    const mos_native *natives;
    int native_count;
    mos_static_field statics[MOS_VM_MAX_STATICS];
    int static_count;
    int depth;
    int error;
    u32 rand_state;
};

void mos_vm_init(mos_vm *vm);
int mos_vm_add_class(mos_vm *vm, mos_class *cls);
void mos_vm_set_natives(mos_vm *vm, const mos_native *natives, int count);

/* Calls `class_name.method(descriptor)` with `nargs` integer arguments.
 * Returns the int result (0 for void). Check vm->error afterwards. */
s32 mos_vm_call_static(mos_vm *vm, const char *class_name, const char *method,
                       const char *descriptor, const s32 *args, int nargs);

const char *mos_vm_error_text(int code);
u32 mos_vm_rand(mos_vm *vm);

#endif /* MOS_VM_H */
