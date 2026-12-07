#include "mos_classfile.h"

#include "mos_printf.h"
#include "mos_string.h"

typedef struct {
    const u8 *data;
    u32 size;
    u32 pos;
    int failed;
} reader;

static int need(reader *r, u32 n)
{
    if (r->failed) {
        return 0;
    }
    if (r->pos > r->size || n > r->size - r->pos) {
        r->failed = 1;
        return 0;
    }
    return 1;
}

static u8 rd_u8(reader *r)
{
    if (!need(r, 1)) {
        return 0;
    }
    return r->data[r->pos++];
}

static u16 rd_u16(reader *r)
{
    if (!need(r, 2)) {
        return 0;
    }
    const u16 v = mos_read_be16(r->data + r->pos);
    r->pos += 2;
    return v;
}

static u32 rd_u32(reader *r)
{
    if (!need(r, 4)) {
        return 0;
    }
    const u32 v = mos_read_be32(r->data + r->pos);
    r->pos += 4;
    return v;
}

static void rd_skip(reader *r, u32 n)
{
    if (need(r, n)) {
        r->pos += n;
    }
}

static void fail(char *error, size_t cap, const char *msg)
{
    if (error != MOS_NULL && cap > 0) {
        mos_strlcpy(error, msg, cap);
    }
}

const char *mos_class_utf8(const mos_class *cls, u16 index, u16 *out_len)
{
    if (index == 0 || index >= cls->cp_count) {
        return MOS_NULL;
    }
    const mos_cp_entry *e = &cls->cp[index];
    if (e->tag != MOS_CP_UTF8) {
        return MOS_NULL;
    }
    if (out_len != MOS_NULL) {
        *out_len = e->utf8_len;
    }
    return e->utf8;
}

const char *mos_class_name_by_index(const mos_class *cls, u16 class_index)
{
    if (class_index == 0 || class_index >= cls->cp_count) {
        return MOS_NULL;
    }
    const mos_cp_entry *e = &cls->cp[class_index];
    if (e->tag != MOS_CP_CLASS) {
        return MOS_NULL;
    }
    return mos_class_utf8(cls, e->a, MOS_NULL);
}

int mos_class_find_method(const mos_class *cls, const char *name, const char *descriptor)
{
    for (u16 i = 0; i < cls->method_count; i++) {
        if (mos_strcmp(cls->methods[i].name, name) != 0) {
            continue;
        }
        if (descriptor != MOS_NULL && mos_strcmp(cls->methods[i].descriptor, descriptor) != 0) {
            continue;
        }
        return (int)i;
    }
    return -1;
}

int mos_class_find_field(const mos_class *cls, const char *name, const char *descriptor)
{
    for (u16 i = 0; i < cls->field_count; i++) {
        if (mos_strcmp(cls->fields[i].name, name) != 0) {
            continue;
        }
        if (descriptor != MOS_NULL && mos_strcmp(cls->fields[i].descriptor, descriptor) != 0) {
            continue;
        }
        return (int)i;
    }
    return -1;
}

static void copy_name(char *dst, size_t cap, const char *src)
{
    if (src == MOS_NULL) {
        mos_strlcpy(dst, "<invalid>", cap);
        return;
    }
    mos_strlcpy(dst, src, cap);
}

static int parse_constant_pool(reader *r, mos_class *cls)
{
    const u16 count = rd_u16(r);
    if (r->failed) {
        return 0;
    }
    if (count == 0 || count > MOS_CLASS_MAX_CP) {
        return 0;
    }
    cls->cp_count = count;

    for (u16 i = 1; i < count; i++) {
        const u8 tag = rd_u8(r);
        mos_cp_entry *e = &cls->cp[i];
        e->tag = tag;
        switch (tag) {
        case MOS_CP_UTF8: {
            const u16 len = rd_u16(r);
            if (!need(r, len)) {
                return 0;
            }
            if (cls->utf8_used + (u32)len + 1u > MOS_CLASS_UTF8_ARENA) {
                return 0;
            }
            char *copy = cls->utf8_arena + cls->utf8_used;
            mos_memcpy(copy, r->data + r->pos, len);
            copy[len] = '\0';
            cls->utf8_used += (u32)len + 1u;
            e->utf8 = copy;
            e->utf8_len = len;
            r->pos += len;
            break;
        }
        case MOS_CP_INTEGER:
        case MOS_CP_FLOAT:
            e->value = rd_u32(r);
            break;
        case MOS_CP_LONG:
        case MOS_CP_DOUBLE:
            e->value = rd_u32(r);
            rd_u32(r); /* 64-bit constants occupy two slots */
            i++;
            break;
        case MOS_CP_CLASS:
        case MOS_CP_STRING:
        case MOS_CP_METHOD_TYPE:
        case MOS_CP_MODULE:
        case MOS_CP_PACKAGE:
            e->a = rd_u16(r);
            break;
        case MOS_CP_FIELDREF:
        case MOS_CP_METHODREF:
        case MOS_CP_INTERFACE_METHODREF:
        case MOS_CP_NAME_AND_TYPE:
        case MOS_CP_DYNAMIC:
        case MOS_CP_INVOKE_DYNAMIC:
            e->a = rd_u16(r);
            e->b = rd_u16(r);
            break;
        case MOS_CP_METHOD_HANDLE:
            e->a = rd_u8(r);
            e->b = rd_u16(r);
            break;
        default:
            /* Unknown tag: we cannot know its width, so refuse the file. */
            return 0;
        }
        if (r->failed) {
            return 0;
        }
    }
    return 1;
}

