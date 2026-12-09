/* MasstelOS - MCR FileSystemBridge.
 *
 * The platform HAL has no file API (mos_platform.h has settings_read/write for
 * one 29-byte blob, nothing else), so MCR defines the smallest source it needs
 * and takes it from the caller:
 *
 *     u32 read(ctx, offset, dst, len)   -> bytes read, 0 on error/EOF
 *     u32 write(ctx, offset, src, len)  -> bytes written, 0 for read-only
 *
 * A source is not a filesystem. It is an adapter: the VXP file itself, an
 * SD card path provided later, or the in-memory blob the tests use. Nothing in
 * MCR assumes a full file can be staged in RAM - every read carries an offset
 * and a length, and handles have a small fixed table.
 */
#ifndef MCR_FS_H
#define MCR_FS_H

#include "mcr.h"
#include "mcr_vxp.h"

typedef struct {
    void *ctx;
    u32 size;
    /* Both return the byte count actually moved, never more than len. */
    u32 (*read)(void *ctx, u32 offset, u8 *dst, u32 len);
    u32 (*write)(void *ctx, u32 offset, const u8 *src, u32 len);
} mcr_fs_source;

typedef struct {
    u8 used;
    u8 writable;
    u16 reserved;
    u32 pos;
    u32 limit;
    const mcr_fs_source *src;
} mcr_fs_file;

typedef struct {
    const mcr_fs_source *root;   /* the app image, read-only               */
    mcr_fs_file files[MCR_MAX_FILES];
    u32 opens;
    u32 reads;
    u32 writes;
    u32 bytes_read;
    u32 bytes_written;
    u32 errors;
    u8 ready;
} mcr_fs;

mcr_status mcr_fs_init(mcr_fs *fs, const mcr_fs_source *root);
void mcr_fs_shutdown(mcr_fs *fs);

/* Opens [offset, offset+len) of a source. Returns a handle >= 0 or a negative
 * mcr_status. The range is checked against the source size here. */
int mcr_fs_open(mcr_fs *fs, const mcr_fs_source *src, u32 offset, u32 len, int writable);
mcr_status mcr_fs_close(mcr_fs *fs, int handle);
/* Reads up to len bytes at the current position. out_read may be null. */
mcr_status mcr_fs_read(mcr_fs *fs, int handle, u8 *dst, u32 len, u32 *out_read);
mcr_status mcr_fs_write(mcr_fs *fs, int handle, const u8 *src, u32 len, u32 *out_written);
mcr_status mcr_fs_seek(mcr_fs *fs, int handle, u32 pos);
u32 mcr_fs_tell(const mcr_fs *fs, int handle);

/* Convenience: opens one resource record of the parsed image. */
int mcr_fs_open_resource(mcr_fs *fs, const mcr_meta *meta, const char *name, u32 *out_size);

/* Builds a read-only source over a memory buffer (used for the app image and
 * by the tests). Non-static so the caller can keep the ctx alive. */
void mcr_fs_source_from_memory(mcr_fs_source *src, const u8 *data, u32 size);

#endif /* MCR_FS_H */
