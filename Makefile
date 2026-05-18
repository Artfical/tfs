CC = gcc
CFLAGS = -Wall -Wextra -O2 -Iinclude
LDFLAGS = 

SRCS = src/tfs_core.c src/tfs_alloc.c src/tfs_dir.c
OBJS = $(SRCS:.c=.o)

LIB = libtfs.a

.PHONY: all clean test

all: $(LIB) mkfs.tfs

$(LIB): $(OBJS)
	ar rcs $@ $^

src/%.o: src/%.c include/tfs.h
	$(CC) $(CFLAGS) -c $< -o $@

tools/mkfs.tfs: tools/mkfs.tfs.c $(LIB) include/tfs.h
	$(CC) $(CFLAGS) -o $@ $< -L. -ltfs

mkfs.tfs: tools/mkfs.tfs

tfs-fuse: tools/tfs-fuse.c $(LIB) include/tfs.h
	$(CC) $(CFLAGS) -o $@ $< -L. -ltfs -lfuse

test: all
	cd tests && ./run_tests.sh

clean:
	rm -f $(OBJS) $(LIB) mkfs.tfs tfs-fuse tests/test.img
