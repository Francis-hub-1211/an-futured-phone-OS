#include "mos_vm.h"

#include "mos_platform.h"
#include "mos_string.h"

typedef struct {
    const mos_class *cls;
    const mos_method *method;
    const u8 *code;
    u32 pc;
    u32 op_pc;
    u32 code_len;
    s32 stack[MOS_VM_STACK_MAX];
    int sp;
    s32 locals[MOS_VM_LOCALS_MAX];
} frame_t;

/* Opcode values are the JVM spec ones; only the ones listed are accepted. */
enum {
    OP_NOP = 0x00,
    OP_ACONST_NULL = 0x01,
    OP_ICONST_M1 = 0x02,
    OP_ICONST_0 = 0x03,
    OP_ICONST_1 = 0x04,
    OP_ICONST_2 = 0x05,
    OP_ICONST_3 = 0x06,
    OP_ICONST_4 = 0x07,
    OP_ICONST_5 = 0x08,
    OP_BIPUSH = 0x10,
    OP_SIPUSH = 0x11,
    OP_LDC = 0x12,
    OP_LDC_W = 0x13,
    OP_ILOAD = 0x15,
    OP_ILOAD_0 = 0x1a,
    OP_ILOAD_1 = 0x1b,
    OP_ILOAD_2 = 0x1c,
    OP_ILOAD_3 = 0x1d,
    OP_ISTORE = 0x36,
    OP_ISTORE_0 = 0x3b,
    OP_ISTORE_1 = 0x3c,
    OP_ISTORE_2 = 0x3d,
    OP_ISTORE_3 = 0x3e,
    OP_POP = 0x57,
    OP_DUP = 0x59,
    OP_IADD = 0x60,
    OP_ISUB = 0x64,
    OP_IMUL = 0x68,
    OP_IDIV = 0x6c,
    OP_IREM = 0x70,
    OP_INEG = 0x74,
    OP_ISHL = 0x78,
    OP_ISHR = 0x7a,
    OP_IUSHR = 0x7c,
    OP_IAND = 0x7e,
    OP_IOR = 0x80,
    OP_IXOR = 0x82,
    OP_IINC = 0x84,
    OP_IFEQ = 0x99,
    OP_IFNE = 0x9a,
    OP_IFLT = 0x9b,
    OP_IFGE = 0x9c,
    OP_IFGT = 0x9d,
    OP_IFLE = 0x9e,
    OP_IF_ICMPEQ = 0x9f,
    OP_IF_ICMPNE = 0xa0,
    OP_IF_ICMPLT = 0xa1,
    OP_IF_ICMPGE = 0xa2,
    OP_IF_ICMPGT = 0xa3,
    OP_IF_ICMPLE = 0xa4,
    OP_GOTO = 0xa7,
    OP_IRETURN = 0xac,
    OP_RETURN = 0xb1,
    OP_GETSTATIC = 0xb2,
    OP_PUTSTATIC = 0xb3,
    OP_INVOKESTATIC = 0xb8
};

static const char *const g_error_text[] = {
    "ok",
    "method not found",
    "bad opcode",
    "truncated bytecode",
    "operand stack overflow",
    "operand stack underflow",
    "local index out of range",
    "call depth exceeded",
    "divide by zero",
    "static field table full",
    "bad constant pool reference",
    "native not found",
    "native failed",
    "unsupported feature",
    "class table full",
};

const char *mos_vm_error_text(int code)
{
    if (code < 0 || code >= (int)MOS_ARRAY_LEN(g_error_text)) {
        return "unknown error";
    }
    return g_error_text[code];
}

void mos_vm_init(mos_vm *vm)
{
    mos_memset(vm, 0, sizeof(*vm));
    vm->error = MOS_VM_OK;
    vm->rand_state = 0x2545F491u;
}

