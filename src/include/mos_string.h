/* MasstelOS - freestanding string and memory helpers. */
#ifndef MOS_STRING_H
#define MOS_STRING_H

#include "mos_types.h"

void  *mos_memcpy(void *dst, const void *src, size_t n);
void  *mos_memset(void *dst, int value, size_t n);
void  *mos_memmove(void *dst, const void *src, size_t n);
int    mos_memcmp(const void *a, const void *b, size_t n);

size_t mos_strlen(const char *s);
int    mos_strcmp(const char *a, const char *b);
int    mos_strncmp(const char *a, const char *b, size_t n);
size_t mos_strlcpy(char *dst, const char *src, size_t cap);
size_t mos_strlcat(char *dst, const char *src, size_t cap);

/* Writes a decimal representation, always NUL-terminated. Returns length. */
size_t mos_utoa(u32 value, char *out, size_t cap);
size_t mos_itoa(s32 value, char *out, size_t cap);

#endif /* MOS_STRING_H */
