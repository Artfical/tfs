#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include "tfs.h"

static void print_usage(const char *prog)
{
    fprintf(stderr, "Usage: %s <device> <blocks> [volume]\n", prog);
    fprintf(stderr, "  Create a TFS filesystem on a device or file\n");
    fprintf(stderr, "  Example: %s test.img 65536 MyVolume\n", prog);
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        print_usage(argv[0]);
        return 1;
    }

    const char *device = argv[1];
    uint64_t blocks = strtoull(argv[2], NULL, 10);
    const char *volume = (argc > 3) ? argv[3] : "TFS Volume";

    if (blocks < 64) {
        fprintf(stderr, "Minimum 64 blocks required\n");
        return 1;
    }

    int fd = open(device, O_RDWR | O_CREAT, 0644);
    if (fd < 0) {
        perror("open");
        return 1;
    }

    off_t size = (off_t)blocks * TFS_BLOCK_SIZE;
    ftruncate(fd, size);
    close(fd);

    if (tfs_format(device, blocks, volume) < 0) {
        fprintf(stderr, "Format failed\n");
        return 1;
    }

    printf("TFS filesystem created on %s: %lu blocks (%lu MB), volume: %s\n",
           device, (unsigned long)blocks,
           (unsigned long)(blocks * TFS_BLOCK_SIZE / (1024 * 1024)),
           volume);
    return 0;
}
