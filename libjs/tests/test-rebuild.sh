#!/bin/bash
# test-rebuild.sh - C4IX rebuilds what it ships, inside itself (`make
# test-c4ix-rebuild`). Boots the libjs disk, runs `b4ke -B -C /usr`
# (-B: the root archive's /build is already up to date)
# -- the kernel, both libraries, every userland program, the desktop and
# the c4cc-built toolchain -- then checks each result against the image
# the host built:
#
#   - everything c4lc builds (through c4sc) must be byte for byte the
#     disk's: the kernel, the libraries, every c4ix-*.c4r. The disk's
#     carry source maps, which cc does not write yet (track S, S3), so
#     they are compared up to the end of S (c4r-body.py);
#   - c4cc's images write its own heap addresses into their symbol
#     records, so they only have to be the same SIZE as the host's --
#     and the rebuilt c4cc has to compile a program that runs.
#
# Then a second b4ke run must find everything up to date.
# Not in test-libjs.
#
# On two processors, a thread each, with b4ke -j 2: the same images from
# two steps at once, in a 128 MB machine (two compiles want more than
# 64), in seven minutes rather than twelve when that was written; on
# 2026-12-07, with libc grown (musl's regex, crypt) and 55 programs, about
# 24 minutes, so the machine gets REBUILD_TIMEOUT seconds (3000), and the
# test says how long it ran. REBUILD_CPUS=1 is the one
# processor and 64 MB of before; 4 wants more than 128 MB (c4sp cannot
# have its arena). Every task id is N - 1 higher on N.
set -u
cd "$(dirname "$0")/../.."
IMAGES=src/c4bb/images
LIBJS="node libjs/cli.js --mmu"
B=/build
N=${REBUILD_CPUS:-2} J="" MB=64 U=4
if [ "$N" -gt 1 ]; then LIBJS="$LIBJS --cpus $N --parallel" J="-j $N" MB=128 U=$((4 + N - 1)); fi
fail=0
ok()  { echo "test-rebuild: $1 OK"; }
bad() { echo "test-rebuild: $1 FAILED"; fail=1; }

# every program build-images.sh keeps in images/build/bin, its copy of what
# `b4ke -C /usr` makes in /build: one the BUILD.B4K files leave out shows
# up as a difference (with a hand-kept list here, ten programs went
# unbuilt inside C4IX unnoticed)
LC_PROGS=$(ls $IMAGES/build/bin 2>/dev/null | sed -n 's/^c4ix-\(.*\)\.c4r$/\1/p' | tr '\n' ' ')
[ -n "$LC_PROGS" ] || { echo "test-rebuild: no $IMAGES/build/bin (make c4bb-images)"; exit 1; }
CC_PROGS="c4cc c4rdump c4rlink cpp c4 c4m"
{
    echo "wait $U"
    echo "b4ke -B $J -C /usr"
    for u in $LC_PROGS; do echo "crc32 $B/bin/c4ix-$u.c4r"; done
    for t in $CC_PROGS; do echo "crc32 $B/bin/$t.c4r"; done
    echo "crc32 $B/c4ix.c4r"
    echo "crc32 $B/lib/libc4ix.c4l"
    echo "crc32 $B/lib/libc4ix.c4s"
    echo "crc32 $B/lib/libc.c4s"
    echo "crc32 $B/lib/libarc.c4l"
    echo "crc32 $B/lib/libarc.c4s"
    echo "crc32 $B/lib/libgui.c4s"
    echo "$B/bin/c4cc.c4r -o /tmp/h.c4r /usr/src/c4ix/examples/hello.c"
    echo "/tmp/h.c4r"
    echo "b4ke -C /usr"
    echo "b4ke -C /usr -f INSTALL.B4K"
    echo "echo installed-ls-runs | wc"
    echo "cat /proc/meminfo"
    echo "exit"
} > .rebuild.cmds
T=${REBUILD_TIMEOUT:-3000}
t0=$(date +%s)
out=$(timeout $T $LIBJS -m $MB -d $IMAGES/disk $IMAGES/c4ix32.c4r --dev < .rebuild.cmds 2>&1)
code=$?
rm -f .rebuild.cmds
echo "test-rebuild: the machine ran $(( $(date +%s) - t0 )) s of $T$([ $code = 124 ] && echo ', and was stopped')"

