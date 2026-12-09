/* MasstelOS - MCR ResourceManager.
 *
 * Reads a section of the app image on demand, in chunks whose size comes from
 * the active profile (512 B at 48 MB, 1 KB at 64 MB, 4 KB on HOST). The whole
 * resource is never staged in RAM: a caller that wants a 200 KB image gets it
 * through repeated reads, and the caller's buffer cap is checked first.
 *
 * When profile->cache_enabled is set, the manager keeps exactly ONE decoded
 * resource in a pool slot (a one-entry cache; a real LRU is not worth its
 * bookkeeping for a single-app device). Under Low Memory Mode it drops that
 * cache instead of growing it.
 */
#ifndef MCR_RES_H
#define MCR_RES_H

#include "mcr.h"
#include "mcr_fs.h"
#include "mcr_mem.h"
#include "mcr_vxp.h"

typedef struct {
    mcr_mem *mem;
    mcr_fs *fs;
    const mcr_profile *profile;
    u8 *chunk;          /* chunk buffer from the arena, profile->res_chunk  */
    u16 chunk_size;
    /* One-entry cache. */
    u8 *cache;
    u32 cache_len;
    char cache_name[MCR_RES_NAME_MAX];
    u8 cache_valid;
    /* Stats. */
    u32 opens;
    u32 bytes_read;
    u32 cache_hits;
    u32 cache_misses;
    u32 evictions;
    u32 errors;
    u8 ready;
} mcr_res;

mcr_status mcr_res_init(mcr_res *r, mcr_mem *mem, const mcr_profile *prof, mcr_fs *fs);
void mcr_res_shutdown(mcr_res *r);

/* Reads a whole resource into dst (cap bytes). Refuses when the resource does
 * not fit: MCR never allocates the resource itself.
 * out_len gets the bytes written. */
mcr_status mcr_res_read(mcr_res *r, const mcr_meta *meta, const char *name,
                        u8 *dst, u32 cap, u32 *out_len);

/* Streams one chunk of a resource. *cursor is the byte offset inside the
 * resource and is advanced. out_len == 0 means finished. */
mcr_status mcr_res_chunk(mcr_res *r, const mcr_meta *meta, const char *name,
                         u32 *cursor, u8 *dst, u32 cap, u32 *out_len);

/* Drops the cached resource (also called under Low Memory Mode). */
void mcr_res_cache_drop(mcr_res *r);

#endif /* MCR_RES_H */
