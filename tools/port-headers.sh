#!/bin/sh
# tools/port-headers.sh DIR PORT... -- the headers each port gives the
# programs built inside C4IX (PORT/c4/headers.txt), copied into DIR: the root
# archive's /usr/include/libc, where c99 looks, in build-images.sh (32 bits)
# and disk64.sh (64). A line of headers.txt is one of the port's files, from
# its directory, then the name it has in DIR if not its own; # starts a
# comment. A port without the file gives nothing.
dir=$1
shift
for p in "$@"; do
    [ -f "$p/c4/headers.txt" ] || continue
    sed 's/#.*//' "$p/c4/headers.txt" | while read -r f n; do
        [ -n "$f" ] || continue
        cp "$p/$f" "$dir/${n:-$(basename "$f")}" || exit 1
    done || exit 1
done
