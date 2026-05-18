#include "tfs.h"
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdlib.h>
#include <time.h>

uint32_t tfs_checksum(const void *data, uint32_t len)
{
    uint32_t sum = 0xDEADBEEF;
    const uint8_t *p = (const uint8_t *)data;
    for (uint32_t i = 0; i < len; i++)
        sum = ((sum << 5) | (sum >> 27)) + p[i];
    return sum;
}

int sb_sync(tfs_t *fs)
{
    fs->sb.checksum = 0;
    fs->sb.checksum = tfs_checksum(&fs->sb, TFS_SB_CKSUM_SIZE);
    return tfs_block_write(fs, TFS_SUPERBLOCK_BLK, &fs->sb);
}

int tfs_mount(tfs_t *fs, const char *device)
{
    memset(fs, 0, sizeof(tfs_t));
    fs->fd = open(device, O_RDWR);
    if (fs->fd < 0) return -1;

    if (tfs_block_read(fs, TFS_SUPERBLOCK_BLK, &fs->sb) < 0) {
        close(fs->fd); return -1;
    }

    if (fs->sb.magic != TFS_MAGIC) {
        close(fs->fd); return -1;
    }

    fs->sb.mount_count++;
    fs->sb.state = TFS_STATE_DIRTY;
    fs->dirty = 1;
    sb_sync(fs);
    return 0;
}

int tfs_umount(tfs_t *fs)
{
    if (fs->dirty) {
        fs->sb.state = TFS_STATE_CLEAN;
        sb_sync(fs);
    }
    fs->dirty = 0;
    return close(fs->fd);
}

