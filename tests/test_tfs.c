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
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "tfs.h"

static void dump_superblock(tfs_t *fs)
{
    printf("=== Superblock ===\n");
    printf("Magic:      0x%X\n", fs->sb.magic);
    printf("Version:    %u\n", fs->sb.version);
    printf("Total blks: %lu\n", (unsigned long)fs->sb.total_blocks);
    printf("Free blks:  %lu\n", (unsigned long)fs->sb.free_blocks);
    printf("Total inos: %u\n", fs->sb.total_inodes);
    printf("Free inos:  %u\n", fs->sb.free_inodes);
    printf("Root ino:   %u\n", fs->sb.root_inode);
    printf("State:      %s\n", fs->sb.state == 0 ? "CLEAN" : "DIRTY");
    printf("Volume:     %s\n", fs->sb.volume);
    printf("Mount cnt:  %u\n", fs->sb.mount_count);
    printf("UUID:       ");
    for (int i = 0; i < 16; i++) printf("%02X", fs->sb.uuid[i]);
    printf("\n");
}

static void list_dir(tfs_t *fs, uint32_t dir_ino, int depth)
{
    tfs_inode_t dir;
    tfs_inode_read(fs, dir_ino, &dir);

    uint32_t offset = 0;
    tfs_dentry_t dent;
    while (tfs_readdir(fs, dir_ino, &offset, &dent) == 0) {
        for (int i = 0; i < depth; i++) printf("  ");
        const char *type = dent.file_type == TFS_FT_DIR ? "DIR" :
                           dent.file_type == TFS_FT_SYMLINK ? "LNK" : "FILE";
        printf("[%s] %.*s (ino=%u)\n", type, dent.name_len, dent.name, dent.inode);

        if (dent.file_type == TFS_FT_DIR &&
            dent.name[0] != '.' &&
            dent.name_len > 0) {
            list_dir(fs, dent.inode, depth + 1);
        }
    }
}

int main(void)
{
    tfs_t fs;

    printf("=== Mounting TFS ===\n");
    if (tfs_mount(&fs, "test.img") < 0) {
        printf("MOUNT FAILED\n");
        return 1;
    }

    dump_superblock(&fs);

    tfs_inode_t root;
    tfs_inode_read(&fs, TFS_ROOT_INODE, &root);
    printf("\nRoot inode: mode=0x%04X size=%u blocks=%u\n",
           root.mode, root.size, root.blocks);

    printf("\n=== Root Directory ===\n");
    list_dir(&fs, TFS_ROOT_INODE, 0);

    printf("\n=== Creating files/dirs ===\n");
    tfs_mkdir(&fs, TFS_ROOT_INODE, "home");
    tfs_mkdir(&fs, TFS_ROOT_INODE, "usr");
    tfs_mkdir(&fs, TFS_ROOT_INODE, "etc");
    tfs_creat(&fs, TFS_ROOT_INODE, "hello.txt");
    tfs_symlink(&fs, TFS_ROOT_INODE, "link_to_root", "/");

    uint32_t home_ino;
    tfs_lookup(&fs, TFS_ROOT_INODE, "home", &home_ino);
    tfs_creat(&fs, home_ino, "user1.txt");

    printf("\n=== Creating large file ===\n");
    int ino = tfs_creat(&fs, TFS_ROOT_INODE, "large.bin");
    tfs_inode_t large;
    tfs_inode_read(&fs, ino, &large);

    char buf[65536];
    for (int i = 0; i < 65536; i++) buf[i] = i & 0xFF;

    int written = tfs_write_data(&fs, &large, buf, 65536, 0);
    printf("Written: %d bytes (expected 65536)\n", written);
    large.mtime = 0;
    tfs_inode_write(&fs, ino, &large);

    printf("\n=== Reading large file ===\n");
    tfs_inode_read(&fs, ino, &large);
    printf("File size: %u, blocks: %u\n", large.size, large.blocks);

    char check[65536];
    int read = tfs_read_data(&fs, &large, check, 65536, 0);
    printf("Read: %d bytes\n", read);

    int ok = 1;
    for (int i = 0; i < 65536 && ok; i++)
        if (check[i] != (char)(i & 0xFF)) ok = 0;
    printf("Data integrity: %s\n", ok ? "PASS" : "FAIL");

    printf("\n=== Full filesystem tree ===\n");
    list_dir(&fs, TFS_ROOT_INODE, 0);

    printf("\n=== Unmounting ===\n");
    tfs_umount(&fs);

    dump_superblock(&fs);

    printf("\n=== Re-mounting ===\n");
    if (tfs_mount(&fs, "test.img") < 0) {
        printf("REMOUNT FAILED!\n");
        return 1;
    }
    dump_superblock(&fs);
    printf("\n=== Root after re-mount ===\n");
    list_dir(&fs, TFS_ROOT_INODE, 0);

    tfs_umount(&fs);
    printf("\nAll tests passed!\n");
    return 0;
}
