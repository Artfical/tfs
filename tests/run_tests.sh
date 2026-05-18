#!/bin/bash
set -e

echo "Building test..."
gcc -Wall -Wextra -O2 -I../include -o test_tfs test_tfs.c -L.. -ltfs

echo "Creating test image..."
../tools/mkfs.tfs test.img 65536 "TFS Test" > /dev/null

echo "Running test..."
./test_tfs

echo "Cleaning up..."
rm -f test.img test_tfs
echo "All tests complete!"
