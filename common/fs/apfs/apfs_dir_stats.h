/*
 * FPFS directory statistics on a writable Ace 6 Data volume.
 */
#ifndef _MISCFS_APFS_APFS_DIR_STATS_H_
#define _MISCFS_APFS_APFS_DIR_STATS_H_

#include "apfs_fsw.h"

#define APFS_DIR_STATS_XATTR "com.hakios.ace6.dir-stats"

int apfs_dir_stats_open(struct apfs_wvol *v);
int apfs_dir_stats_enable(struct apfs_wvol *v, uint64_t dir, bool *changed);

/* Update maintained ancestors of the old and new parent (zero = no parent). */
int apfs_dir_stats_move(struct apfs_wvol *v, uint64_t from, uint64_t to, uint64_t entries, uint64_t bytes);
int apfs_dir_stats_move_directory(struct apfs_wvol *v, uint64_t from, uint64_t to, uint64_t dir);
int apfs_dir_stats_write(struct apfs_wvol *v, uint64_t id, uint64_t parent, uint32_t nlink,
    uint64_t old_bytes, uint64_t new_bytes, bool *changed);

#endif
