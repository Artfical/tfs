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
#include "tfs.h"
#include <string.h>
#include <stdlib.h>
#include <time.h>

int tfs_block_alloc(tfs_t *fs)
{
    uint32_t bmp_blocks = (fs->sb.total_blocks + TFS_BLOCK_SIZE * 8 - 1) / (TFS_BLOCK_SIZE * 8);
    uint8_t *bmap = malloc(bmp_blocks * TFS_BLOCK_SIZE);
    if (!bmap) return -1;

    for (uint32_t i = 0; i < bmp_blocks; i++)
        tfs_block_read(fs, fs->sb.block_bmp_blk + i, bmap + i * TFS_BLOCK_SIZE);

    for (uint32_t blk = 0; blk < fs->sb.total_blocks; blk++) {
        if (!(bmap[blk / 8] & (1 << (blk % 8)))) {
            bmap[blk / 8] |= (1 << (blk % 8));
            for (uint32_t i = 0; i < bmp_blocks; i++)
                tfs_block_write(fs, fs->sb.block_bmp_blk + i, bmap + i * TFS_BLOCK_SIZE);
            tfs_block_zero(fs, blk);
            fs->sb.free_blocks--;
            sb_sync(fs);
            free(bmap);
            return blk;
        }
    }
    free(bmap);
    return -1;
}

int tfs_block_free(tfs_t *fs, uint32_t blk)
{
    uint32_t bmp_blocks = (fs->sb.total_blocks + TFS_BLOCK_SIZE * 8 - 1) / (TFS_BLOCK_SIZE * 8);
    uint32_t bmp_idx = blk / (TFS_BLOCK_SIZE * 8);
    uint32_t bmp_off = blk % (TFS_BLOCK_SIZE * 8);

    if (bmp_idx >= bmp_blocks) return -1;

    uint8_t buf[TFS_BLOCK_SIZE];
    tfs_block_read(fs, fs->sb.block_bmp_blk + bmp_idx, buf);
    buf[bmp_off / 8] &= ~(1 << (bmp_off % 8));
    tfs_block_write(fs, fs->sb.block_bmp_blk + bmp_idx, buf);
    fs->sb.free_blocks++;
    sb_sync(fs);
    return 0;
}

int tfs_inode_alloc(tfs_t *fs)
{
    uint8_t imap[TFS_BLOCK_SIZE];
    tfs_block_read(fs, fs->sb.inode_bmp_blk, imap);

    for (uint32_t ino = 1; ino <= fs->sb.total_inodes; ino++) {
        if (!(imap[(ino - 1) / 8] & (1 << ((ino - 1) % 8)))) {
            imap[(ino - 1) / 8] |= (1 << ((ino - 1) % 8));
            tfs_block_write(fs, fs->sb.inode_bmp_blk, imap);

            tfs_inode_t inode;
            memset(&inode, 0, sizeof(inode));
            inode.atime = inode.mtime = inode.ctime = time(NULL);
            tfs_inode_write(fs, ino, &inode);

            fs->sb.free_inodes--;
            sb_sync(fs);
            return ino;
        }
    }
    return -1;
}

int tfs_inode_free(tfs_t *fs, uint32_t ino)
{
    if (ino < 3) return -1;

    uint8_t imap[TFS_BLOCK_SIZE];
    tfs_block_read(fs, fs->sb.inode_bmp_blk, imap);
    imap[(ino - 1) / 8] &= ~(1 << ((ino - 1) % 8));
    tfs_block_write(fs, fs->sb.inode_bmp_blk, imap);
    fs->sb.free_inodes++;
    sb_sync(fs);
    return 0;
}

int tfs_inode_read(tfs_t *fs, uint32_t ino, tfs_inode_t *inode)
{
    if (ino < 1 || ino > fs->sb.total_inodes) return -1;
    uint32_t blk = fs->sb.inode_table_blk + (ino - 1) / TFS_INODES_PER_BLK;
    uint32_t off = ((ino - 1) % TFS_INODES_PER_BLK) * TFS_INODE_SIZE;

    uint8_t buf[TFS_BLOCK_SIZE];
    if (tfs_block_read(fs, blk, buf) < 0) return -1;
    memcpy(inode, buf + off, TFS_INODE_SIZE);
    return 0;
}

int tfs_inode_write(tfs_t *fs, uint32_t ino, tfs_inode_t *inode)
{
    if (ino < 1 || ino > fs->sb.total_inodes) return -1;
    uint32_t blk = fs->sb.inode_table_blk + (ino - 1) / TFS_INODES_PER_BLK;
    uint32_t off = ((ino - 1) % TFS_INODES_PER_BLK) * TFS_INODE_SIZE;

    uint8_t buf[TFS_BLOCK_SIZE];
    if (tfs_block_read(fs, blk, buf) < 0) return -1;
    memcpy(buf + off, inode, TFS_INODE_SIZE);
    if (tfs_block_write(fs, blk, buf) < 0) return -1;
    return 0;
}

