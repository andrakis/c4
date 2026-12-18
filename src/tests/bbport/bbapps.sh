#!/bin/bash
# src/tests/bbport/bbapps.sh -- Busybox's fourteen applets in C4IX
# (docs/busybox-port.md 1): bbapps.hush, run by Busybox's own hush in one
# boot of the images' C4IX under libjs, against bbapps.txt, what the
# host's Busybox of the same configuration printed for it.
#
#   src/tests/bbport/bbapps.sh [--mmu] [--fork]   (from the top of the repo)
#   src/tests/bbport/bbapps.sh --host BUSYBOX     bbapps.txt again, from a host build
#
# --fork runs busybox-mmu (the MMU on), whose hush forks for a pipeline,
# a subshell, $(...) and a heredoc's writer, where busybox re-executes
# itself. IMAGES the images (default src/c4bb/images), LIBJS how libjs
# runs (default node libjs/cli.js), CPUS the processors (default 1).
# Prints "bbapps: ok", or the difference, and exits 1.
cd "$(dirname "$0")/../../.." || exit 2
D=src/tests/bbport
IMAGES=${IMAGES:-src/c4bb/images}
LIBJS=${LIBJS:-node libjs/cli.js}
CPUS=${CPUS:-1}
APPLETS="cat cp echo false grep head httpd hush ls mkdir mv nc nslookup ping rm tail telnet true wc wget"
section() { sed -n '/^== echo$/,/^== done$/p'; }

if [ "$1" = --host ]; then
    T=$(mktemp -d "${TMPDIR:-$HOME}/bbapps.XXXXXX")
    trap 'rm -rf "$T"' EXIT
    mkdir -p $T/bin
    for a in $APPLETS; do ln -s "$(readlink -f "$2")" $T/bin/$a; done
    "$2" hush $D/bbapps.hush $T/bin $T/work | section > $D/bbapps.txt
    echo "bbapps: $D/bbapps.txt, $(wc -l < $D/bbapps.txt) lines, from $2"
    exit 0
fi

MMU= FORK= BB=busybox BIN=/usr/busybox/bin
for a in "$@"; do
    case $a in
    --mmu) MMU=--mmu ;;
    --fork) MMU=--mmu FORK=--fork BB=busybox-mmu BIN=/usr/busybox/mmu/bin ;;
    esac
done
TAG="bbapps${MMU:+ $MMU}${FORK:+ $FORK}"
U=$((4 + CPUS - 1))                 # the root archive's unpack (vfsload's task)
out=$(printf "wait $U\n$BB hush /usr/src/tests/bbport/bbapps.hush $BIN /tmp/bbapps\nexit\n" |
      HOME=/nonexistent timeout 900 $LIBJS $MMU --cpus $CPUS -m 64 -c 20000000000 -d $IMAGES/disk $IMAGES/c4ix32.c4r --dev 2>&1)
if printf '%s\n' "$out" | section | cmp -s - $D/bbapps.txt; then echo "$TAG: ok"; exit 0; fi
echo "$TAG: FAILED"
printf '%s\n' "$out" | section | diff $D/bbapps.txt - | head -40
printf '%s\n' "$out" | grep -iE "fault|panic|nothing is at|killed|budget" | head -5
exit 1