# all built, and nothing failed or overran on the way (the second run
# would say "all built" too, after making what the first did not)
if echo "$out" | grep -qF "b4ke: all built, in /build" &&
   ! echo "$out" | grep -qE " [1-9][0-9]* failed|overran|did not make"; then ok "b4ke -C /usr builds everything"
else bad "b4ke -C /usr builds everything"; echo "$out" | grep -E 'failed|did not|cannot|overran' | head -10; fi

# the host's CRC of the file a build output corresponds to, without its map
host() { python3 -I libjs/tests/c4r-body.py "$1"; }
same=0; differ=""
check() {   # check NAME-IN-MACHINE HOST-FILE MODE(crc|size)
    got=$(echo "$out" | grep -E "^[0-9a-f]{8} [0-9]+ $1\$" | head -1 | cut -d' ' -f1,2)
    want=$(host "$2")
    if [ "$3" = size ]; then got=${got#* }; want=${want#* }; fi
    if [ -n "$got" ] && [ "$got" = "$want" ]; then same=$((same + 1)); else differ="$differ $1"; fi
}
for u in $LC_PROGS; do check $B/bin/c4ix-$u.c4r $IMAGES/disk/c4ix-$u.c4r crc; done
check $B/c4ix.c4r $IMAGES/c4ix32.c4r crc
check $B/lib/libc4ix.c4l $IMAGES/libc4ix32.c4l crc
check $B/lib/libc4ix.c4s $IMAGES/disk/c4ix-libc4ix.c4s crc
check $B/lib/libc.c4s $IMAGES/disk/c4ix-libc.c4s crc
check $B/lib/libarc.c4l $IMAGES/libarc32.c4l crc
check $B/lib/libarc.c4s $IMAGES/disk/c4ix-libarc.c4s crc
check $B/lib/libgui.c4s $IMAGES/disk/c4ix-libgui.c4s crc
if [ -z "$differ" ]; then ok "c4lc's $same images are the disk's, byte for byte"
else bad "c4lc's images are the disk's (differ:$differ)"; fi
same=0; differ=""
for t in $CC_PROGS; do check $B/bin/$t.c4r $IMAGES/disk/$t.c4r size; done
if [ -z "$differ" ]; then ok "c4cc's $same images are the disk's size"
else bad "c4cc's images are the disk's size (differ:$differ)"; fi

if echo "$out" | grep -qE "^[0-9a-f]{8} [0-9]+ $B/bin/c4cc.c4r$" && echo "$out" | grep -qF "hello from a program compiled inside C4IX"; then ok "the rebuilt c4cc compiles a program that runs"
else bad "the rebuilt c4cc compiles a program that runs"; fi
if echo "$out" | grep -qE "b4ke: /usr/src/c4ix/user: 0 ran, [0-9]+ up to date, 0 failed"; then
    ok "a second run finds everything up to date"
else bad "a second run finds everything up to date"; echo "$out" | grep 'up to date' | tail -6; fi

if echo "$out" | grep -qF "b4ke: installed in /bin and /usr/lib" && echo "$out" | grep -qF "18 bytes 1 lines"; then
    ok "INSTALL.B4K puts them in /bin, and they run"
else bad "INSTALL.B4K puts them in /bin, and they run"; fi

if echo "$out" | grep -qE "^rqlost 0$"; then ok "no task was found off its queue"
else bad "no task was found off its queue"; echo "$out" | grep -E "rqlost|was on no queue|left waiting" | head; fi

if [ $fail = 0 ]; then echo "test-rebuild: OK"; else echo "test-rebuild: FAILURES"; exit 1; fi