int resolve_block_ptr(tfs_t *fs, tfs_inode_t *inode, uint32_t block_idx, uint32_t *phys_blk, int alloc)
{
    if (block_idx < TFS_DIRECT_BLOCKS) {
        if (inode->u.ptr.direct[block_idx] == 0) {
            if (!alloc) { *phys_blk = 0; return 0; }
            int blk = tfs_block_alloc(fs);
            if (blk < 0) return -1;
            inode->u.ptr.direct[block_idx] = blk;
        }
        *phys_blk = inode->u.ptr.direct[block_idx];
        return 0;
    }

    block_idx -= TFS_DIRECT_BLOCKS;
    uint32_t per_indirect = TFS_BLOCK_SIZE / 4;

    if (block_idx < per_indirect) {
        if (inode->indirect == 0) {
            if (!alloc) { *phys_blk = 0; return 0; }
            int blk = tfs_block_alloc(fs);
            if (blk < 0) return -1;
            inode->indirect = blk;
            tfs_block_zero(fs, blk);
        }
        uint32_t table[TFS_BLOCK_SIZE / 4];
        tfs_block_read(fs, inode->indirect, table);
        if (table[block_idx] == 0) {
            if (!alloc) { *phys_blk = 0; return 0; }
            int blk = tfs_block_alloc(fs);
            if (blk < 0) return -1;
            table[block_idx] = blk;
            tfs_block_write(fs, inode->indirect, table);
        }
        *phys_blk = table[block_idx];
        return 0;
    }

    block_idx -= per_indirect;
    if (inode->double_indirect == 0) {
        if (!alloc) { *phys_blk = 0; return 0; }
        int blk = tfs_block_alloc(fs);
        if (blk < 0) return -1;
        inode->double_indirect = blk;
        tfs_block_zero(fs, blk);
    }

    uint32_t l1_idx = block_idx / per_indirect;
    uint32_t l2_idx = block_idx % per_indirect;

    uint32_t table[TFS_BLOCK_SIZE / 4];
    tfs_block_read(fs, inode->double_indirect, table);
    if (table[l1_idx] == 0) {
        if (!alloc) { *phys_blk = 0; return 0; }
        int blk = tfs_block_alloc(fs);
        if (blk < 0) return -1;
        table[l1_idx] = blk;
        tfs_block_write(fs, inode->double_indirect, table);
        tfs_block_zero(fs, blk);
    }

    uint32_t l2_table[TFS_BLOCK_SIZE / 4];
    tfs_block_read(fs, table[l1_idx], l2_table);
    if (l2_table[l2_idx] == 0) {
        if (!alloc) { *phys_blk = 0; return 0; }
        int blk = tfs_block_alloc(fs);
        if (blk < 0) return -1;
        l2_table[l2_idx] = blk;
        tfs_block_write(fs, table[l1_idx], l2_table);
    }
    *phys_blk = l2_table[l2_idx];
    return 0;
}

int tfs_read_data(tfs_t *fs, tfs_inode_t *inode, void *buf, uint32_t size, uint32_t offset)
{
    if (offset >= inode->size) return 0;
    if (offset + size > inode->size) size = inode->size - offset;

    if (inode->size <= TFS_INLINE_MAX) {
        uint32_t copy = size;
        if (offset + copy > TFS_INLINE_MAX) copy = TFS_INLINE_MAX - offset;
        memcpy(buf, inode->u.inline_data + offset, copy);
        return copy;
    }

    uint32_t done = 0;
    while (done < size) {
        uint32_t blk_idx = (offset + done) / TFS_BLOCK_SIZE;
        uint32_t blk_off = (offset + done) % TFS_BLOCK_SIZE;
        uint32_t phys;

        if (resolve_block_ptr(fs, inode, blk_idx, &phys, 0) < 0) break;
        if (phys == 0) break;

        char block[TFS_BLOCK_SIZE];
        tfs_block_read(fs, phys, block);

        uint32_t chunk = TFS_BLOCK_SIZE - blk_off;
        if (chunk > size - done) chunk = size - done;
        memcpy((char *)buf + done, block + blk_off, chunk);
        done += chunk;
    }
    return done;
}

int tfs_write_data(tfs_t *fs, tfs_inode_t *inode, const void *buf, uint32_t size, uint32_t offset)
{
    if (inode->size <= TFS_INLINE_MAX && offset + size <= TFS_INLINE_MAX) {
        memcpy(inode->u.inline_data + offset, buf, size);
        if (offset + size > inode->size) inode->size = offset + size;
        return size;
    }

    if (inode->size <= TFS_INLINE_MAX && offset + size > TFS_INLINE_MAX) {
        uint8_t tmp[TFS_INLINE_MAX];
        memcpy(tmp, inode->u.inline_data, inode->size);

        int blk = tfs_block_alloc(fs);
        if (blk < 0) return -1;
        inode->u.ptr.direct[0] = blk;
        tfs_block_write(fs, blk, tmp);
        memset(inode->u.inline_data, 0, TFS_INLINE_MAX);
    }

    uint32_t done = 0;
    while (done < size) {
        uint32_t blk_idx = (offset + done) / TFS_BLOCK_SIZE;
        uint32_t blk_off = (offset + done) % TFS_BLOCK_SIZE;
        uint32_t phys;

        if (resolve_block_ptr(fs, inode, blk_idx, &phys, 1) < 0) break;

        char block[TFS_BLOCK_SIZE];
        tfs_block_read(fs, phys, block);

        uint32_t chunk = TFS_BLOCK_SIZE - blk_off;
        if (chunk > size - done) chunk = size - done;
        memcpy(block + blk_off, (const char *)buf + done, chunk);
        tfs_block_write(fs, phys, block);
        done += chunk;
    }

    inode->blocks = (offset + size + TFS_BLOCK_SIZE - 1) / TFS_BLOCK_SIZE;
    if (offset + size > inode->size) inode->size = offset + size;
    return done;
}