int tfs_format(const char *device, uint64_t blocks, const char *volume)
{
    int fd = open(device, O_RDWR | O_CREAT, 0644);
    if (fd < 0) return -1;

    uint8_t zero[TFS_BLOCK_SIZE];
    memset(zero, 0, TFS_BLOCK_SIZE);

    for (uint64_t i = 0; i < blocks; i++)
        write(fd, zero, TFS_BLOCK_SIZE);

    tfs_superblock_t sb;
    memset(&sb, 0, sizeof(sb));
    sb.magic = TFS_MAGIC;
    sb.version = 1;
    sb.total_blocks = blocks;
    sb.free_blocks = blocks - 4;
    sb.total_inodes = TFS_MAX_INODES;
    sb.free_inodes = TFS_MAX_INODES - 3;
    sb.inode_bmp_blk = TFS_INODE_BMP_BLK;
    sb.block_bmp_blk = TFS_BLOCK_BMP_BLK;

    uint32_t bmp_blocks = (blocks + TFS_BLOCK_SIZE * 8 - 1) / (TFS_BLOCK_SIZE * 8);
    uint32_t inode_blocks = (TFS_MAX_INODES + TFS_INODES_PER_BLK - 1) / TFS_INODES_PER_BLK;
    sb.inode_table_blk = TFS_BLOCK_BMP_BLK + bmp_blocks;
    sb.root_inode = TFS_ROOT_INODE;
    sb.state = TFS_STATE_CLEAN;
    sb.mount_count = 0;
    sb.mount_time = 0;

    if (volume) {
        int i = 0;
        while (volume[i] && i < TFS_MAX_VOLUME - 1) {
            sb.volume[i] = volume[i]; i++;
        }
    }

    lseek(fd, 0, SEEK_SET);

    sb.checksum = tfs_checksum(&sb, TFS_SB_CKSUM_SIZE);
    lseek(fd, TFS_SUPERBLOCK_BLK * TFS_BLOCK_SIZE, SEEK_SET);
    write(fd, &sb, sizeof(sb));

    uint8_t *imap = calloc(TFS_BLOCK_SIZE, 1);
    for (uint32_t i = 0; i < 3; i++)
        imap[i / 8] |= (1 << (i % 8));
    lseek(fd, TFS_INODE_BMP_BLK * TFS_BLOCK_SIZE, SEEK_SET);
    write(fd, imap, TFS_BLOCK_SIZE);
    free(imap);

    uint8_t *bmap = calloc(bmp_blocks * TFS_BLOCK_SIZE, 1);
    uint32_t data_start = sb.inode_table_blk + inode_blocks;
    for (uint32_t i = 0; i < data_start; i++)
        bmap[i / 8] |= (1 << (i % 8));
    lseek(fd, TFS_BLOCK_BMP_BLK * TFS_BLOCK_SIZE, SEEK_SET);
    write(fd, bmap, bmp_blocks * TFS_BLOCK_SIZE);
    free(bmap);

    tfs_inode_t root;
    memset(&root, 0, sizeof(root));
    root.mode = (TFS_FT_DIR << 12) | (TFS_PERM_RWX << 6) | TFS_PERM_RWX;
    root.uid = 0;
    root.gid = 0;
    root.link_count = 2;
    root.size = 0;
    root.blocks = 0;
    root.ctime = root.mtime = root.atime = time(NULL);

    lseek(fd, (data_start * TFS_BLOCK_SIZE) + (TFS_ROOT_INODE - 1) * TFS_INODE_SIZE, SEEK_SET);
    write(fd, &root, sizeof(root));

    tfs_dentry_t dot;
    memset(&dot, 0, sizeof(dot));
    dot.inode = TFS_ROOT_INODE;
    dot.entry_len = sizeof(tfs_dentry_t);
    dot.name_len = 1;
    dot.file_type = TFS_FT_DIR;
    dot.name[0] = '.';

    tfs_dentry_t dotdot;
    memset(&dotdot, 0, sizeof(dotdot));
    dotdot.inode = TFS_ROOT_INODE;
    dotdot.entry_len = sizeof(tfs_dentry_t);
    dotdot.name_len = 2;
    dotdot.file_type = TFS_FT_DIR;
    dotdot.name[0] = '.'; dotdot.name[1] = '.';

    uint8_t dir_block[TFS_BLOCK_SIZE];
    memset(dir_block, 0, TFS_BLOCK_SIZE);
    memcpy(dir_block, &dot, sizeof(tfs_dentry_t));
    memcpy(dir_block + sizeof(tfs_dentry_t), &dotdot, sizeof(tfs_dentry_t));

    uint32_t root_data_blk = data_start;
    lseek(fd, data_start * TFS_BLOCK_SIZE, SEEK_SET);
    write(fd, dir_block, TFS_BLOCK_SIZE);

    root.size = sizeof(tfs_dentry_t) * 2;
    root.blocks = 1;
    root.u.ptr.direct[0] = root_data_blk;
    lseek(fd, (data_start * TFS_BLOCK_SIZE) + (TFS_ROOT_INODE - 1) * TFS_INODE_SIZE, SEEK_SET);
    write(fd, &root, sizeof(root));

    sb.free_blocks = blocks - data_start - 1;
    sb.free_inodes = TFS_MAX_INODES - 3;
    sb.checksum = tfs_checksum(&sb, TFS_SB_CKSUM_SIZE);
    lseek(fd, TFS_SUPERBLOCK_BLK * TFS_BLOCK_SIZE, SEEK_SET);
    write(fd, &sb, sizeof(sb));

    close(fd);
    return 0;
}

int tfs_block_read(tfs_t *fs, uint32_t blk, void *buf)
{
    if (blk >= fs->sb.total_blocks && fs->sb.total_blocks != 0) return -1;
    lseek(fs->fd, (off_t)blk * TFS_BLOCK_SIZE, SEEK_SET);
    if (read(fs->fd, buf, TFS_BLOCK_SIZE) != TFS_BLOCK_SIZE) return -1;
    return 0;
}

int tfs_block_write(tfs_t *fs, uint32_t blk, void *buf)
{
    if (blk >= fs->sb.total_blocks && fs->sb.total_blocks != 0) return -1;
    lseek(fs->fd, (off_t)blk * TFS_BLOCK_SIZE, SEEK_SET);
    if (write(fs->fd, buf, TFS_BLOCK_SIZE) != TFS_BLOCK_SIZE) return -1;
    return 0;
}

int tfs_block_zero(tfs_t *fs, uint32_t blk)
{
    uint8_t zero[TFS_BLOCK_SIZE];
    memset(zero, 0, TFS_BLOCK_SIZE);
    return tfs_block_write(fs, blk, zero);
}
