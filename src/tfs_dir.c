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

static int dir_find(tfs_t *fs, tfs_inode_t *dir, const char *name, tfs_dentry_t *out, uint32_t *offset)
{
    uint32_t off = 0;
    tfs_dentry_t dent;

    while (off < dir->size) {
        if (tfs_read_data(fs, dir, &dent, sizeof(tfs_dentry_t), off) < (int)sizeof(tfs_dentry_t))
            break;

        if (dent.inode && dent.name_len == strlen(name) &&
            memcmp(dent.name, name, dent.name_len) == 0) {
            if (out) memcpy(out, &dent, sizeof(tfs_dentry_t));
            if (offset) *offset = off;
            return 0;
        }
        off += dent.entry_len;
    }
    return -1;
}

int tfs_lookup(tfs_t *fs, uint32_t dir_ino, const char *name, uint32_t *ino)
{
    tfs_inode_t dir;
    if (tfs_inode_read(fs, dir_ino, &dir) < 0) return -1;
    if (!(dir.mode & (TFS_FT_DIR << 12))) return -1;

    tfs_dentry_t dent;
    if (dir_find(fs, &dir, name, &dent, NULL) < 0) return -1;
    if (ino) *ino = dent.inode;
    return 0;
}

int tfs_readdir(tfs_t *fs, uint32_t dir_ino, uint32_t *offset, tfs_dentry_t *dent)
{
    tfs_inode_t dir;
    if (tfs_inode_read(fs, dir_ino, &dir) < 0) return -1;

    uint32_t off = offset ? *offset : 0;
    while (off < dir.size) {
        int n = tfs_read_data(fs, &dir, dent, sizeof(tfs_dentry_t), off);
        if (n < (int)sizeof(tfs_dentry_t)) break;

        if (dent->inode != 0) {
            if (offset) *offset = off + dent->entry_len;
            return 0;
        }
        off += dent->entry_len;
    }
    return -1;
}

int tfs_link(tfs_t *fs, uint32_t dir_ino, const char *name, uint32_t ino, int filetype)
{
    tfs_inode_t dir;
    if (tfs_inode_read(fs, dir_ino, &dir) < 0) return -1;

    if (dir_find(fs, &dir, name, NULL, NULL) == 0) return -1;

    uint16_t nlen = strlen(name);
    uint16_t elen = sizeof(tfs_dentry_t);

    tfs_dentry_t dent;
    memset(&dent, 0, sizeof(dent));
    dent.inode = ino;
    dent.entry_len = elen;
    dent.name_len = nlen;
    dent.file_type = filetype;
    memcpy(dent.name, name, nlen);

    int n = tfs_write_data(fs, &dir, &dent, sizeof(tfs_dentry_t), dir.size);
    if (n < 0) return -1;

    dir.atime = dir.mtime = time(NULL);
    tfs_inode_write(fs, dir_ino, &dir);

    if (ino) {
        tfs_inode_t target;
        tfs_inode_read(fs, ino, &target);
        target.link_count++;
        tfs_inode_write(fs, ino, &target);
    }
    return 0;
}

int tfs_unlink(tfs_t *fs, uint32_t dir_ino, const char *name)
{
    tfs_inode_t dir;
    if (tfs_inode_read(fs, dir_ino, &dir) < 0) return -1;

    tfs_dentry_t dent;
    uint32_t off;
    if (dir_find(fs, &dir, name, &dent, &off) < 0) return -1;

    uint32_t ino = dent.inode;
    tfs_inode_t target;
    tfs_inode_read(fs, ino, &target);

    if (target.mode & (TFS_FT_DIR << 12)) {
        if (target.link_count > 2) return -1;
        uint32_t off = 0;
        tfs_dentry_t de;
        while (tfs_readdir(fs, ino, &off, &de) == 0) {
            if (de.inode && !(de.name_len == 1 && de.name[0] == '.') &&
                !(de.name_len == 2 && de.name[0] == '.' && de.name[1] == '.')) {
                return -1;
            }
        }
    }

    dent.inode = 0;
    tfs_write_data(fs, &dir, &dent, sizeof(tfs_dentry_t), off);

    dir.atime = dir.mtime = time(NULL);
    tfs_inode_write(fs, dir_ino, &dir);

    target.link_count--;
    tfs_inode_write(fs, ino, &target);

    if (target.link_count == 0) {
        for (uint32_t i = 0; i < target.blocks; i++) {
            uint32_t phys;
            if (resolve_block_ptr(fs, &target, i, &phys, 0) == 0 && phys != 0)
                tfs_block_free(fs, phys);
        }
        if (target.indirect) tfs_block_free(fs, target.indirect);
        if (target.double_indirect) tfs_block_free(fs, target.double_indirect);
        tfs_inode_free(fs, ino);
    }
    return 0;
}

