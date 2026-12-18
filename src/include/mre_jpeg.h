/* Francis's OS - baseline JPEG decoder for MRE images (src/mcr/runtime/mre_jpeg.c).
 * Freestanding, integer only. */
#ifndef MRE_JPEG_H
#define MRE_JPEG_H

#include "mcr.h"

typedef void (*mre_jpeg_sink)(void *ctx, u32 x, u32 y, u8 r, u8 g, u8 b, u8 a);

/* Width and height from the frame header; 0 when this is not a JPEG. */
int mre_jpeg_size(const u8 *data, u32 len, u32 *w, u32 *h);
/* Bytes of work memory mre_jpeg_decode needs for this file; 0 if not a JPEG. */
u32 mre_jpeg_work_bytes(const u8 *data, u32 len);
/* Decodes every pixel to sink (alpha always 255). work must be 4-byte
 * aligned. On failure *why names the reason (a string literal). */
mcr_status mre_jpeg_decode(const u8 *data, u32 len, u8 *work, u32 work_bytes,
                           mre_jpeg_sink sink, void *ctx, const char **why);

#endif