int mos_vm_add_class(mos_vm *vm, mos_class *cls)
{
    if (vm->class_count >= MOS_VM_MAX_CLASSES) {
        vm->error = MOS_VM_ERR_CLASS_TABLE_FULL;
        return 0;
    }
    vm->classes[vm->class_count++] = cls;
    return 1;
}

void mos_vm_set_natives(mos_vm *vm, const mos_native *natives, int count)
{
    vm->natives = natives;
    vm->native_count = count;
}

u32 mos_vm_rand(mos_vm *vm)
{
    /* xorshift32: good enough for a game's screen shake, and deterministic so
     * tests can assert exact values. */
    u32 x = vm->rand_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    vm->rand_state = x;
    return x;
}

static mos_class *find_class(mos_vm *vm, const char *name)
{
    for (int i = 0; i < vm->class_count; i++) {
        if (mos_strcmp(vm->classes[i]->this_name, name) == 0) {
            return vm->classes[i];
        }
    }
    return MOS_NULL;
}

static const mos_native *find_native(mos_vm *vm, const char *cls, const char *name, const char *desc)
{
    for (int i = 0; i < vm->native_count; i++) {
        const mos_native *n = &vm->natives[i];
        if (mos_strcmp(n->class_name, cls) == 0 && mos_strcmp(n->method_name, name) == 0 &&
            mos_strcmp(n->descriptor, desc) == 0) {
            return n;
        }
    }
    return MOS_NULL;
}

static mos_static_field *static_slot(mos_vm *vm, const char *cls, const char *name, int create)
{
    for (int i = 0; i < vm->static_count; i++) {
        mos_static_field *f = &vm->statics[i];
        if (mos_strcmp(f->class_name, cls) == 0 && mos_strcmp(f->field_name, name) == 0) {
            return f;
        }
    }
    if (!create) {
        return MOS_NULL;
    }
    if (vm->static_count >= MOS_VM_MAX_STATICS) {
        vm->error = MOS_VM_ERR_STATIC_TABLE_FULL;
        return MOS_NULL;
    }
    mos_static_field *f = &vm->statics[vm->static_count++];
    mos_memset(f, 0, sizeof(*f));
    mos_strlcpy(f->class_name, cls, MOS_VM_NAME_MAX);
    mos_strlcpy(f->field_name, name, MOS_VM_NAME_MAX);
    return f;
}

/* Resolves a Methodref/Fieldref constant into class name + member name + desc. */
static int resolve_ref(mos_vm *vm, const mos_class *cls, u16 cp_index, const char **out_class,
                       const char **out_name, const char **out_desc)
{
    if (cp_index == 0 || cp_index >= cls->cp_count) {
        vm->error = MOS_VM_ERR_BAD_CONSTANT;
        return 0;
    }
    const mos_cp_entry *ref = &cls->cp[cp_index];
#ifdef MOS_VM_DEBUG_REFS
    mos_log("ref[%u] tag=%u a=%u b=%u\n", (unsigned)cp_index, (unsigned)ref->tag,
            (unsigned)ref->a, (unsigned)ref->b);
#endif
    if (ref->tag != MOS_CP_METHODREF && ref->tag != MOS_CP_FIELDREF &&
        ref->tag != MOS_CP_INTERFACE_METHODREF) {
        vm->error = MOS_VM_ERR_BAD_CONSTANT;
        return 0;
    }
    const char *class_name = mos_class_name_by_index(cls, ref->a);
    if (class_name == MOS_NULL || ref->b == 0 || ref->b >= cls->cp_count) {
        vm->error = MOS_VM_ERR_BAD_CONSTANT;
        return 0;
    }
    const mos_cp_entry *nat = &cls->cp[ref->b];
    if (nat->tag != MOS_CP_NAME_AND_TYPE) {
        vm->error = MOS_VM_ERR_BAD_CONSTANT;
        return 0;
    }
    const char *name = mos_class_utf8(cls, nat->a, MOS_NULL);
    const char *desc = mos_class_utf8(cls, nat->b, MOS_NULL);
    if (name == MOS_NULL || desc == MOS_NULL) {
        vm->error = MOS_VM_ERR_BAD_CONSTANT;
        return 0;
    }
    *out_class = class_name;
    *out_name = name;
    *out_desc = desc;
    return 1;
}

