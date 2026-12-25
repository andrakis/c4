#!/bin/bash
# build.sh: dbench (src/c4ix/user/dbench.c) at 32 and 64 bits with the
# tree's own compilers and libraries, into $G/src, which q.sh puts on its
# ext2 disk image. G is $FASTDISK_DIR, default ~/gate/fastdisk. The tree
# needs c4sc-host32, c4rlink32, c4sc-host, c4rlink and the libraries
# .c4pc/lib/libc4ix.c4s and .c4pc/disk64/c4ix-libc4ix.c4s (a built tree).
set -e
G=${FASTDISK_DIR:-$HOME/gate/fastdisk}
T=${FASTDISK_TREE:-$(cd "$(dirname "$0")/../.." && pwd)}
cd "$T"
mkdir -p $G/src
S=src/c4ix/user/dbench.c
./c4sc-host32 -c 400000 compile -O -c -D C4IX_SHARED -I src/c4ix/include $S $G/dbench.c4o
./c4rlink32 $G/dbench.c4o -l .c4pc/lib/libc4ix.c4s -o $G/src/dbench.c4r
./c4sc-host compile -O -c -D C4IX_SHARED -I src/c4ix/include $S $G/dbench64.c4o > /dev/null
./c4rlink $G/dbench64.c4o -l .c4pc/disk64/c4ix-libc4ix.c4s -o $G/src/dbench64.c4r > /dev/null
rm -f $G/dbench.c4o $G/dbench64.c4o
ls -la $G/src