int tfs_mkdir(tfs_t *fs, uint32_t parent_ino, const char *name)
{
    int ino = tfs_inode_alloc(fs);
    if (ino < 0) return -1;

    tfs_inode_t inode;
    tfs_inode_read(fs, ino, &inode);
    inode.mode = (TFS_FT_DIR << 12) | (TFS_PERM_RWX << 6) | TFS_PERM_RWX;
    inode.link_count = 2;
    inode.ctime = inode.mtime = inode.atime = time(NULL);
    tfs_inode_write(fs, ino, &inode);

    tfs_dentry_t dot;
    memset(&dot, 0, sizeof(dot));
    dot.inode = ino;
    dot.entry_len = sizeof(tfs_dentry_t);
    dot.name_len = 1;
    dot.file_type = TFS_FT_DIR;
    dot.name[0] = '.';
    tfs_write_data(fs, &inode, &dot, sizeof(tfs_dentry_t), 0);

    tfs_dentry_t dotdot;
    memset(&dotdot, 0, sizeof(dotdot));
    dotdot.inode = parent_ino;
    dotdot.entry_len = sizeof(tfs_dentry_t);
    dotdot.name_len = 2;
    dotdot.file_type = TFS_FT_DIR;
    dotdot.name[0] = '.'; dotdot.name[1] = '.';
    tfs_write_data(fs, &inode, &dotdot, sizeof(tfs_dentry_t), sizeof(tfs_dentry_t));

    inode.size = sizeof(tfs_dentry_t) * 2;
    tfs_inode_write(fs, ino, &inode);

    tfs_link(fs, parent_ino, name, ino, TFS_FT_DIR);

    tfs_inode_t parent;
    tfs_inode_read(fs, parent_ino, &parent);
    parent.link_count++;
    tfs_inode_write(fs, parent_ino, &parent);

    return 0;
}

int tfs_creat(tfs_t *fs, uint32_t dir_ino, const char *name)
{
    int ino = tfs_inode_alloc(fs);
    if (ino < 0) return -1;

    tfs_inode_t inode;
    tfs_inode_read(fs, ino, &inode);
    inode.mode = (TFS_FT_FILE << 12) | (TFS_PERM_RW << 6) | TFS_PERM_RW;
    inode.link_count = 1;
    inode.ctime = inode.mtime = inode.atime = time(NULL);
    tfs_inode_write(fs, ino, &inode);
    tfs_link(fs, dir_ino, name, ino, TFS_FT_FILE);
    return ino;
}

int tfs_symlink(tfs_t *fs, uint32_t dir_ino, const char *name, const char *target)
{
    int ino = tfs_inode_alloc(fs);
    if (ino < 0) return -1;

    tfs_inode_t inode;
    tfs_inode_read(fs, ino, &inode);
    inode.mode = (TFS_FT_SYMLINK << 12) | TFS_PERM_RWX;
    inode.link_count = 1;
    inode.ctime = inode.mtime = inode.atime = time(NULL);

    uint32_t tlen = strlen(target);
    if (tlen <= TFS_INLINE_MAX) {
        memcpy(inode.u.inline_data, target, tlen);
        inode.size = tlen;
    } else {
        tfs_write_data(fs, &inode, target, tlen, 0);
    }
    tfs_inode_write(fs, ino, &inode);
    tfs_link(fs, dir_ino, name, ino, TFS_FT_SYMLINK);
    return 0;
}

int tfs_readlink(tfs_t *fs, uint32_t ino, char *buf, uint32_t size)
{
    tfs_inode_t inode;
    if (tfs_inode_read(fs, ino, &inode) < 0) return -1;

    uint32_t copy = inode.size;
    if (copy > size - 1) copy = size - 1;

    if (inode.size <= TFS_INLINE_MAX) {
        memcpy(buf, inode.u.inline_data, copy);
    } else {
        tfs_read_data(fs, &inode, buf, copy, 0);
    }
    buf[copy] = 0;
    return copy;
}