static int descriptor_int_args(const char *desc)
{
    if (desc == MOS_NULL || desc[0] != '(') {
        return -1;
    }
    int n = 0;
    const char *p = desc + 1;
    while (*p != '\0' && *p != ')') {
        if (*p == 'I' || *p == 'S' || *p == 'B' || *p == 'C' || *p == 'Z') {
            n++;
            p++;
        } else {
            /* References, longs and doubles are out of scope for this subset. */
            return -1;
        }
    }
    if (*p != ')') {
        return -1;
    }
    return n;
}

static int descriptor_has_int_result(const char *desc)
{
    const char *close = MOS_NULL;
    for (const char *p = desc; *p != '\0'; p++) {
        if (*p == ')') {
            close = p;
            break;
        }
    }
    if (close == MOS_NULL) {
        return 0;
    }
    return close[1] == 'I' || close[1] == 'S' || close[1] == 'B' || close[1] == 'C' || close[1] == 'Z';
}

static int push(frame_t *f, s32 value)
{
    if (f->sp >= MOS_VM_STACK_MAX) {
        return 0;
    }
    f->stack[f->sp++] = value;
    return 1;
}

static int pop(frame_t *f, s32 *out)
{
    if (f->sp <= 0) {
        return 0;
    }
    *out = f->stack[--f->sp];
    return 1;
}

static int32_t run_method(mos_vm *vm, const mos_class *cls, const mos_method *method,
                          const s32 *args, int nargs, int *ok);

