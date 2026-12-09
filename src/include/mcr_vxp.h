/* MasstelOS - MCR VXPParser, VXPValidator and VXPMetadata.
 *
 * A VXP file is an ELF32 little-endian shared object with an extra section and
 * an extra exported symbol. Both facts were measured on real files, not taken
 * from a wiki:
 *
 *   e_ident          ELFCLASS32, ELFDATA2LSB, EV_CURRENT, OSABI 0
 *   e_type           ET_DYN (3)          <- shared object, not an executable
 *   e_machine        40 (EM_ARM)         <- but see the note below
 *   .interp          "/usr/lib/ld.so.1"  <- MRE's own loader path
 *   .symtab/.strtab  present, not stripped
 *   vm_entry         exported, symbol index 1, resolved by the loader through
 *                    vm_get_sym_entry_t - the app's own entry, NOT main()
 *   .vm_res          records of  name\0 + u32 file_offset + u32 size, ending
 *                    with the record name "mre-2.0"
 *
 * Note on e_machine: some valid VXP files carry e_machine = 0 (a build script
 * that rewrites the header). So e_machine is recorded and reported, but it is
 * never the only condition used to accept a file. The .vm_res section plus a
 * valid section table are what make a file an MRE app.
 */
#ifndef MCR_VXP_H
#define MCR_VXP_H

#include "mcr.h"

/* Offset of the ELF header fields the parser reads, all little-endian. */
#define MCR_ELF_E_TYPE      16
#define MCR_ELF_E_MACHINE   18
#define MCR_ELF_E_ENTRY     24
#define MCR_ELF_E_SHOFF     32
#define MCR_ELF_E_SHENTSIZE 46
#define MCR_ELF_E_SHNUM     48
#define MCR_ELF_E_SHSTRNDX  50
#define MCR_ELF_SH_SIZE     40
#define MCR_ELF_SYM_SIZE    16
#define MCR_ET_DYN          3
#define MCR_EM_ARM          40

/* Name of the last record in .vm_res; measured on every MRE app inspected. */
#define MCR_RES_END_MARKER  "mre-2.0"

typedef struct {
    char name[MCR_RES_NAME_MAX];
    u32 offset;   /* absolute offset inside the VXP file */
    u32 size;
} mcr_res_entry;

typedef struct {
    mcr_format format;
    mcr_arch arch;
    u32 file_size;

    u8 is_elf;
    u8 elf_class;   /* 1 = 32-bit */
    u8 elf_data;    /* 1 = little endian */
    u8 has_vm_res;
    u8 has_interp;
    u8 has_symtab;
    u8 has_entry_symbol;
    u8 has_end_marker;  /* the "mre-2.0" record was found */
    u8 res_truncated;   /* more records existed than MCR_MAX_RES */

    u16 e_type;
    u16 e_machine;
    u32 e_entry;

    u32 entry_value;    /* st_value of vm_entry                */
    u32 entry_size;     /* st_size of vm_entry                 */
    u16 entry_shndx;

    u32 shoff, shnum, shstrndx;   /* section table, for later symbol walks */
    u32 interp_off, interp_size;
    u32 vm_res_off, vm_res_size;
    u32 symtab_off, symtab_size;

    u16 res_count;
    mcr_res_entry res[MCR_MAX_RES];
} mcr_meta;

/* VXPParser: fills out from the file bytes. Never reads past size. */
mcr_status mcr_vxp_parse(const u8 *file, u32 size, mcr_meta *out);

/* VXPValidator: policy checks on a parsed file. bad_offset (optional) gets the
 * file offset of the first offending field, so a log line can point at it. */
mcr_status mcr_vxp_validate(const u8 *file, u32 size, const mcr_meta *meta,
                           u32 *bad_offset);

/* VXPMetadata queries. Both return null for a bad index/name. */
const mcr_res_entry *mcr_meta_res(const mcr_meta *meta, u16 index);
const mcr_res_entry *mcr_meta_find(const mcr_meta *meta, const char *name);

#endif /* MCR_VXP_H */
