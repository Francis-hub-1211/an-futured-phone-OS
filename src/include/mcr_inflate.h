/* MasstelOS - MCR DEFLATE/zlib decoder.
 *
 * Written from RFC 1950 (zlib) and RFC 1951 (DEFLATE). No third-party code.
 *
 * Design constraints for the phone:
 *   - no libc, no malloc: the caller owns the output buffer,
 *   - no 32 KiB window copy: the output buffer is the history, so a byte at
 *     distance d is out[pos - 1 - d]; this works because MCR always decodes a
 *     whole stream into one contiguous buffer,
 *   - every read and every write is bounds checked; a corrupt file returns a
 *     status, it never walks off a buffer,
 *   - no recursion, no static state: re-entrant and usable in a test harness.
 *
 * Speed: the Huffman decode walks one bit per level (puff style). It is slower
 * than a lookup table but it is small and easy to audit. Measured on the host:
 * see docs/mcr/MCR_CONTAINER_IMPLEMENTATION.md.
 */
#ifndef MCR_INFLATE_H
#define MCR_INFLATE_H

#include "mcr.h"

/* Incremental Adler-32, as specified by RFC 1950. Start with 1. */
u32 mcr_adler32(u32 adler, const u8 *data, u32 len);

/* Decodes one zlib stream (header + deflate + adler32) from `in` into `out`.
 *
 * in_len      bytes available at `in`
 * out_cap     bytes available at `out`
 * out_len     set to the number of bytes written (may be null)
 * in_used     set to the number of input bytes consumed, so a container can
 *             walk from one stream to the next (may be null)
 *
 * Returns MCR_OK, MCR_ERR_FORMAT (bad header, bad block, bad checksum),
 * MCR_ERR_RANGE (input ended early) or MCR_ERR_LIMIT (out_cap too small).
 * Output written before a failure is defined but the stream is not valid. */
mcr_status mcr_inflate_zlib(const u8 *in, u32 in_len, u8 *out, u32 out_cap,
                            u32 *out_len, u32 *in_used);

/* Same, but stops after `max_out` bytes and reports how much input that took.
 * Used to size a stream without allocating its output. Returns MCR_OK when the
 * stream ended, MCR_ERR_LIMIT when it stopped on the cap (not an error: the
 * caller asked for it) and the other codes as above. */
mcr_status mcr_inflate_measure(const u8 *in, u32 in_len, u32 max_out,
                               u32 *out_len, u32 *in_used);

#endif /* MCR_INFLATE_H */