static int32_t run_frame(mos_vm *vm, frame_t *f, int *ok)
{
    for (;;) {
        if (f->pc >= f->code_len) {
            vm->error = MOS_VM_ERR_TRUNCATED_CODE;
            *ok = 0;
            return 0;
        }
        f->op_pc = f->pc;
        const u8 op = f->code[f->pc++];
        s32 a, b;

        switch (op) {
        case OP_NOP:
            break;
        case OP_ACONST_NULL:
        case OP_ICONST_0:
            if (!push(f, 0)) {
                vm->error = MOS_VM_ERR_STACK_OVERFLOW;
                *ok = 0;
                return 0;
            }
            break;
        case OP_ICONST_M1:
        case OP_ICONST_1:
        case OP_ICONST_2:
        case OP_ICONST_3:
        case OP_ICONST_4:
        case OP_ICONST_5:
            if (!push(f, (s32)op - (s32)OP_ICONST_0)) {
                vm->error = MOS_VM_ERR_STACK_OVERFLOW;
                *ok = 0;
                return 0;
            }
            break;
        case OP_BIPUSH:
            if (f->pc >= f->code_len) {
                vm->error = MOS_VM_ERR_TRUNCATED_CODE;
                *ok = 0;
                return 0;
            }
            if (!push(f, (s32)(s8)f->code[f->pc++])) {
                vm->error = MOS_VM_ERR_STACK_OVERFLOW;
                *ok = 0;
                return 0;
            }
            break;
        case OP_SIPUSH: {
            if (f->pc + 1 >= f->code_len) {
                vm->error = MOS_VM_ERR_TRUNCATED_CODE;
                *ok = 0;
                return 0;
            }
            const s16 v = (s16)mos_read_be16(f->code + f->pc);
            f->pc += 2;
            if (!push(f, v)) {
                vm->error = MOS_VM_ERR_STACK_OVERFLOW;
                *ok = 0;
                return 0;
            }
            break;
        }
        case OP_LDC:
        case OP_LDC_W: {
            u16 index;
            if (op == OP_LDC) {
                if (f->pc >= f->code_len) {
                    vm->error = MOS_VM_ERR_TRUNCATED_CODE;
                    *ok = 0;
                    return 0;
                }
                index = f->code[f->pc++];
            } else {
                if (f->pc + 1 >= f->code_len) {
                    vm->error = MOS_VM_ERR_TRUNCATED_CODE;
                    *ok = 0;
                    return 0;
                }
                index = mos_read_be16(f->code + f->pc);
                f->pc += 2;
            }
            if (index == 0 || index >= f->cls->cp_count || f->cls->cp[index].tag != MOS_CP_INTEGER) {
                vm->error = MOS_VM_ERR_UNSUPPORTED; /* strings/classes need a heap */
                *ok = 0;
                return 0;
            }
            if (!push(f, (s32)f->cls->cp[index].value)) {
                vm->error = MOS_VM_ERR_STACK_OVERFLOW;
                *ok = 0;
                return 0;
            }
            break;
        }
        case OP_ILOAD:
        case OP_ILOAD_0:
        case OP_ILOAD_1:
        case OP_ILOAD_2:
        case OP_ILOAD_3: {
            int index;
            if (op == OP_ILOAD) {
                if (f->pc >= f->code_len) {
                    vm->error = MOS_VM_ERR_TRUNCATED_CODE;
                    *ok = 0;
                    return 0;
                }
                index = f->code[f->pc++];
            } else {
                index = op - OP_ILOAD_0;
            }
            if (index < 0 || index >= MOS_VM_LOCALS_MAX) {
                vm->error = MOS_VM_ERR_BAD_LOCAL;
                *ok = 0;
                return 0;
            }
            if (!push(f, f->locals[index])) {
                vm->error = MOS_VM_ERR_STACK_OVERFLOW;
                *ok = 0;
                return 0;
            }
            break;
        }
        case OP_ISTORE:
        case OP_ISTORE_0:
        case OP_ISTORE_1:
        case OP_ISTORE_2:
        case OP_ISTORE_3: {
            int index;
            if (op == OP_ISTORE) {
                if (f->pc >= f->code_len) {
                    vm->error = MOS_VM_ERR_TRUNCATED_CODE;
                    *ok = 0;
                    return 0;
                }
                index = f->code[f->pc++];
            } else {
                index = op - OP_ISTORE_0;
            }
            if (index < 0 || index >= MOS_VM_LOCALS_MAX) {
                vm->error = MOS_VM_ERR_BAD_LOCAL;
                *ok = 0;
                return 0;
            }
            if (!pop(f, &a)) {
                vm->error = MOS_VM_ERR_STACK_UNDERFLOW;
                *ok = 0;
                return 0;
            }
            f->locals[index] = a;
            break;
        }
        case OP_POP:
            if (!pop(f, &a)) {
                vm->error = MOS_VM_ERR_STACK_UNDERFLOW;
                *ok = 0;
                return 0;
            }
            break;
        case OP_DUP:
            if (f->sp <= 0 || f->sp >= MOS_VM_STACK_MAX) {
                vm->error = MOS_VM_ERR_STACK_UNDERFLOW;
                *ok = 0;
                return 0;
            }
            f->stack[f->sp] = f->stack[f->sp - 1];
            f->sp++;
            break;
        case OP_IADD:
        case OP_ISUB:
        case OP_IMUL:
        case OP_IDIV:
        case OP_IREM:
        case OP_ISHL:
        case OP_ISHR:
        case OP_IUSHR:
        case OP_IAND:
        case OP_IOR:
        case OP_IXOR: {
            if (!pop(f, &b) || !pop(f, &a)) {
                vm->error = MOS_VM_ERR_STACK_UNDERFLOW;
                *ok = 0;
                return 0;
            }
            s32 r = 0;
            switch (op) {
            case OP_IADD: r = (s32)((u32)a + (u32)b); break;
            case OP_ISUB: r = (s32)((u32)a - (u32)b); break;
            case OP_IMUL: r = (s32)((u32)a * (u32)b); break;
            case OP_IDIV:
                if (b == 0) {
                    vm->error = MOS_VM_ERR_DIVIDE_BY_ZERO;
                    *ok = 0;
                    return 0;
                }
                r = (b == -1) ? (s32)(0u - (u32)a) : a / b;
                break;
            case OP_IREM:
                if (b == 0) {
                    vm->error = MOS_VM_ERR_DIVIDE_BY_ZERO;
                    *ok = 0;
                    return 0;
                }
                r = (b == -1) ? 0 : a % b;
                break;
            case OP_ISHL: r = (s32)((u32)a << (b & 31)); break;
            case OP_ISHR: r = a >> (b & 31); break;
            case OP_IUSHR: r = (s32)((u32)a >> (b & 31)); break;
            case OP_IAND: r = a & b; break;
            case OP_IOR: r = a | b; break;
            default: r = a ^ b; break;
            }
            if (!push(f, r)) {
                vm->error = MOS_VM_ERR_STACK_OVERFLOW;
                *ok = 0;
                return 0;
            }
            break;
        }
        case OP_INEG:
            if (!pop(f, &a) || !push(f, (s32)(0u - (u32)a))) {
                vm->error = MOS_VM_ERR_STACK_UNDERFLOW;
                *ok = 0;
                return 0;
            }
            break;
        case OP_IINC: {
            if (f->pc + 2 >= f->code_len) {
                vm->error = MOS_VM_ERR_TRUNCATED_CODE;
                *ok = 0;
                return 0;
            }
            const int index = f->code[f->pc];
            const s8 delta = (s8)f->code[f->pc + 1];
            f->pc += 2;
            if (index < 0 || index >= MOS_VM_LOCALS_MAX) {
                vm->error = MOS_VM_ERR_BAD_LOCAL;
                *ok = 0;
                return 0;
            }
            f->locals[index] = (s32)((u32)f->locals[index] + (u32)(s32)delta);
            break;
        }
        case OP_IFEQ:
        case OP_IFNE:
        case OP_IFLT:
        case OP_IFGE:
        case OP_IFGT:
        case OP_IFLE: {
            if (f->pc + 1 >= f->code_len) {
                vm->error = MOS_VM_ERR_TRUNCATED_CODE;
                *ok = 0;
                return 0;
            }
            const s16 offset = (s16)mos_read_be16(f->code + f->pc);
            if (!pop(f, &a)) {
                vm->error = MOS_VM_ERR_STACK_UNDERFLOW;
                *ok = 0;
                return 0;
            }
            int take = 0;
            switch (op) {
            case OP_IFEQ: take = a == 0; break;
            case OP_IFNE: take = a != 0; break;
            case OP_IFLT: take = a < 0; break;
            case OP_IFGE: take = a >= 0; break;
            case OP_IFGT: take = a > 0; break;
            default: take = a <= 0; break;
            }
            if (take) {
                const s32 target = (s32)f->pc - 1 + offset;
                if (target < 0 || (u32)target >= f->code_len) {
                    vm->error = MOS_VM_ERR_TRUNCATED_CODE;
                    *ok = 0;
                    return 0;
                }
                f->pc = (u32)target;
            } else {
                f->pc += 2;
            }
            break;
        }
        case OP_IF_ICMPEQ:
        case OP_IF_ICMPNE:
        case OP_IF_ICMPLT:
        case OP_IF_ICMPGE:
        case OP_IF_ICMPGT:
        case OP_IF_ICMPLE: {
            if (f->pc + 1 >= f->code_len) {
                vm->error = MOS_VM_ERR_TRUNCATED_CODE;
                *ok = 0;
                return 0;
            }
            const s16 offset = (s16)mos_read_be16(f->code + f->pc);
            if (!pop(f, &b) || !pop(f, &a)) {
                vm->error = MOS_VM_ERR_STACK_UNDERFLOW;
                *ok = 0;
                return 0;
            }
            int take = 0;
            switch (op) {
            case OP_IF_ICMPEQ: take = a == b; break;
            case OP_IF_ICMPNE: take = a != b; break;
            case OP_IF_ICMPLT: take = a < b; break;
            case OP_IF_ICMPGE: take = a >= b; break;
            case OP_IF_ICMPGT: take = a > b; break;
            default: take = a <= b; break;
            }
            if (take) {
                const s32 target = (s32)f->pc - 1 + offset;
                if (target < 0 || (u32)target >= f->code_len) {
                    vm->error = MOS_VM_ERR_TRUNCATED_CODE;
                    *ok = 0;
                    return 0;
                }
                f->pc = (u32)target;
            } else {
                f->pc += 2;
            }
            break;
        }
        case OP_GOTO: {
            if (f->pc + 1 >= f->code_len) {
                vm->error = MOS_VM_ERR_TRUNCATED_CODE;
                *ok = 0;
                return 0;
            }
            const s16 offset = (s16)mos_read_be16(f->code + f->pc);
            const s32 target = (s32)f->pc - 1 + offset;
            if (target < 0 || (u32)target >= f->code_len) {
                vm->error = MOS_VM_ERR_TRUNCATED_CODE;
                *ok = 0;
                return 0;
            }
            f->pc = (u32)target;
            break;
        }
        case OP_IRETURN:
            if (!pop(f, &a)) {
                vm->error = MOS_VM_ERR_STACK_UNDERFLOW;
                *ok = 0;
                return 0;
            }
            *ok = 1;
            return a;
        case OP_RETURN:
            *ok = 1;
            return 0;
        case OP_GETSTATIC:
        case OP_PUTSTATIC: {
            if (f->pc + 1 >= f->code_len) {
                vm->error = MOS_VM_ERR_TRUNCATED_CODE;
                *ok = 0;
                return 0;
            }
            const u16 index = mos_read_be16(f->code + f->pc);
            f->pc += 2;
            const char *cls_name = MOS_NULL;
            const char *fname = MOS_NULL;
            const char *fdesc = MOS_NULL;
            if (!resolve_ref(vm, f->cls, index, &cls_name, &fname, &fdesc)) {
                *ok = 0;
                return 0;
            }
            if (fdesc[0] != 'I') {
                vm->error = MOS_VM_ERR_UNSUPPORTED;
                *ok = 0;
                return 0;
            }
            if (op == OP_GETSTATIC) {
                mos_static_field *slot = static_slot(vm, cls_name, fname, 0);
                if (!push(f, slot == MOS_NULL ? 0 : slot->value)) {
                    vm->error = MOS_VM_ERR_STACK_OVERFLOW;
                    *ok = 0;
                    return 0;
                }
            } else {
                if (!pop(f, &a)) {
                    vm->error = MOS_VM_ERR_STACK_UNDERFLOW;
                    *ok = 0;
                    return 0;
                }
                mos_static_field *slot = static_slot(vm, cls_name, fname, 1);
                if (slot == MOS_NULL) {
                    *ok = 0;
                    return 0;
                }
                slot->value = a;
            }
            break;
        }
        case OP_INVOKESTATIC: {
            if (f->pc + 1 >= f->code_len) {
                vm->error = MOS_VM_ERR_TRUNCATED_CODE;
                *ok = 0;
                return 0;
            }
            const u16 index = mos_read_be16(f->code + f->pc);
            f->pc += 2;
            const char *cls_name = MOS_NULL;
            const char *mname = MOS_NULL;
            const char *mdesc = MOS_NULL;
            if (!resolve_ref(vm, f->cls, index, &cls_name, &mname, &mdesc)) {
                *ok = 0;
                return 0;
            }
            const int nargs = descriptor_int_args(mdesc);
            if (nargs < 0 || nargs > MOS_VM_STACK_MAX) {
                vm->error = MOS_VM_ERR_UNSUPPORTED;
                *ok = 0;
                return 0;
            }
            s32 call_args[MOS_VM_STACK_MAX];
            for (int i = nargs - 1; i >= 0; i--) {
                if (!pop(f, &call_args[i])) {
                    vm->error = MOS_VM_ERR_STACK_UNDERFLOW;
                    *ok = 0;
                    return 0;
                }
            }

            mos_class *target = find_class(vm, cls_name);
            const int midx = target != MOS_NULL ? mos_class_find_method(target, mname, mdesc) : -1;

            s32 result = 0;
            if (target != MOS_NULL && midx >= 0) {
                int sub_ok = 0;
                result = run_method(vm, target, &target->methods[midx], call_args, nargs, &sub_ok);
                if (!sub_ok) {
                    *ok = 0;
                    return 0;
                }
            } else {
                const mos_native *native = find_native(vm, cls_name, mname, mdesc);
                if (native == MOS_NULL) {
                    vm->error = MOS_VM_ERR_NO_NATIVE;
                    mos_log("jvm: missing native %s.%s%s\n", cls_name, mname, mdesc);
                    *ok = 0;
                    return 0;
                }
                result = native->fn(vm, call_args, nargs);
                if (vm->error != MOS_VM_OK) {
                    *ok = 0;
                    return 0;
                }
            }
            if (descriptor_has_int_result(mdesc) && !push(f, result)) {
                vm->error = MOS_VM_ERR_STACK_OVERFLOW;
                *ok = 0;
                return 0;
            }
            break;
        }
        default:
            vm->error = MOS_VM_ERR_BAD_OPCODE;
            mos_log("jvm: unsupported opcode 0x%02x at pc %u\n", (unsigned)op, (unsigned)(f->pc - 1));
            *ok = 0;
            return 0;
        }
    }
}

