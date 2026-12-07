/* MasstelOS - basic types.
 *
 * Deliberately tiny: everything is fixed width so the same sources build for
 * host tests (x86_64) and for the ARM payload (armv7-a, freestanding).
 */
#ifndef MOS_TYPES_H
#define MOS_TYPES_H

#include <stddef.h>
#include <stdint.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t   s8;
typedef int16_t  s16;
typedef int32_t  s32;
typedef int64_t  s64;

#ifndef MOS_NULL
#define MOS_NULL ((void *)0)
#endif

#define MOS_ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* Little-endian readers. The payload must not assume unaligned access is
 * allowed, and the host tests feed it arbitrary byte buffers. */
static inline u16 mos_read_u16(const u8 *p)
{
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}

static inline u32 mos_read_u32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

/* Java class files are big-endian; the MOSIMG01 image format is little-endian. */
static inline u16 mos_read_be16(const u8 *p)
{
    return (u16)(((u16)p[0] << 8) | (u16)p[1]);
}

static inline u32 mos_read_be32(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
}

#endif /* MOS_TYPES_H */
