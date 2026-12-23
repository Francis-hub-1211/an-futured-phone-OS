/* Francis's OS - FAT12/16/32 on a block device, as the memory card's files.
 *
 * Written from Microsoft's FAT specification (fatgen103). It serves the card
 * interface in mos_sd.h: the files in the root directory (folders are not
 * shown), long names as UTF-8, whole-file write, delete and rename.
 *
 * The card is the user's: every write is ordered so that a power cut leaves
 * at worst unreferenced clusters (which fsck/chkdsk free), never a file that
 * points at someone else's data:
 *   write:  data clusters, then the FAT chain (every copy), then the
 *           directory entry, then the old chain is freed;
 *   rename: one sector write when the new entries fit in the sector of the
 *           old ones; otherwise the new entries first, then the old ones are
 *           marked deleted (a cut in between leaves two names for the same
 *           data, as Linux vfat can; delete then keeps the clusters while
 *           another name still uses them);
 *   delete: the entries first, then the chain.
 * A file's entries (long name and short entry) are always written within one
 * sector, so a create is a single sector write.
 * On FAT32 the FSInfo free count is set to "unknown" (0xFFFFFFFF) before the
 * first change, as the specification allows, so it is never wrong.
 * tests/fat/run.py cuts the power after every sector write of a script and
 * checks the card each time.
 *
 * Sectors are 512 bytes. exFAT (cards over 32 GB as sold) is not read:
 * mount reports MOS_FAT_ERR_FS and the card stays hidden.
 * tools/mkfatimg.py and tools/fatcheck.py are an independent formatter and
 * checker used by the tests.
 */
#ifndef MOS_FAT_H
#define MOS_FAT_H

#include "mos_sd.h"
#include "mos_types.h"

#define MOS_FAT_SECTOR 512
#define MOS_FAT_MAX_FILES 256

typedef struct mos_blockdev {
    /* Reads / writes one 512-byte sector. 0 on success. write may be NULL
     * for a read-only device. */
    int (*read)(void *ctx, u32 lba, u8 *buf);
    int (*write)(void *ctx, u32 lba, const u8 *buf);
    void *ctx;
} mos_blockdev;

enum {
    MOS_FAT_OK = 0,
    MOS_FAT_ERR_IO = -1,     /* a sector could not be read or written */
    MOS_FAT_ERR_FS = -2,     /* no FAT file system (or exFAT, NTFS, ...) */
    MOS_FAT_ERR_FULL = -3,   /* no free cluster, or no room in the root */
    MOS_FAT_ERR_NAME = -4,   /* no such file, or the name cannot be stored */
    MOS_FAT_ERR_RO = -5,     /* the device cannot write */
};

typedef struct {
    char name[MOS_SD_NAME_LEN];  /* UTF-8 */
    u32 size;
    u32 first;                   /* first cluster, 0 for an empty file */
    u32 slot;                    /* index of the short entry in the root */
    u8 lfn;                      /* long-name entries just before it */
    u8 attr;
} mos_fat_file;

typedef struct {
    const mos_blockdev *dev;
    int type;                    /* 12, 16, 32; 0 = not mounted */
    u32 part_lba;                /* first sector of the file system */
    u32 fat_lba, fat_secs, nfats;
    u32 root_lba, root_secs;     /* FAT12/16 fixed root directory */
    u32 root_clus;               /* FAT32 root directory */
    u32 data_lba, spc, clusters;
    u32 fsinfo_lba;              /* 0: none */
    u32 free_hint;
    int fsinfo_unknown;          /* FSInfo already marked "unknown" */
    /* one cached FAT sector (mirrored to every copy on flush) and one cached
     * sector for directories and file data */
    u8 fat_buf[MOS_FAT_SECTOR];
    u32 fat_lba_cached;          /* sector index within the FAT, ~0 = none */
    int fat_dirty;
    u8 buf[MOS_FAT_SECTOR];
    u32 buf_lba;                 /* ~0 = none */
    /* the listing of the root directory */
    int count;
    int skipped;                 /* files not listed: name too long, or list full */
    mos_fat_file files[MOS_FAT_MAX_FILES];
    /* last root-directory cluster looked up (FAT32): index and cluster */
    u32 dir_ci, dir_c;
    int io_error;                /* set by any failed sector access */
    /* sequential read cursor */
    int cur_file;
    u32 cur_index;               /* cluster number within the file */
    u32 cur_cluster;
    /* time stamp for new entries, FAT format */
    u16 date, time;
    int last_error;
} mos_fat;

/* Finds the file system (on a partition of an MBR, or the whole device) and
 * reads the root directory. MOS_FAT_OK or a negative MOS_FAT_ERR_*. */
int mos_fat_mount(mos_fat *fs, const mos_blockdev *dev);
/* Re-reads the root directory (after the card was changed elsewhere). */
int mos_fat_rescan(mos_fat *fs);
void mos_fat_set_clock(mos_fat *fs, int year, int month, int day, int hour, int minute,
                       int second);

/* The mos_sd_ops for a mounted volume; ctx is the mos_fat. Read-only ops
 * (no write/remove/rename) when the device has no write. */
const mos_sd_ops *mos_fat_sd_ops(const mos_fat *fs);

/* Direct calls, same meaning as the mos_sd_ops ones. */
int mos_fat_find(mos_fat *fs, const char *name);
int mos_fat_read(mos_fat *fs, const char *name, u32 off, u8 *dst, u32 len);
int mos_fat_write(mos_fat *fs, const char *name, const u8 *src, u32 len);
int mos_fat_remove(mos_fat *fs, const char *name);
int mos_fat_rename(mos_fat *fs, const char *from, const char *to);
/* Free clusters (scans the FAT) and the cluster size in bytes. */
u32 mos_fat_free_clusters(mos_fat *fs);
u32 mos_fat_cluster_bytes(const mos_fat *fs);

#endif /* MOS_FAT_H */
