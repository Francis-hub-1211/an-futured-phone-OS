/* MasstelOS - game image format ("MOSIMG01").
 *
 * The payload itself is loaded by the USB uploader; the game image is loaded at
 * a fixed address next to it (MOS_IMAGE_BASE). Keeping games out of the payload
 * means the PC tool can rebuild the image without recompiling the OS.
 *
 * Layout (all little-endian):
 *   offset 0   char     magic[8]   "MOSIMG01"
 *   offset 8   u32      version    currently 1
 *   offset 12  u32      count      number of game entries
 *   offset 16  u32      entries    byte offset of the entry table
 *   offset 20  u32      total_size image size in bytes
 *   entries: count * 40 bytes
 *   0  char  name[32]  NUL-padded, ASCII, folded to uppercase when drawn
 *   32 u32   offset    byte offset of the class blob inside the image
 *   36 u32   size      blob size in bytes
 */
#ifndef MOS_IMAGE_H
#define MOS_IMAGE_H

#include "mos_types.h"

#define MOS_IMAGE_MAGIC "MOSIMG01"
#define MOS_IMAGE_VERSION 1u
#define MOS_IMAGE_HEADER_SIZE 24u
#define MOS_IMAGE_ENTRY_SIZE 40u
#define MOS_IMAGE_NAME_LEN 32
#define MOS_IMAGE_MAX_GAMES 128

typedef struct {
    char name[MOS_IMAGE_NAME_LEN];
    u32 offset;
    u32 size;
} mos_game_entry;

typedef struct {
    const u8 *base;
    u32 size;
    u32 count;
    u8 valid;
} mos_image;

/* Returns 1 when the buffer holds a valid image, 0 otherwise. On failure the
 * struct is zeroed but its base/size are still recorded for diagnostics. */
int mos_image_parse(mos_image *img, const u8 *base, u32 size);

/* NULL when index is out of range or the image is invalid. Entry offsets are
 * validated against the image size, so a truncated image yields NULL too. */
const mos_game_entry *mos_image_entry(const mos_image *img, u32 index);

const u8 *mos_image_blob(const mos_image *img, const mos_game_entry *entry, u32 *out_size);

#endif /* MOS_IMAGE_H */
