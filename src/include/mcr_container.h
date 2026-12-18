/* MasstelOS - MCR packed-VXP container.
 *
 * MRE files come in two shapes. The ELF shape is parsed by mcr_vxp.h. The
 * second shape is a packed container: a zlib-compressed read-only part, a
 * zlib-compressed read-write part, a resource directory and a tag block. The
 * file used to design this module (Tank City 240x320.vxp) is of that shape, and
 * its layout matches the "zipped ADS" branch of MREmu's ArmApp::preparation()
 * and the tag/signature writer of TinyMRESDK's PackApp byte for byte. See
 * docs/mcr/MCR_TANKCITY_CONTAINER_FORMAT.md for the measured offsets.
 *
 * Layout (all fields little-endian u32 unless noted):
 *
 *   [0x00]              zlib stream 1  -> read-only image (code + rodata)
 *   [..]                zlib stream 2  -> read-write image (initialised data)
 *   [res_off]           resource directory:
 *                         repeated: name NUL, u32 offset, u32 size
 *                         a zero-length name ends the list
 *                         u32 mre-2.0 offset, u32 reserved
 *                       offsets are relative to res_off
 *   [res data]          resource bytes (PNG, .map, .wav, ...)
 *   [tags_off - 40]     u32 pad, then 9 u32 "elf info" fields, then u32 = 36
 *   [tags_off]          tags: repeated u32 id, u32 size, bytes; id 0 ends it
 *   [end]               0xB4 "VDE10" 0x01 0x00 0x00 0x00, 64-byte signature,
 *                       u32 tags_off, 8 zero bytes       (86 bytes total)
 *
 * The nine info fields, in order, are the same struct MREmu calls
 * compress_ads_elf_info: ro_offset, ro_size, org_ro_size, rw_offset, rw_size,
 * org_rw_size, zi_size, res_offset, res_size.
 *
 * This module only describes the file. It never executes the code inside it.
 */
#ifndef MCR_CONTAINER_H
#define MCR_CONTAINER_H

#include "mcr.h"

#define MCR_PK_MAX_RES   1024
#define MCR_PK_MAX_TAGS  32
#define MCR_PK_NAME_MAX  40
#define MCR_PK_END_SIZE  86
/* Resource names share one pool (each kept up to MCR_PK_NAME_MAX-1 chars).
 * Most seen: 492 names, about 6 KiB, in Super Magic School. */
#define MCR_PK_NAME_POOL 12288
#define MCR_PK_INFO_SIZE 36

/* Tag ids that MCR reads. Others are kept but not interpreted. */
#define MCR_TAG_DEVELOPER  0x01
#define MCR_TAG_APPID      0x02
#define MCR_TAG_NAME       0x04
#define MCR_TAG_VERSION    0x05
#define MCR_TAG_RAM_KB     0x0F
#define MCR_TAG_SCREEN     0x10
#define MCR_TAG_ENGINE     0x11
#define MCR_TAG_APIS       0x13
#define MCR_TAG_INPUT      0x16
#define MCR_TAG_NAME3      0x19
#define MCR_TAG_FILETYPE   0x21
#define MCR_TAG_ZIPPED     0x22

typedef struct {
    u16 name;       /* index of the name in mcr_container.names */
    u32 offset;     /* absolute offset in the file */
    u32 size;
} mcr_pk_res;

typedef struct {
    u16 id;
    u16 size;       /* 0 when larger than 65535, see value_size */
    u32 offset;     /* absolute offset of the value bytes */
    u32 value_size; /* exact size */
} mcr_pk_tag;

typedef struct {
    u8 packed;          /* 1 when this is the packed shape */
    u8 elf;             /* 1 when the code is an ELF image (GCC/RVCT apps):
                         * tags and .vm_res are read, the image is loaded by
                         * mre_loader from the ELF program headers */
    u8 res_absolute;    /* resource offsets are file offsets (ELF .vm_res,
                         * fixed up by the packer), not directory-relative */
    u8 has_info;
    u8 has_end;
    u8 sig_present;     /* at least one non-zero signature byte */
    u8 zipped;          /* tag 0x22 */
    u8 res_truncated;   /* more resources than MCR_PK_MAX_RES or the pool */
    u8 tag_truncated;

    u32 file_size;

    u32 ro_off, ro_size, ro_out;    /* stream 1 */
    u32 rw_off, rw_size, rw_out;    /* stream 2 */
    u32 zi_size;
    u32 res_off, res_size;
    u32 tags_off;
    u32 info_off;
    u32 end_off;

    u16 res_count;
    u16 names_used;
    mcr_pk_res res[MCR_PK_MAX_RES];
    char names[MCR_PK_NAME_POOL];

    u16 tag_count;
    mcr_pk_tag tag[MCR_PK_MAX_TAGS];

    /* Decoded values MCR actually uses. 0 means "tag absent". */
    u32 ram_kb;
    u32 filetype;
    u32 screen_raw;
    u32 engine_raw;
    u32 api_count;
    char name[MCR_PK_NAME_MAX];
    char developer[MCR_PK_NAME_MAX];
} mcr_container;

/* Detects the packed shape and fills out. `data` must stay valid only for the
 * call: everything kept in `out` is an offset, not a pointer.
 * Returns MCR_OK and sets out->packed = 0 when the bytes are not this shape,
 * or MCR_ERR_FORMAT with out->packed = 0 when they start like zlib but the
 * structure inside is wrong (the caller can then report a bad file). */
mcr_status mcr_container_parse(const u8 *data, u32 size, mcr_container *out);

/* Finds a resource by name (exact, no leading slash). */
const mcr_pk_res *mcr_container_res(const mcr_container *c, const char *name);
const mcr_pk_res *mcr_container_res_at(const mcr_container *c, u16 index);
/* The name of a resource returned by the two calls above. */
const char *mcr_container_res_name(const mcr_container *c, const mcr_pk_res *r);

const mcr_pk_tag *mcr_container_tag(const mcr_container *c, u16 id);
/* Reads a u32 tag value from the file. Returns 0 when the tag is absent or
 * the value is not 4 bytes; `found` (optional) says which case happened. */
u32 mcr_container_tag_u32(const u8 *data, const mcr_container *c, u16 id,
                          int *found);

/* Inflates the read-only image into dst. dst must be at least c->ro_out bytes;
 * mcr_container_parse guarantees ro_out <= MCR_MAX_VXP_BYTES. */
mcr_status mcr_container_read_ro(const mcr_container *c, const u8 *data, u32 size,
                                 u8 *dst, u32 dst_cap);
mcr_status mcr_container_read_rw(const mcr_container *c, const u8 *data, u32 size,
                                 u8 *dst, u32 dst_cap);

/* Name of the container shape, for the diagnostics line. */
const char *mcr_container_kind(const mcr_container *c);

#endif /* MCR_CONTAINER_H */
