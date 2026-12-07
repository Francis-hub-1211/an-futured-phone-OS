/* MasstelOS - Java class file reader (subset).
 *
 * Parses the parts a small interpreter needs: the constant pool, this/super
 * class names, field and method tables, and each method's Code attribute. It
 * rejects malformed input instead of trusting counts, because a bad class file
 * on a phone with no OS underneath means a hang, not a stack trace.
 *
 * Not implemented on purpose: annotations, StackMapTable verification, line
 * numbers, inner classes, generic signatures. For J2ME-era class files
 * (major 45..49) verification data is optional, which is exactly why a
 * CLDC-targeted interpreter is realistic here.
 */
#ifndef MOS_CLASSFILE_H
#define MOS_CLASSFILE_H

#include "mos_types.h"

#define MOS_CLASS_MAX_CP 640
#define MOS_CLASS_MAX_METHODS 96
#define MOS_CLASS_MAX_FIELDS 64
#define MOS_CLASS_NAME_MAX 96
#define MOS_CLASS_MAX_CODE 65536
#define MOS_CLASS_UTF8_ARENA 8192

enum {
    MOS_CP_EMPTY = 0,
    MOS_CP_UTF8 = 1,
    MOS_CP_INTEGER = 3,
    MOS_CP_FLOAT = 4,
    MOS_CP_LONG = 5,
    MOS_CP_DOUBLE = 6,
    MOS_CP_CLASS = 7,
    MOS_CP_STRING = 8,
    MOS_CP_FIELDREF = 9,
    MOS_CP_METHODREF = 10,
    MOS_CP_INTERFACE_METHODREF = 11,
    MOS_CP_NAME_AND_TYPE = 12,
    MOS_CP_METHOD_HANDLE = 15,
    MOS_CP_METHOD_TYPE = 16,
    MOS_CP_DYNAMIC = 17,
    MOS_CP_INVOKE_DYNAMIC = 18,
    MOS_CP_MODULE = 19,
    MOS_CP_PACKAGE = 20
};

typedef struct {
    u8 tag;
    u16 a;          /* first u16 operand (index / name index) */
    u16 b;          /* second u16 operand (descriptor index) */
    u32 value;      /* Integer constant */
    const char *utf8;
    u16 utf8_len;
} mos_cp_entry;

typedef struct {
    u16 max_stack;
    u16 max_locals;
    u32 code_len;
    const u8 *code;
} mos_code_attr;

typedef struct {
    char name[MOS_CLASS_NAME_MAX];
    char descriptor[MOS_CLASS_NAME_MAX];
    u16 access;
    u8 has_code;
    mos_code_attr code;
} mos_method;

typedef struct {
    char name[MOS_CLASS_NAME_MAX];
    char descriptor[MOS_CLASS_NAME_MAX];
} mos_field;

typedef struct {
    const u8 *bytes;
    u32 size;
    u16 minor;
    u16 major;
    u16 access;
    u16 cp_count;
    mos_cp_entry cp[MOS_CLASS_MAX_CP];
    u16 this_class;
    u16 super_class;
    const char *this_name;
    const char *super_name;
    u16 field_count;
    mos_field fields[MOS_CLASS_MAX_FIELDS];
    u16 method_count;
    mos_method methods[MOS_CLASS_MAX_METHODS];
    /* Constant pool UTF-8 entries are length-prefixed in the file, so they are
     * copied here and NUL-terminated: every reader can then use mos_strcmp. */
    u32 utf8_used;
    char utf8_arena[MOS_CLASS_UTF8_ARENA];
} mos_class;

/* Returns 1 on success. On failure a short reason is written to `error`
 * (truncated to error_cap) when error is not NULL. */
int mos_class_parse(mos_class *cls, const u8 *bytes, u32 size, char *error, size_t error_cap);

/* NUL-terminated view of a CONSTANT_Utf8 entry (points into the class bytes). */
const char *mos_class_utf8(const mos_class *cls, u16 index, u16 *out_len);

/* Class name for a CONSTANT_Class index, or NULL. */
const char *mos_class_name_by_index(const mos_class *cls, u16 class_index);

/* Method/field lookup; returns index or -1. */
int mos_class_find_method(const mos_class *cls, const char *name, const char *descriptor);
int mos_class_find_field(const mos_class *cls, const char *name, const char *descriptor);

#endif /* MOS_CLASSFILE_H */
