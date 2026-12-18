/* Francis's OS - memory card access (see mos_sd.h). */
#include "mos_sd.h"

#include "mos_string.h"

static const mos_sd_ops *g_ops;
static void *g_ctx;

void mos_sd_set_ops(const mos_sd_ops *ops, void *ctx)
{
    g_ops = ops;
    g_ctx = ctx;
}

int mos_sd_present(void)
{
    return g_ops != MOS_NULL && g_ops->present != MOS_NULL && g_ops->present(g_ctx) ? 1 : 0;
}

int mos_sd_count(void)
{
    if (!mos_sd_present() || g_ops->count == MOS_NULL) {
        return 0;
    }
    const int n = g_ops->count(g_ctx);
    return n < 0 ? 0 : n;
}

int mos_sd_entry(int index, char *name, int cap, u32 *size)
{
    if (name == MOS_NULL || cap <= 0) {
        return 0;
    }
    name[0] = '\0';
    if (size != MOS_NULL) {
        *size = 0;
    }
    if (!mos_sd_present() || g_ops->entry == MOS_NULL || index < 0) {
        return 0;
    }
    u32 sz = 0;
    if (!g_ops->entry(g_ctx, index, name, cap, &sz)) {
        name[0] = '\0';
        return 0;
    }
    name[cap - 1] = '\0'; /* never trust a platform to terminate */
    if (size != MOS_NULL) {
        *size = sz;
    }
    return 1;
}

int mos_sd_find(const char *name, u32 *size)
{
    if (name == MOS_NULL) {
        return 0;
    }
    const int n = mos_sd_count();
    char got[MOS_SD_NAME_LEN];
    for (int i = 0; i < n; i++) {
        u32 sz;
        if (mos_sd_entry(i, got, sizeof(got), &sz) && mos_strcmp(got, name) == 0) {
            if (size != MOS_NULL) {
                *size = sz;
            }
            return 1;
        }
    }
    return 0;
}

int mos_sd_read(const char *name, u32 off, u8 *dst, u32 len)
{
    if (!mos_sd_present() || g_ops->read == MOS_NULL || name == MOS_NULL ||
        (dst == MOS_NULL && len > 0)) {
        return -1;
    }
    return g_ops->read(g_ctx, name, off, dst, len);
}

int mos_sd_write(const char *name, const u8 *src, u32 len)
{
    if (!mos_sd_present() || g_ops->write == MOS_NULL || name == MOS_NULL ||
        (src == MOS_NULL && len > 0)) {
        return -1;
    }
    return g_ops->write(g_ctx, name, src, len);
}

int mos_sd_is_vxp(const char *name)
{
    if (name == MOS_NULL) {
        return 0;
    }
    const size_t n = mos_strlen(name);
    if (n < 5) {
        return 0;
    }
    const char *e = name + n - 4;
    return e[0] == '.' && (e[1] | 0x20) == 'v' && (e[2] | 0x20) == 'x' && (e[3] | 0x20) == 'p';
}

int mos_sd_can_remove(void)
{
    return mos_sd_present() && g_ops->remove != MOS_NULL;
}

int mos_sd_can_rename(void)
{
    return mos_sd_present() && g_ops->rename != MOS_NULL;
}

int mos_sd_remove(const char *name)
{
    if (!mos_sd_can_remove() || name == MOS_NULL || name[0] == '\0') {
        return -1;
    }
    return g_ops->remove(g_ctx, name);
}

int mos_sd_name_ok(const char *name)
{
    if (name == MOS_NULL || name[0] == '\0' || name[0] == '.' || name[0] == ' ') {
        return 0;
    }
    const size_t n = mos_strlen(name);
    if (n >= MOS_SD_NAME_LEN) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        const unsigned char c = (unsigned char)name[i];
        if (c < 0x20 || c == 0x7F || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|') {
            return 0;
        }
    }
    return 1;
}

int mos_sd_rename(const char *from, const char *to)
{
    if (!mos_sd_can_rename() || from == MOS_NULL || !mos_sd_name_ok(to) ||
        mos_strcmp(from, to) == 0 || !mos_sd_find(from, MOS_NULL) || mos_sd_find(to, MOS_NULL)) {
        return -1;
    }
    return g_ops->rename(g_ctx, from, to);
}