static void parse_attributes_into_method(reader *r, mos_class *cls, mos_method *m)
{
    const u16 attr_count = rd_u16(r);
    for (u16 i = 0; i < attr_count && !r->failed; i++) {
        const u16 name_index = rd_u16(r);
        const u32 len = rd_u32(r);
        if (r->failed) {
            return;
        }
        u16 name_len = 0;
        const char *name = mos_class_utf8(cls, name_index, &name_len);
        const u32 attr_end = r->pos + len;
        if (attr_end < r->pos || attr_end > r->size) {
            r->failed = 1;
            return;
        }
        if (name != MOS_NULL && mos_strncmp(name, "Code", 4) == 0 && name_len == 4) {
            const u16 max_stack = rd_u16(r);
            const u16 max_locals = rd_u16(r);
            const u32 code_len = rd_u32(r);
            if (r->failed || code_len > MOS_CLASS_MAX_CODE || !need(r, code_len)) {
                r->failed = 1;
                return;
            }
            m->has_code = 1;
            m->code.max_stack = max_stack;
            m->code.max_locals = max_locals;
            m->code.code_len = code_len;
            m->code.code = r->data + r->pos;
            r->pos = attr_end;
        } else {
            rd_skip(r, len);
        }
        if (r->pos < attr_end) {
            rd_skip(r, attr_end - r->pos);
        }
    }
}

static void parse_fields(reader *r, mos_class *cls)
{
    const u16 count = rd_u16(r);
    for (u16 i = 0; i < count && !r->failed; i++) {
        const u16 access = rd_u16(r);
        const u16 name_index = rd_u16(r);
        const u16 desc_index = rd_u16(r);
        const u16 attr_count = rd_u16(r);
        for (u16 a = 0; a < attr_count && !r->failed; a++) {
            rd_u16(r);
            const u32 len = rd_u32(r);
            rd_skip(r, len);
        }
        if (r->failed) {
            return;
        }
        if (cls->field_count < MOS_CLASS_MAX_FIELDS) {
            mos_field *f = &cls->fields[cls->field_count++];
            (void)access;
            copy_name(f->name, sizeof(f->name), mos_class_utf8(cls, name_index, MOS_NULL));
            copy_name(f->descriptor, sizeof(f->descriptor), mos_class_utf8(cls, desc_index, MOS_NULL));
        }
    }
}

static void parse_methods(reader *r, mos_class *cls)
{
    const u16 count = rd_u16(r);
    for (u16 i = 0; i < count && !r->failed; i++) {
        const u16 access = rd_u16(r);
        const u16 name_index = rd_u16(r);
        const u16 desc_index = rd_u16(r);
        if (r->failed) {
            return;
        }
        if (cls->method_count < MOS_CLASS_MAX_METHODS) {
            mos_method *m = &cls->methods[cls->method_count];
            mos_memset(m, 0, sizeof(*m));
            m->access = access;
            copy_name(m->name, sizeof(m->name), mos_class_utf8(cls, name_index, MOS_NULL));
            copy_name(m->descriptor, sizeof(m->descriptor), mos_class_utf8(cls, desc_index, MOS_NULL));
            parse_attributes_into_method(r, cls, m);
            if (m->name[0] != '\0') {
                cls->method_count++;
            }
        } else {
            /* Too many methods to track: skip the body but keep parsing. */
            const u16 attr_count = rd_u16(r);
            for (u16 a = 0; a < attr_count && !r->failed; a++) {
                rd_u16(r);
                const u32 len = rd_u32(r);
                rd_skip(r, len);
            }
        }
    }
}

int mos_class_parse(mos_class *cls, const u8 *bytes, u32 size, char *error, size_t error_cap)
{
    reader r;
    r.data = bytes;
    r.size = size;
    r.pos = 0;
    r.failed = 0;

    mos_memset(cls, 0, sizeof(*cls));
    cls->bytes = bytes;
    cls->size = size;

    if (bytes == MOS_NULL || size < 24) {
        fail(error, error_cap, "class file too small");
        return 0;
    }
    if (bytes[0] != 0xCA || bytes[1] != 0xFE || bytes[2] != 0xBA || bytes[3] != 0xBE) {
        fail(error, error_cap, "bad magic (not a class file)");
        return 0;
    }
    r.pos = 4;
    cls->minor = rd_u16(&r);
    cls->major = rd_u16(&r);
    if (cls->major < 45 || cls->major > 69) {
        fail(error, error_cap, "unsupported class file version");
        return 0;
    }
    if (!parse_constant_pool(&r, cls)) {
        fail(error, error_cap, "unreadable constant pool");
        return 0;
    }
    cls->access = rd_u16(&r);
    cls->this_class = rd_u16(&r);
    cls->super_class = rd_u16(&r);
    if (r.failed) {
        fail(error, error_cap, "truncated class header");
        return 0;
    }
    cls->this_name = mos_class_name_by_index(cls, cls->this_class);
    cls->super_name = mos_class_name_by_index(cls, cls->super_class);
    if (cls->this_name == MOS_NULL) {
        fail(error, error_cap, "missing this_class");
        return 0;
    }

    const u16 interfaces = rd_u16(&r);
    rd_skip(&r, (u32)interfaces * 2u);
    parse_fields(&r, cls);
    parse_methods(&r, cls);
    if (r.failed) {
        fail(error, error_cap, "truncated class body");
        return 0;
    }
    if (cls->method_count == 0) {
        fail(error, error_cap, "class has no methods");
        return 0;
    }
    return 1;
}
