/* MasstelOS - MCR VXPValidator.
 *
 * Parse success only means "the bytes are shaped like an MRE app". This file
 * decides whether MCR is allowed to use the file: size ceiling, resource
 * bounds, one end marker, no duplicate names. A failed check never edits the
 * file and never partially accepts it.
 */
#include "mcr_vxp.h"

static int name_is(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

mcr_status mcr_vxp_validate(const u8 *file, u32 size, const mcr_meta *meta,
                           u32 *bad_offset)
{
    u16 i, j;

    if (bad_offset != MOS_NULL) {
        *bad_offset = 0;
    }
    if (file == MOS_NULL || meta == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    if (size == 0) {
        return MCR_ERR_FORMAT;
    }
    if (size > MCR_MAX_VXP_BYTES) {
        /* Ceiling is policy: a feature phone has no room to stage a bigger
         * image, and an attacker should not be able to make us try. */
        return MCR_ERR_LIMIT;
    }
    if (meta->format != MCR_FMT_ELF_VXP) {
        return MCR_ERR_FORMAT;
    }
    if (!meta->has_vm_res || meta->res_count == 0) {
        return MCR_ERR_FORMAT;
    }
    if (!meta->has_end_marker) {
        /* Every real MRE file inspected ends the table with this record. Its
         * absence means the table was cut or is not an MRE table. */
        if (bad_offset != MOS_NULL) {
            *bad_offset = meta->vm_res_off;
        }
        return MCR_ERR_FORMAT;
    }

    for (i = 0; i < meta->res_count; i++) {
        const mcr_res_entry *e = &meta->res[i];
        if (e->name[0] == '\0') {
            if (bad_offset != MOS_NULL) {
                *bad_offset = meta->vm_res_off;
            }
            return MCR_ERR_FORMAT;
        }
        if (e->size == 0) {
            if (bad_offset != MOS_NULL) {
                *bad_offset = meta->vm_res_off;
            }
            return MCR_ERR_FORMAT;
        }
        if (e->offset > size || e->size > size - e->offset) {
            /* Refuse before any module reads through this offset. */
            if (bad_offset != MOS_NULL) {
                *bad_offset = e->offset;
            }
            return MCR_ERR_RANGE;
        }
        for (j = 0; j < i; j++) {
            if (name_is(e->name, meta->res[j].name)) {
                if (bad_offset != MOS_NULL) {
                    *bad_offset = e->offset;
                }
                return MCR_ERR_FORMAT;
            }
        }
    }

    if (meta->has_entry_symbol && meta->entry_size == 0) {
        /* A symbol with no size gives a backend nothing to bound a jump with.
         * Metadata is still valid; the backend will refuse to start it. */
        if (bad_offset != MOS_NULL) {
            *bad_offset = meta->symtab_off;
        }
    }
    return MCR_OK;
}
