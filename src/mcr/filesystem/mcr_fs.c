/* MasstelOS - MCR FileSystemBridge implementation. */
#include "mcr_fs.h"

/* ---- memory source ------------------------------------------------------- */

typedef struct {
    const u8 *data;
    u32 size;
} mcr_mem_src;

static u32 mem_read(void *ctx, u32 offset, u8 *dst, u32 len)
{
    mcr_mem_src *m = (mcr_mem_src *)ctx;
    u32 i;

    if (m == MOS_NULL || dst == MOS_NULL || offset >= m->size) {
        return 0;
    }
    if (len > m->size - offset) {
        len = m->size - offset;
    }
    for (i = 0; i < len; i++) {
        dst[i] = m->data[offset + i];
    }
    return len;
}

static u32 mem_write(void *ctx, u32 offset, const u8 *src, u32 len)
{
    (void)ctx;
    (void)offset;
    (void)src;
    (void)len;
    return 0;   /* memory sources handed to MCR are read-only images */
}

/* The ctx has to outlive the source, so the caller stores it. One static slot
 * keeps the API honest without a hidden allocation: MCR mounts one image. */
static mcr_mem_src g_mem_src;

void mcr_fs_source_from_memory(mcr_fs_source *src, const u8 *data, u32 size)
{
    if (src == MOS_NULL) {
        return;
    }
    g_mem_src.data = data;
    g_mem_src.size = size;
    src->ctx = &g_mem_src;
    src->size = size;
    src->read = mem_read;
    src->write = mem_write;
}

/* ---- bridge -------------------------------------------------------------- */

mcr_status mcr_fs_init(mcr_fs *fs, const mcr_fs_source *root)
{
    int i;
    if (fs == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    fs->root = root;
    for (i = 0; i < MCR_MAX_FILES; i++) {
        fs->files[i].used = 0;
        fs->files[i].src = MOS_NULL;
        fs->files[i].pos = 0;
        fs->files[i].limit = 0;
        fs->files[i].writable = 0;
    }
    fs->opens = 0;
    fs->reads = 0;
    fs->writes = 0;
    fs->bytes_read = 0;
    fs->bytes_written = 0;
    fs->errors = 0;
    fs->ready = 1;
    return MCR_OK;
}

void mcr_fs_shutdown(mcr_fs *fs)
{
    int i;
    if (fs == MOS_NULL) {
        return;
    }
    for (i = 0; i < MCR_MAX_FILES; i++) {
        fs->files[i].used = 0;
    }
    fs->root = MOS_NULL;
    fs->ready = 0;
}

int mcr_fs_open(mcr_fs *fs, const mcr_fs_source *src, u32 offset, u32 len, int writable)
{
    int i;

    if (fs == MOS_NULL || !fs->ready || src == MOS_NULL || src->read == MOS_NULL) {
        return -MCR_ERR_ARG;
    }
    if (offset > src->size || len > src->size - offset) {
        fs->errors++;
        return -MCR_ERR_RANGE;
    }
    if (writable && src->write == MOS_NULL) {
        fs->errors++;
        return -MCR_ERR_UNSUPPORTED;
    }
    for (i = 0; i < MCR_MAX_FILES; i++) {
        if (!fs->files[i].used) {
            fs->files[i].used = 1;
            fs->files[i].writable = (u8)(writable != 0);
            fs->files[i].pos = offset;
            fs->files[i].limit = offset + len;
            fs->files[i].src = src;
            fs->opens++;
            return i;
        }
    }
    fs->errors++;
    return -MCR_ERR_LIMIT;
}

mcr_status mcr_fs_close(mcr_fs *fs, int handle)
{
    if (fs == MOS_NULL || handle < 0 || handle >= MCR_MAX_FILES) {
        return MCR_ERR_ARG;
    }
    if (!fs->files[handle].used) {
        return MCR_ERR_STATE;
    }
    fs->files[handle].used = 0;
    fs->files[handle].src = MOS_NULL;
    return MCR_OK;
}

mcr_status mcr_fs_read(mcr_fs *fs, int handle, u8 *dst, u32 len, u32 *out_read)
{
    mcr_fs_file *f;
    u32 got;

    if (out_read != MOS_NULL) {
        *out_read = 0;
    }
    if (fs == MOS_NULL || dst == MOS_NULL || handle < 0 || handle >= MCR_MAX_FILES) {
        return MCR_ERR_ARG;
    }
    f = &fs->files[handle];
    if (!f->used || f->src == MOS_NULL) {
        fs->errors++;
        return MCR_ERR_STATE;
    }
    if (f->pos >= f->limit) {
        return MCR_OK;   /* clean EOF: not an error */
    }
    if (len > f->limit - f->pos) {
        len = f->limit - f->pos;
    }
    got = f->src->read(f->src->ctx, f->pos, dst, len);
    if (got == 0) {
        fs->errors++;
        return MCR_ERR_IO;
    }
    f->pos += got;
    fs->reads++;
    fs->bytes_read += got;
    if (out_read != MOS_NULL) {
        *out_read = got;
    }
    return MCR_OK;
}

mcr_status mcr_fs_write(mcr_fs *fs, int handle, const u8 *src, u32 len, u32 *out_written)
{
    mcr_fs_file *f;
    u32 put;

    if (out_written != MOS_NULL) {
        *out_written = 0;
    }
    if (fs == MOS_NULL || src == MOS_NULL || handle < 0 || handle >= MCR_MAX_FILES) {
        return MCR_ERR_ARG;
    }
    f = &fs->files[handle];
    if (!f->used || !f->writable || f->src == MOS_NULL || f->src->write == MOS_NULL) {
        fs->errors++;
        return MCR_ERR_UNSUPPORTED;
    }
    if (len > f->limit - f->pos) {
        len = f->limit - f->pos;
    }
    put = f->src->write(f->src->ctx, f->pos, src, len);
    if (put == 0 && len != 0) {
        fs->errors++;
        return MCR_ERR_IO;
    }
    f->pos += put;
    fs->writes++;
    fs->bytes_written += put;
    if (out_written != MOS_NULL) {
        *out_written = put;
    }
    return MCR_OK;
}

mcr_status mcr_fs_seek(mcr_fs *fs, int handle, u32 pos)
{
    mcr_fs_file *f;

    if (fs == MOS_NULL || handle < 0 || handle >= MCR_MAX_FILES) {
        return MCR_ERR_ARG;
    }
    f = &fs->files[handle];
    if (!f->used) {
        return MCR_ERR_STATE;
    }
    if (pos > f->limit) {
        fs->errors++;
        return MCR_ERR_RANGE;
    }
    f->pos = pos;
    return MCR_OK;
}

u32 mcr_fs_tell(const mcr_fs *fs, int handle)
{
    if (fs == MOS_NULL || handle < 0 || handle >= MCR_MAX_FILES) {
        return 0;
    }
    if (!fs->files[handle].used) {
        return 0;
    }
    return fs->files[handle].pos;
}

int mcr_fs_open_resource(mcr_fs *fs, const mcr_meta *meta, const char *name, u32 *out_size)
{
    const mcr_res_entry *e = mcr_meta_find(meta, name);

    if (out_size != MOS_NULL) {
        *out_size = 0;
    }
    if (e == MOS_NULL) {
        if (fs != MOS_NULL) {
            fs->errors++;
        }
        return -MCR_ERR_ARG;
    }
    if (out_size != MOS_NULL) {
        *out_size = e->size;
    }
    return mcr_fs_open(fs, fs == MOS_NULL ? MOS_NULL : fs->root, e->offset, e->size, 0);
}
