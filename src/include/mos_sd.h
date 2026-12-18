/* Francis's OS - memory card (microSD) access, as the platform provides it.
 *
 * A platform that has a card reader registers its ops with mos_sd_set_ops().
 * One that does not (the TA-1272 payload today: no verified SD/SDIO driver)
 * never registers, so mos_sd_present() is 0 and every UI that depends on the
 * card - the File manager app, VXP shortcuts in Games - stays hidden instead
 * of pretending. The web emulator backs it with a virtual card in the
 * browser; tests use a small in-memory card.
 *
 * The card is a flat list of files (no folders yet). Names are plain ASCII up
 * to MOS_SD_NAME_LEN - 1 characters. Names starting with '.' are OS files
 * (for example MOS_SD_SHORTCUTS) and are not shown to the user.
 */
#ifndef MOS_SD_H
#define MOS_SD_H

#include "mos_types.h"

#define MOS_SD_NAME_LEN 64
/* Hidden file on the card that lists the VXP games launched from it, one file
 * name per line, so their shortcuts in Games survive a reboot - and leave with
 * the card, together with the games themselves. */
#define MOS_SD_SHORTCUTS ".shortcuts"

typedef struct {
    /* 1 when a card is inserted and readable. */
    int (*present)(void *ctx);
    /* Number of files on the card. */
    int (*count)(void *ctx);
    /* File `index` (0..count-1): copies its name (NUL-terminated, truncated to
     * cap) and size. Returns 1, or 0 when index is out of range. */
    int (*entry)(void *ctx, int index, char *name, int cap, u32 *size);
    /* Reads up to len bytes at offset off. Returns bytes read (0 at the end),
     * or -1 if the file does not exist. */
    int (*read)(void *ctx, const char *name, u32 off, u8 *dst, u32 len);
    /* Creates or replaces a whole file. Returns 0 on success, -1 on failure
     * (card read-only, full, or absent). May be NULL for a read-only card. */
    int (*write)(void *ctx, const char *name, const u8 *src, u32 len);
    /* Deletes a file. Returns 0, or -1 (no such file, read-only card). May be
     * NULL: the File manager then does not offer Delete. */
    int (*remove)(void *ctx, const char *name);
    /* Renames a file; `to` does not exist yet (mos_sd_rename checks). Returns 0
     * or -1. May be NULL: no Rename / Change type. */
    int (*rename)(void *ctx, const char *from, const char *to);
} mos_sd_ops;

/* ops == NULL means no card reader. The ops and ctx must outlive their use. */
void mos_sd_set_ops(const mos_sd_ops *ops, void *ctx);

int mos_sd_present(void);
int mos_sd_count(void);
int mos_sd_entry(int index, char *name, int cap, u32 *size);
/* Size of a file by name; returns 1 and sets *size when it exists. */
int mos_sd_find(const char *name, u32 *size);
int mos_sd_read(const char *name, u32 off, u8 *dst, u32 len);
int mos_sd_write(const char *name, const u8 *src, u32 len);
/* 1 when the card can delete / rename files. */
int mos_sd_can_remove(void);
int mos_sd_can_rename(void);
int mos_sd_remove(const char *name);
/* Fails (-1) when `to` already exists, is not a valid name, or from == to. */
int mos_sd_rename(const char *from, const char *to);
/* 1 if name can be a user file on the card: 1..MOS_SD_NAME_LEN-1 bytes, does
 * not start with '.' (OS files) or a space, and has none of / \ : * ? " < > |
 * or control characters. */
int mos_sd_name_ok(const char *name);

/* 1 if name ends in ".vxp" (any case). */
int mos_sd_is_vxp(const char *name);

#endif
