#include "mos_image.h"

#include "mos_string.h"

int mos_image_parse(mos_image *img, const u8 *base, u32 size)
{
    u8 magic[8];

    img->base = base;
    img->size = size;
    img->count = 0;
    img->valid = 0;

    if (base == MOS_NULL || size < MOS_IMAGE_HEADER_SIZE) {
        return 0;
    }
    mos_memcpy(magic, base, sizeof(magic));
    if (mos_memcmp(magic, MOS_IMAGE_MAGIC, sizeof(magic)) != 0) {
        return 0;
    }
    if (mos_read_u32(base + 8) != MOS_IMAGE_VERSION) {
        return 0;
    }
    const u32 count = mos_read_u32(base + 12);
    const u32 entries = mos_read_u32(base + 16);
    const u32 declared_size = mos_read_u32(base + 20);

    if (count > MOS_IMAGE_MAX_GAMES) {
        return 0;
    }
    if (entries < MOS_IMAGE_HEADER_SIZE || entries > size) {
        return 0;
    }
    if (count > 0 && (u64)entries + (u64)count * MOS_IMAGE_ENTRY_SIZE > size) {
        return 0;
    }
    if (declared_size != size) {
        /* A size mismatch means the uploader truncated the blob. Refuse it
         * instead of walking past the end of RAM. */
        return 0;
    }

    img->count = count;
    img->valid = 1;
    return 1;
}

static const u8 *entry_bytes(const mos_image *img, u32 index)
{
    if (!img->valid || index >= img->count) {
        return MOS_NULL;
    }
    const u32 entries = mos_read_u32(img->base + 16);
    return img->base + entries + index * MOS_IMAGE_ENTRY_SIZE;
}

const mos_game_entry *mos_image_entry(const mos_image *img, u32 index)
{
    static mos_game_entry scratch;
    const u8 *raw = entry_bytes(img, index);
    if (raw == MOS_NULL) {
        return MOS_NULL;
    }
    mos_memset(&scratch, 0, sizeof(scratch));
    mos_memcpy(scratch.name, raw, MOS_IMAGE_NAME_LEN);
    scratch.name[MOS_IMAGE_NAME_LEN - 1] = '\0';
    scratch.offset = mos_read_u32(raw + 32);
    scratch.size = mos_read_u32(raw + 36);
    if (scratch.offset > img->size || scratch.size > img->size - scratch.offset) {
        return MOS_NULL;
    }
    return &scratch;
}

const u8 *mos_image_blob(const mos_image *img, const mos_game_entry *entry, u32 *out_size)
{
    if (entry == MOS_NULL || img->base == MOS_NULL) {
        return MOS_NULL;
    }
    if (entry->offset > img->size || entry->size > img->size - entry->offset) {
        return MOS_NULL;
    }
    if (out_size != MOS_NULL) {
        *out_size = entry->size;
    }
    return img->base + entry->offset;
}