static int32_t run_method(mos_vm *vm, const mos_class *cls, const mos_method *method,
                          const s32 *args, int nargs, int *ok)
{
    *ok = 0;
    if (vm->error != MOS_VM_OK) {
        return 0;
    }
    if (!method->has_code) {
        vm->error = MOS_VM_ERR_NO_METHOD;
        return 0;
    }
    if (vm->depth >= MOS_VM_MAX_FRAMES) {
        vm->error = MOS_VM_ERR_DEPTH;
        return 0;
    }
    if (nargs > (int)method->code.max_locals) {
        vm->error = MOS_VM_ERR_BAD_LOCAL;
        return 0;
    }

    frame_t frame;
    mos_memset(&frame, 0, sizeof(frame));
    frame.cls = cls;
    frame.method = method;
    frame.code = method->code.code;
    frame.code_len = method->code.code_len;
    for (int i = 0; i < nargs; i++) {
        frame.locals[i] = args[i];
    }

    vm->depth++;
    const s32 result = run_frame(vm, &frame, ok);
    vm->depth--;
    if (!*ok) {
        /* Where the bytecode broke: method, pc and the opcode being executed. */
        const u32 at = frame.op_pc;
        const unsigned op = at < frame.code_len ? frame.code[at] : 0u;
        mos_log("jvm: fault in %s pc=%u op=%x (%s)\n", method->name, at, op,
                mos_vm_error_text(vm->error));
    }
    return result;
}

s32 mos_vm_call_static(mos_vm *vm, const char *class_name, const char *method,
                       const char *descriptor, const s32 *args, int nargs)
{
    if (vm->error != MOS_VM_OK) {
        return 0;
    }
    mos_class *cls = find_class(vm, class_name);
    if (cls == MOS_NULL) {
        vm->error = MOS_VM_ERR_NO_METHOD;
        mos_log("jvm: class not loaded: %s\n", class_name);
        return 0;
    }
    const int midx = mos_class_find_method(cls, method, descriptor);
    if (midx < 0) {
        vm->error = MOS_VM_ERR_NO_METHOD;
        mos_log("jvm: no such method %s.%s%s\n", class_name, method, descriptor);
        return 0;
    }
    int ok = 0;
    const s32 result = run_method(vm, cls, &cls->methods[midx], args, nargs, &ok);
    return ok ? result : 0;
}
