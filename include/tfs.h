/* tFS - tOS Filesystem
 * Copyright (C) 2026 tOS Contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as
 * published by the Free Software Foundation, either version 3 of the
 * License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Affero General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public
 * License along with this program.  If not, see
 * <https://www.gnu.org/licenses/>.
 */
#ifndef TFS_H
#define TFS_H

#include <stdint.h>
#include <stddef.h>

#define TFS_MAGIC          0x54465301
#define TFS_BLOCK_SIZE     4096
#define TFS_MAX_VOLUME     64
#define TFS_UUID_LEN       16
#define TFS_MAX_NAME       255
#define TFS_DIR_PAD        8
#define TFS_SUPERBLOCK_BLK 1
#define TFS_INODE_BMP_BLK  2
#define TFS_BLOCK_BMP_BLK  3
#define TFS_INODE_SIZE     256
#define TFS_INODES_PER_BLK (TFS_BLOCK_SIZE / TFS_INODE_SIZE)
#define TFS_DIRECT_BLOCKS  12
#define TFS_INLINE_MAX     60
#define TFS_MAX_INODES     65536
#define TFS_ROOT_INODE     2
#define TFS_SB_CKSUM_SIZE  144

enum tfs_state {
    TFS_STATE_CLEAN = 0,
    TFS_STATE_DIRTY = 1,
    TFS_STATE_ERROR = 2
};

enum tfs_filetype {
    TFS_FT_UNKNOWN  = 0,
    TFS_FT_FILE     = 1,
    TFS_FT_DIR      = 2,
    TFS_FT_SYMLINK  = 3
};

enum tfs_perms {
    TFS_PERM_X   = 1,
    TFS_PERM_W   = 2,
    TFS_PERM_R   = 4,
    TFS_PERM_RW  = 6,
    TFS_PERM_RWX = 7
};

typedef struct __attribute__((packed)) tfs_superblock {
    uint32_t magic;
    uint32_t version;
    uint64_t total_blocks;
    uint64_t free_blocks;
    uint32_t total_inodes;
    uint32_t free_inodes;
    uint32_t inode_bmp_blk;
    uint32_t block_bmp_blk;
    uint32_t inode_table_blk;
    uint32_t root_inode;
    uint32_t state;
    uint32_t mount_count;
    uint32_t mount_time;
    uint32_t last_check;
    uint8_t  uuid[TFS_UUID_LEN];
    char     volume[TFS_MAX_VOLUME];
    uint32_t checksum;
    uint8_t  padding[3948];
} tfs_superblock_t;

typedef struct __attribute__((packed)) tfs_inode {
    uint16_t mode;
    uint16_t uid;
    uint16_t gid;
    uint16_t link_count;
    uint32_t size;
    uint32_t atime;
    uint32_t mtime;
    uint32_t ctime;
    uint16_t flags;
    uint16_t pad;
    uint32_t blocks;
    union {
        struct { uint32_t direct[TFS_DIRECT_BLOCKS]; } ptr;
        uint8_t inline_data[TFS_INLINE_MAX];
    } u;
    uint32_t indirect;
    uint32_t double_indirect;
    uint32_t checksum;
    uint8_t  padding[152];
} tfs_inode_t;

typedef struct __attribute__((packed)) tfs_dentry {
    uint32_t inode;
    uint16_t entry_len;
    uint16_t name_len;
    uint8_t  file_type;
    char     name[TFS_MAX_NAME];
} tfs_dentry_t;

/* compile-time size assertions */
typedef char _tfs_size_sb[sizeof(tfs_superblock_t) == TFS_BLOCK_SIZE ? 1 : -1];
typedef char _tfs_size_inode[sizeof(tfs_inode_t) == TFS_INODE_SIZE ? 1 : -1];
typedef char _tfs_size_ino_per_blk[(TFS_BLOCK_SIZE / TFS_INODE_SIZE) == TFS_INODES_PER_BLK ? 1 : -1];

typedef struct tfs {
    tfs_superblock_t sb;
    int fd;
    int dirty;
} tfs_t;

int  tfs_mount(tfs_t *fs, const char *device);
int  tfs_umount(tfs_t *fs);
int  tfs_format(const char *device, uint64_t blocks, const char *volume);

int  tfs_inode_alloc(tfs_t *fs);
int  tfs_inode_free(tfs_t *fs, uint32_t ino);
int  tfs_inode_read(tfs_t *fs, uint32_t ino, tfs_inode_t *inode);
int  tfs_inode_write(tfs_t *fs, uint32_t ino, tfs_inode_t *inode);

int  tfs_block_alloc(tfs_t *fs);
int  tfs_block_free(tfs_t *fs, uint32_t blk);
int  tfs_block_read(tfs_t *fs, uint32_t blk, void *buf);
int  tfs_block_write(tfs_t *fs, uint32_t blk, void *buf);
int  tfs_block_zero(tfs_t *fs, uint32_t blk);

int  tfs_read_data(tfs_t *fs, tfs_inode_t *inode, void *buf, uint32_t size, uint32_t offset);
int  tfs_write_data(tfs_t *fs, tfs_inode_t *inode, const void *buf, uint32_t size, uint32_t offset);

int  tfs_lookup(tfs_t *fs, uint32_t dir_ino, const char *name, uint32_t *ino);
int  tfs_readdir(tfs_t *fs, uint32_t dir_ino, uint32_t *offset, tfs_dentry_t *dent);
int  tfs_link(tfs_t *fs, uint32_t dir_ino, const char *name, uint32_t ino, int filetype);
int  tfs_unlink(tfs_t *fs, uint32_t dir_ino, const char *name);
int  tfs_mkdir(tfs_t *fs, uint32_t parent_ino, const char *name);
int  tfs_creat(tfs_t *fs, uint32_t dir_ino, const char *name);

int  tfs_symlink(tfs_t *fs, uint32_t dir_ino, const char *name, const char *target);
int  tfs_readlink(tfs_t *fs, uint32_t ino, char *buf, uint32_t size);

uint32_t tfs_checksum(const void *data, uint32_t len);
int resolve_block_ptr(tfs_t *fs, tfs_inode_t *inode, uint32_t block_idx, uint32_t *phys_blk, int alloc);
int sb_sync(tfs_t *fs);

#endif
