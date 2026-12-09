/* MasstelOS - MCR ResourceManager implementation. */
#include "mcr_res.h"

static int name_is(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static void copy_name(char *dst, const char *src)
{
    int i = 0;
    while (i + 1 < MCR_RES_NAME_MAX && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

mcr_status mcr_res_init(mcr_res *r, mcr_mem *mem, const mcr_profile *prof, mcr_fs *fs)
{
    if (r == MOS_NULL || mem == MOS_NULL || prof == MOS_NULL || fs == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    if (prof->res_chunk == 0) {
        return MCR_ERR_ARG;
    }
    r->mem = mem;
    r->fs = fs;
    r->profile = prof;
    r->chunk_size = prof->res_chunk;
    r->chunk = (u8 *)mcr_mem_alloc(mem, MCR_TAG_RES, r->chunk_size);
    if (r->chunk == MOS_NULL) {
        return MCR_ERR_NO_MEM;
    }
    r->cache = MOS_NULL;
    r->cache_len = 0;
    r->cache_valid = 0;
    r->cache_name[0] = '\0';
    r->opens = 0;
    r->bytes_read = 0;
    r->cache_hits = 0;
    r->cache_misses = 0;
    r->evictions = 0;
    r->errors = 0;
    r->ready = 1;
    return MCR_OK;
}

void mcr_res_shutdown(mcr_res *r)
{
    if (r == MOS_NULL) {
        return;
    }
    if (r->cache != MOS_NULL) {
        mcr_mem_pool_put(r->mem, MCR_TAG_RES, r->cache);
        r->cache = MOS_NULL;
    }
    r->cache_valid = 0;
    r->cache_len = 0;
    r->chunk = MOS_NULL;
    r->ready = 0;
}

void mcr_res_cache_drop(mcr_res *r)
{
    if (r == MOS_NULL || !r->ready) {
        return;
    }
    if (r->cache != MOS_NULL) {
        mcr_mem_pool_put(r->mem, MCR_TAG_RES, r->cache);
        r->evictions++;
    }
    r->cache = MOS_NULL;
    r->cache_valid = 0;
    r->cache_len = 0;
    r->cache_name[0] = '\0';
}

mcr_status mcr_res_read(mcr_res *r, const mcr_meta *meta, const char *name,
                        u8 *dst, u32 cap, u32 *out_len)
{
    const mcr_res_entry *e;
    int h;
    u32 got = 0;

    if (out_len != MOS_NULL) {
        *out_len = 0;
    }
    if (r == MOS_NULL || !r->ready || meta == MOS_NULL || name == MOS_NULL || dst == MOS_NULL) {
        return MCR_ERR_ARG;
    }
    e = mcr_meta_find(meta, name);
    if (e == MOS_NULL) {
        r->errors++;
        return MCR_ERR_ARG;
    }
    if (e->size > cap) {
        /* No hidden allocation: the caller sizes the buffer. */
        r->errors++;
        return MCR_ERR_NO_MEM;
    }

    if (r->cache_valid && name_is(r->cache_name, name) && r->cache_len == e->size) {
        u32 i;
        for (i = 0; i < e->size; i++) {
            dst[i] = r->cache[i];
        }
        r->cache_hits++;
        if (out_len != MOS_NULL) {
            *out_len = e->size;
        }
        return MCR_OK;
    }
    r->cache_misses++;

    h = mcr_fs_open_resource(r->fs, meta, name, MOS_NULL);
    if (h < 0) {
        r->errors++;
        return (mcr_status)(-h);
    }
    r->opens++;

    while (got < e->size) {
        u32 want = e->size - got;
        u32 read_now = 0;
        mcr_status st;
        if (want > r->chunk_size) {
            want = r->chunk_size;
        }
        st = mcr_fs_read(r->fs, h, r->chunk, want, &read_now);
        if (st != MCR_OK || read_now == 0) {
            mcr_fs_close(r->fs, h);
            r->errors++;
            return st == MCR_OK ? MCR_ERR_IO : st;
        }
        {
            u32 i;
            for (i = 0; i < read_now; i++) {
                dst[got + i] = r->chunk[i];
            }
        }
        got += read_now;
        r->bytes_read += read_now;
    }
    mcr_fs_close(r->fs, h);

    if (r->profile->cache_enabled && e->size <= (u32)r->chunk_size * 4u) {
        if (r->cache == MOS_NULL && !mcr_mem_low(r->mem)) {
            r->cache = (u8 *)mcr_mem_pool_get(r->mem, MCR_TAG_RES);
        }
        if (r->cache != MOS_NULL && e->size <= r->mem->slot_size) {
            u32 i;
            for (i = 0; i < e->size; i++) {
                r->cache[i] = dst[i];
            }
            r->cache_len = e->size;
            r->cache_valid = 1;
            copy_name(r->cache_name, name);
        } else {
            /* Keep Low Memory Mode honest: no cache growth when RAM is tight. */
            r->cache_valid = 0;
        }
    }

    if (out_len != MOS_NULL) {
        *out_len = got;
    }
    return MCR_OK;
}

mcr_status mcr_res_chunk(mcr_res *r, const mcr_meta *meta, const char *name,
                         u32 *cursor, u8 *dst, u32 cap, u32 *out_len)
{
    const mcr_res_entry *e;
    int h;
    u32 want, read_now = 0;
    mcr_status st;

    if (out_len != MOS_NULL) {
        *out_len = 0;
    }
    if (r == MOS_NULL || !r->ready || meta == MOS_NULL || name == MOS_NULL ||
        cursor == MOS_NULL || dst == MOS_NULL || cap == 0) {
        return MCR_ERR_ARG;
    }
    e = mcr_meta_find(meta, name);
    if (e == MOS_NULL) {
        r->errors++;
        return MCR_ERR_ARG;
    }
    if (*cursor >= e->size) {
        return MCR_OK;   /* finished */
    }
    want = e->size - *cursor;
    if (want > cap) want = cap;
    if (want > r->chunk_size) want = r->chunk_size;

    h = mcr_fs_open(r->fs, r->fs->root, e->offset + *cursor, want, 0);
    if (h < 0) {
        r->errors++;
        return (mcr_status)(-h);
    }
    r->opens++;
    st = mcr_fs_read(r->fs, h, dst, want, &read_now);
    mcr_fs_close(r->fs, h);
    if (st != MCR_OK) {
        r->errors++;
        return st;
    }
    *cursor += read_now;
    r->bytes_read += read_now;
    if (out_len != MOS_NULL) {
        *out_len = read_now;
    }
    return MCR_OK;
}
