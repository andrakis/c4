#!/bin/sh
# tools/ports.sh -- the ports that are checked out (ports/NAME, those with a
# c4-images.sh), a path a line, each after those it links with: a port's
# c4/needs.txt names them, a name a line (nano's: ncurses). build-images.sh and
# src/c4pc/disk64.sh build and link them in this order. From c4's root.
for p in ports/*/c4-images.sh; do
    [ -f "$p" ] || continue
    n=$(basename "$(dirname "$p")")
    echo "$n $n"
    [ ! -f "ports/$n/c4/needs.txt" ] || grep -v '^#' "ports/$n/c4/needs.txt" | while read -r d; do
        if [ -f "ports/$d/c4-images.sh" ]; then echo "$d $n"; fi
    done
done | tsort | sed 's|^|ports/|'
