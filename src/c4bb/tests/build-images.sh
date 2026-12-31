#!/bin/bash
# build-images.sh - build the 32-bit .c4r corpus for c4bb testing.
# Run from the repo root; expects c4cc32 to exist (make c4bb-32bit).
set -e

CC=./c4cc32
OUT=src/c4bb/images
U0=include/u0.h
PREPROC="gcc -E -Iinclude -I. -DC4CC=1 -D__c4__=1 -D__C4CC__=1 -D__c4cc__=1 -C"
# ... and gcc -E standing in for c4lc's own preprocessor, which predefines
# __c4_inttypes__ (real unsigned/long; stddef.h then leaves them alone)
PREPROC_LC="$PREPROC -D__c4_inttypes__=1"
# Our own preprocessor (src/c4dos/cpp.c), same flags. It is pinned
# against gcc -E for byte-identical images over the whole corpus
# (src/c4dos/tests/test-cpp.sh), so choosing it costs nothing and means
# the images a player can rebuild INSIDE the machine are built by the
# tool that is in there with them.
OURCPP="./cpp -Iinclude -I. -DC4CC=1 -D__c4__=1 -D__C4CC__=1 -D__c4cc__=1"
if [ ! -x ./cpp ]; then
    echo "c4bb: ./cpp is required (run 'make cpp') -- the shared disk's" >&2
    echo "      c4m.c4r is built with it, not with gcc -E" >&2
    exit 1
fi
mkdir -p $OUT
# The 32-bit c4lc, as the Makefile's $(call lc32) chooses it (C4LC32):
# c4sc-host32, c4lc's Lisp compiled by c4sc, or with C4LC32=interp
# c4lc.lisp under c4sp32 -- the same compiler, byte for byte, 25-30x
# apart (docs/c4sc-design.md, "c4sc-host32").
#   lc32 [-R] [-c CELLS] c4lc-flags... in out
# -R and -c are c4sp32's: the evaluator, which the compiled one has no
# use for, and where the arena starts, which it takes too.
C4LC32=${C4LC32:-compiled}
case $C4LC32 in
    interp)   LC32_BIN=c4sp32 ;;
    compiled) LC32_BIN=c4sc-host32 ;;
    *) echo "c4bb: C4LC32 is compiled or interp, not $C4LC32" >&2; exit 1 ;;
esac
if [ ! -x ./$LC32_BIN ]; then
    echo "c4bb: ./$LC32_BIN is required (make $LC32_BIN, or C4LC32=interp)" >&2
    exit 1
fi
# c4lc writes its errors on stdout, with its chatter, and the callers send that to
# /dev/null: so lc32 keeps it, and where the compile fails, says why on stderr
# (without the ";;" chatter) before the build stops (set -e: the compile runs in an
# if, which set -e lets fail, so that lc32 can say so first); where it works, its
# stdout goes on as before
lc32 () {
    local r= c= log st
    [ "$1" = -R ] && { r=-R; shift; }
    [ "$1" = -c ] && { c="-c $2"; shift 2; }
    log=$(mktemp "${TMPDIR:-/tmp}/c4bb-lc.XXXXXX") || return 1
    if [ $C4LC32 = interp ]; then
        if ./c4sp32 $r $c src/c4sp/lisp/c4lc.lisp "$@" > "$log"; then st=0; else st=$?; fi
    else
        if ./c4sc-host32 $c compile "$@" > "$log"; then st=0; else st=$?; fi
    fi
    if [ $st != 0 ]; then
        echo "c4bb: c4lc did not compile ${@: -2:1}:" >&2
        grep -v '^;;' "$log" | tail -8 >&2
        rm -f "$log"; return $st
    fi
    cat "$log"; rm -f "$log"
}
# ... and c4opt-run.lisp, or its twin, c4sc-host32's opt mode:
#   c4opt32 [-mfuse] in.c4r out.c4r
c4opt32 () {
    local log st
    log=$(mktemp "${TMPDIR:-/tmp}/c4bb-opt.XXXXXX") || return 1
    if [ $C4LC32 = interp ]; then
        if ./c4sp32 src/c4sp/lisp/c4opt-run.lisp "$@" > "$log"; then st=0; else st=$?; fi
    else
        if ./c4sc-host32 opt "$@" > "$log"; then st=0; else st=$?; fi
    fi
    if [ $st != 0 ]; then
        echo "c4bb: c4opt did not take ${@: -2:1}:" >&2
        grep -v '^;;' "$log" | tail -8 >&2
        rm -f "$log"; return $st
    fi
    cat "$log"; rm -f "$log"
}
# Progress: a line a stage, so a build says what it is doing. A long
# loop's stage is one line, with each item named as it is done.
say () { echo "c4bb: $*"; }
step () { printf 'c4bb: %s' "$*"; }
item () { printf ' %s' "$*"; }
say "the 32-bit c4lc is ./$LC32_BIN (C4LC32=$C4LC32)"

# firmware: built with c4lc (the nicer compiler; real preprocessor).
# c4lc emits for its host's word size, so the 32-bit c4sp gives 32-bit
# images. The corpus below builds with c4cc32 so the parity suite
# exercises both compilers.
# The firmware, in its four stages (docs/c4bb-storage.md M6). One
# source; what makes them different is which -D each is handed, and the
# missing pieces are missing from the image rather than skipped at run
# time. At least one -D always: c4lc turns its preprocessor on only
# when there is one, and with none at all both sides of every #ifdef
# would be compiled.
#
#   fw-hello    a banner. The board is alive and nothing else is built.
#   fw-ram      + the memory probe
#   fw-drives   + the drive probe: it can see a medium, not load one
#   fw          + the loader and the retry loop -- the BIOS
fwbuild () {                                  # fwbuild <out> <flags...>
    out=$1; shift
    lc32 -c 64000000 -O "$@" \
        src/c4bb/fw/fw.c src/c4bb/fw/$out.c4r > /dev/null
}
step "the firmware:"
item fw-hello; fwbuild fw-hello  -D FW_STAGE=0
item fw-ram; fwbuild fw-ram    -D FW_STAGE=1 -D FW_RAM=1
item fw-drives; fwbuild fw-drives -D FW_STAGE=2 -D FW_RAM=1 -D FW_DRIVES=1 -D FW_SEEONLY=1
item fw; fwbuild fw        -D FW_STAGE=3 -D FW_RAM=1 -D FW_DRIVES=1 -D FW_BOOT=1
echo

say "the test corpus (c4cc32), and the fused-opcode tests"
# hello links without u0 (Makefile:860)
$CC -o $OUT/hello32.c4r src/tests/hello.c > /dev/null

# standard u0-linked tests
for t in factorial test_basic test_malloc test_static tests multifun \
         test-order test-ptrs test_continue mandel rps test_args test_exit \
         cycles test_printloop test_printf; do
    $CC -o $OUT/$t.c4r $U0 src/tests/$t.c > /dev/null
done

# ---- the fused opcodes (79-88) --------------------------------------
# c4bb executes all ten (hw/microcode.uc), so it can run the differential
# c4th's assembler was written for: every fused opcode against the exact
# instruction sequence it replaces, both hand-assembled into tiny
# functions and called. On the host that runs under c4mp, because c4m
# implements only three of them.
FUSEDISK=$OUT/fused
mkdir -p $FUSEDISK
cp src/c4th/forth/core.f src/c4th/forth/asm.f src/c4th/tests/fused.f $FUSEDISK/
cp c4th32.c4r $FUSEDISK/c4th32.c4r
# A fused image, for the lockstep and same-answers checks: identical
# program, fewer instructions, and it must still agree with its unfused
# twin step for step between the two engines.
c4opt32 -mfuse $OUT/factorial.c4r $OUT/factorial-fused.c4r > /dev/null

say "c4bb's trap tests, and libjs's demos"
# c4bb's own trap-machinery tests (src/tests/test_customop predates
# TLEV/DBG and uses colliding opcode numbers, so it cannot be used)
for t in bb_customop bb_preempt bb_pm bb_pit bb_whowrote; do
    $CC -o $OUT/$t.c4r src/c4bb/tests/src/$t.c > /dev/null
done
# the mailbox probe: board-only header passed as a source (c4cc has no #include)
$CC -o $OUT/bb_mbox.c4r include/c4bb_mbox.h src/c4bb/tests/src/bb_mbox.c > /dev/null
# libjs's display demo (docs/libjs-design.md): prints "not fitted" on any
# machine without the display, so it is safe in every corpus.
$CC -o $OUT/gui-demo.c4r libjs/guest/gui.h libjs/guest/gui.c libjs/guest/gui-demo.c > /dev/null
$CC -o $OUT/fb-demo.c4r libjs/guest/gui.h libjs/guest/gui.c libjs/guest/fb-demo.c > /dev/null
# commands over half the ring, sent with its head mid-ring (test-gui.mjs)
$CC -o $OUT/gui-wrap.c4r libjs/guest/gui.h libjs/guest/gui.c libjs/guest/gui-wrap.c > /dev/null
# and its sound card's: "no sound card" without one
$CC -o $OUT/snd-demo.c4r libjs/guest/snd.h libjs/guest/snd.c libjs/guest/snd-demo.c > /dev/null
$CC -o $OUT/libjs-strc.c4r libjs/tests/src/strc.c > /dev/null

# these include real headers, so they go through the preprocessor
$PREPROC $U0 src/tests/test_vprintf.c 2>/dev/null | $CC -o $OUT/test_vprintf.c4r - > /dev/null
$PREPROC -Isrc/tests $U0 src/tests/test_float.c 2>/dev/null | $CC -o $OUT/test_float.c4r - > /dev/null

# ---- C4KE and its userland ------------------------------------------
# kernel: preprocess + c4lc under the 32-bit c4sp (like the Makefile's
# c4ke-lc.c4r rule, at 32 bits). Skipped when already newer.
DISK=$OUT/disk
mkdir -p $DISK
# Rebuild when c4ke.c OR its embedded loader (#include "./load-c4r.c",
# resolving to the repo-root load-c4r.c) is newer -- else a load-c4r.c
# change (e.g. a new .c4r format version) silently leaves a stale
# kernel that rejects freshly-built images.
# (the kernel #includes its extensions and the mailbox helpers: a change to any of
#  them is a change to the kernel, or an edit there ships in an image built before it)
# The compiler is a prerequisite too: c4lc itself and what runs it
# ($LC32_BIN: c4sp32, or c4sc-host32, which make remakes from c4lc's
# Lisp). C4IX rebuilds itself with c4sc, which make remakes after any
# change to c4lc, so a disk compiled by the c4lc before it differs from
# what C4IX builds (test-c4ix-rebuild, 2026-11-15).
LC_SRCS="src/c4sp/lisp/c4lc*.lisp src/c4sp/lisp/c4r.lisp src/c4sp/lisp/c4opt.lisp $LC32_BIN"
kernel_stale=0
[ -f $OUT/c4ke32.c4r ] || kernel_stale=1
for dep in src/c4ke/c4ke.c load-c4r.c include/c4bb_mbox.h src/c4ke/extensions/*.c $LC_SRCS; do
    [ "$dep" -nt $OUT/c4ke32.c4r ] && kernel_stale=1
done
if [ $kernel_stale = 1 ]; then
    say "C4KE's kernel (c4lc)"
    $PREPROC_LC src/c4ke/c4ke.c > .c4bb_klc.c
    lc32 -c 64000000 -O .c4bb_klc.c $OUT/c4ke32.c4r > /dev/null
    rm -f .c4bb_klc.c
else
    say "C4KE's kernel is up to date"
fi

say "C4KE's userland (c4cc32)"
# userland (c4cc32, same recipes as the Makefile's bin rules)
BIN=src/c4ke/bin
$CC -o $DISK/init.c4r  $U0 $BIN/ps.c $BIN/eshell.c src/c4ke/services/init.c > /dev/null
$CC -o $DISK/c4sh.c4r  $U0 $BIN/ps.c src/c4sh/c4sh.c src/c4sh/c4sh_builtins.c src/c4sh/c4sh_scripting.c > /dev/null
$CC -o $DISK/eshell.c4r $U0 $BIN/ps.c $BIN/eshell.c > /dev/null
$CC -o $DISK/c4ke.vfs.c4r $U0 src/c4ke/include/service.h src/c4ke/services/c4ke.vfs.c > /dev/null
for t in ls ps cat echo kill spin c4le type xxd badop overrun; do
    $CC -o $DISK/$t.c4r $U0 $BIN/$t.c > /dev/null
done
$CC -o $DISK/top.c4r $U0 $BIN/ps.c $BIN/top.c > /dev/null
# the mailbox from a task: bound to the host, and task to task
for t in mbecho mbpair; do
    $CC -o $DISK/$t.c4r $U0 include/c4ke_mbox.h $BIN/$t.c > /dev/null
done > /dev/null

say "C4KE's vfsload and raycast (c4lc)"
# vfsload: built with c4lc (needs real block scoping, not just c4cc's
# top-of-function declarations). c4lc's own preprocessor hangs on
# u0.h (a pre-existing issue, unrelated to word size - reproduces at
# 64-bit too), so preprocess with gcc -E first, same as the kernel.
$PREPROC_LC $BIN/vfsload.c > .c4bb_vfsload_pp.c
lc32 -c 16000000 -O .c4bb_vfsload_pp.c $DISK/vfsload.c4r > /dev/null
rm -f .c4bb_vfsload_pp.c

# raycast: also c4lc, also no u0, and additionally -conforming so it
# can write ANSI escapes as "\033[" instead of poking 27 in as an
# integer. No gcc -E here -- it includes nothing, so c4lc's own
# preprocessor handles the one -D and the #ifdef it guards.
lc32 -c 16000000 -O -conforming -D RC_KE=1 \
    src/tests/raycast.c $DISK/raycast.c4r > /dev/null

say "c4, c4m, c4cc, c4rdump and c4rlink (c4cc32), and the benchmarks"
# the self-hosted core (c4, c4m, c4cc) and the C4R toolchain, same
# recipes as the Makefile's native (64-bit) rules, just via c4cc32
#
# c4.c4r takes NO u0, the way c4m.c4r below it never did. THIS DISK IS
# BOOTED BY C4DOS TOO (that is the whole point of shipping c4dos32.c4r
# here), and u0 is the C4KE runtime: its constructor asks the kernel
# for 38 opcodes, and under DOS there is no kernel to ask. It used to
# "work" only because a missed trap on the board is silent and c4.c
# never calls a C4KE service anyway -- so the failures were invisible
# rather than absent. Now u0 declines outright ("This application
# requires C4KE"), which makes the wrong build visible instead. c4.c is
# self-contained, so the unadorned image is the one that runs on every
# rung -- the same call the Makefile makes for c4-dos32.c4r.
$CC -o $DISK/c4.c4r c4.c > /dev/null
# c4m, through OUR OWN preprocessor.
#
# It was built by raw c4cc for one round, because c4cc skips '#' lines
# and that switched the DOS branch on (F7, F11) where gcc -E had
# compiled it out. It also skips '#include', which nobody noticed: that
# image had no u0.h, no c4.h and no c4m_float.h, and measured from
# inside the machine its __c4_info() had gone from 242 to 131 -- float,
# the high-resolution timer and signals gone, and the C4I_C4 bit that
# makes c4r_load pick c4r_load_opt_pure for every nested load turned on.
# "Compile it with the compiler that ignores the question" is not a way
# to answer a question (docs/dos-rung-fixes.md round four).
#
# ./cpp is a real preprocessor and it is ours -- the same one BUILD.BAT
# runs inside the machine -- so this asks for exactly what it wants:
#   -DC4M_DOS=1     the DOS file API and the DOS clock
#   -DC4M_NO_U0=1   because THIS DISK IS BOOTED BY C4DOS, and u0 declines
#                   to run there by design (F5)
# and everything else -- float, the timer, signals, the host memcpy --
# arrives the way it does in every other build, because the #if that
# selects it is now evaluated rather than skipped.
#
# c4dos.h rides along as a second input file rather than an #include:
# it is a source file by convention (see its own header), and ./cpp
# concatenates its inputs the way gcc -E does.
$OURCPP -DC4M_DOS=1 -DC4M_NO_U0=1 include/c4dos.h c4m.c > .c4bb_c4m_pp.c
$CC -o $DISK/c4m.c4r .c4bb_c4m_pp.c > /dev/null
# kept: src/c4cc/BUILD.B4K makes the same file, and the root archive
# ships what the BUILD.B4K files make (below)
mv .c4bb_c4m_pp.c $OUT/c4m.pp.c
# include/c4dos.h rides along as a source file (c4cc has no
# preprocessor): c4cc reads its input through the DOS API when it is
# running as a transient, so a source another tool just wrote to the
# RAM disk is findable, and writes its output back the same way.
CCSRC="$U0 include/c4dos.h load-c4r.c src/c4cc/c4cc.c src/c4cc/asm-c4r.c"
$CC -o $DISK/c4cc.c4r $CCSRC > /dev/null
$CC -o $DISK/c4rdump.c4r $CCSRC $BIN/c4rdump.c > /dev/null
$CC -o $DISK/c4rlink.c4r $CCSRC $BIN/c4rlink.c > /dev/null

# benchmarks
for t in bench benchtop innerbench; do
    $CC -o $DISK/$t.c4r $U0 src/bench/$t.c > /dev/null
done

cp $OUT/hello32.c4r $DISK/hello.c4r
for t in tests factorial multifun test-order test-ptrs test_continue \
         test_args test_exit test_printloop test_basic test_malloc \
         test_float mandel rps; do
    cp $OUT/$t.c4r $DISK/$t.c4r 2>/dev/null || true
done

say "the C4KE disk's sources and manifest"
# ---- the VFS manifest itself, and the plain-text sources it names --
# c4ke.vfs.txt is curated SOURCE (see src/c4bb/fs/), not a build
# artifact, so it is copied in rather than regenerated - unlike the
# rest of images/, which is safe to rm -rf and rebuild from scratch.
# The other names here are flat host filenames matching what
# BIN_ALL/BIN_TEST name in the manifest; vfsload reads these at boot
# via the same disk device, not ramfs, so they need no compilation -
# cat just shows the bytes.
cp src/c4bb/fs/c4ke.vfs.txt $DISK/

# innerbench spawns a NESTED c4/c4m that itself opens plain source
# files (default mode: "c4m load-c4r.c src/c4ke/c4ke.c --") - these
# are read straight off the disk device by that nested interpreter,
# not through the vfs.txt manifest, so they need to exist under the
# exact paths it opens them by. Our disk keys are plain strings and
# happily hold slashes, so "src/c4ke/c4ke.c" is just another entry
# alongside the flat "c4ke.c" the manifest already places.
cp load-c4r.c $DISK/load-c4r.c
mkdir -p $DISK/src/c4ke
cp src/c4ke/c4ke.c $DISK/src/c4ke/c4ke.c
# The same for `c4 c4m.c clock.c`, the check that c4m.c under plain c4
# has a clock: there it reads /proc/uptime, which C4IX, C4KE and this
# disk's device provide (libjs/tests/test-libjs.sh).
cp src/tests/clock.c $DISK/clock.c
BIN_ALL_SRC="c4 c4m c4cc bench benchtop innerbench c4rdump c4rlink \
             type xxd top ls ps echo cat kill spin c4le \
             c4ke c4ke.vfs init vfsload c4sh eshell"
for n in $BIN_ALL_SRC; do
    case $n in
        c4) cp c4.c $DISK/c4.c ;;
        c4m) cp c4m.c $DISK/c4m.c ;;
        c4cc) cp src/c4cc/c4cc.c $DISK/c4cc.c ;;
        bench|benchtop|innerbench) cp src/bench/$n.c $DISK/$n.c ;;
        c4rdump|c4rlink) cp $BIN/$n.c $DISK/$n.c ;;
        type|xxd|top|ls|ps|echo|cat|kill|spin|c4le) cp $BIN/$n.c $DISK/$n.c ;;
        c4ke) cp src/c4ke/c4ke.c $DISK/c4ke.c ;;
        c4ke.vfs) cp src/c4ke/services/c4ke.vfs.c $DISK/c4ke.vfs.c ;;
        init) cp src/c4ke/services/init.c $DISK/init.c ;;
        vfsload) cp $BIN/vfsload.c $DISK/vfsload.c ;;
        c4sh) cp src/c4sh/c4sh.c $DISK/c4sh.c ;;
        eshell) cp $BIN/eshell.c $DISK/eshell.c ;;
    esac
done
BIN_TEST_SRC="hello tests factorial multifun test-order test-ptrs \
              test_continue test_args test_exit test_printloop \
              test_basic test_malloc test_float mandel rps"
cp src/tests/raycast.c $DISK/raycast.c
for n in $BIN_TEST_SRC; do
    cp src/tests/$n.c $DISK/$n.c 2>/dev/null || true
done
cp include/c4.h include/c4ke.h include/c4m.h $DISK/
cp src/c4ke/include/service.h $DISK/

# ---- C4IX and its userland ------------------------------------------
# modules compiled by 32-bit c4lc (its own preprocessor), linked by
# the 32-bit c4rlink; userland links against libc4ix
C4IX_MODS="boot console va host sl4b task sched vfs sys c4ke loader mmu mmap blk ext2 net init"
# (vm and detach: the hypervisor's, which the page has too: its "C4PC
# hypervisor" system, libjs/hv.js; vmd is vm under another name)
C4IX_USER="hello uhello echo wc cat sh ps bench cycles ls mkdir top spin pin nice fmt gui b4ke cc dmesg free mount umount df cp mkfs chmod shutdown reboot c4si setup ping ifconfig nc netstat httpd hload nslookup hostname date stty ftpserver sshd c4exporter threadtest vm detach ln touch sntp mkfifo fstrim c4configure console sudo session packages"
# userland that also links libarc (gzip and tar): the root archive's unpacker
C4IX_ARC_USER="tar gunzip crc32 splash persist pkg"
# c4sp arena, in cells. 8000000 was a guess with no measurement behind
# it, and at 21 bytes a cell (32-bit: gc.h/cell.h) that is ~168MB --
# more than c4bb has (32MB default), so nothing built this way could
# ever be built INSIDE the machine. The measured floor is 100k-200k
# cells per module (sys, c4ke and libc4ix are the 200k ones); this is
# 2x the worst, and every object it produces is byte-identical to the
# 8000000 one. ~8.4MB, which fits.
# The native (64-bit) build in the Makefile still says 4000000: these
# floors were measured at 32 bits, and an unmeasured change there would
# be the same guess with a smaller number.
C4IX_CELLS=400000
# Source maps (docs/c4-explorer.md, track S): C4IX is compiled -g, so
# that its kernel, libraries and programs carry maps for the Code
# Explorer. A map changes no byte of an image, only adds a trailer. The
# Makefile passes IMG_G (`make IMG_G=-g0` builds without), and writes it
# to .img_g, so a change to it rebuilds C4IX below.
G=${IMG_G--g}
say "c4mp's SMP guests"
# c4mp's SMP guests, and the CPU-local window's, as 32-bit images for
# libjs's processors (cli.js --cpus, docs/c4ix-smp.md); test-libjs runs them
for g in smp0 smp1 deadlock; do
    lc32 -c $C4IX_CELLS -O src/c4mp/guest/$g.c $OUT/c4mp-$g.c4r > /dev/null
done
lc32 -c $C4IX_CELLS -O libjs/tests/src/smpwin.c $OUT/libjs-smpwin.c4r > /dev/null
# the same work on every CPU, for the parallel engine (cli.js --parallel)
lc32 -c $C4IX_CELLS -O libjs/tests/src/spinmp.c $OUT/libjs-spinmp.c4r > /dev/null
# the games that ship accelerators (games/NAME/c4/accel.mjs, libjs/accel.js),
# then C4IX's own (src/c4ix/accel.mjs, as os/c4ix): the list the machine
# loads; and the loader's test, on the bare libc, which test-libjs runs
{ for f in games/*/c4/accel.mjs; do [ -f "$f" ] && basename "$(dirname "$(dirname "$f")")"; done
  for f in src/*/accel.mjs; do [ -f "$f" ] && echo "os/$(basename "$(dirname "$f")")"; done
} | sed 's/.*/"&"/' | paste -sd, - | sed 's/^/[/; s/$/]/' > $OUT/accel.json
lc32 -c $C4IX_CELLS -O -mfuse -fno-builtin -c -conforming -I src/c4ix/libc/include \
    -I libjs/guest libjs/tests/src/accel.c $OUT/.libjs-accel.c4o > /dev/null
./c4rlink32 $OUT/.libjs-accel.c4o .libc-bare/libc-*.c4o -o $OUT/libjs-accel.c4r > /dev/null
rm -f $OUT/.libjs-accel.c4o
# What `b4ke -C /usr` makes in /build, laid out as the
# BUILD.B4K files lay it out: each object and image below is kept there
# as it is built (they are the same bytes; test-c4ix-rebuild checks the
# images), and the root archive ships the tree, so a build inside C4IX
# starts with everything up to date.
PB=$OUT/build
keep() { cp "$1" "$PB/$2"; }
# Rebuilt when ANY of C4IX changed -- kernel, libc4ix, headers, user
# programs -- or the display header its programs include, or IMG_G, or
# the linker (it drops unreached functions, so what it writes changes
# with it), or the compiler ($LC_SRCS). This used to list four kernel files, so an edit to sys.c,
# vfs.c or a user program was silently not built.
if [ ! -f $OUT/c4ix32.c4r ] || [ ! -f $PB/c4ix.c4r ] || \
   [ -n "$(find src/c4ix src/winkit libjs/guest/gui.h libjs/guest/gui.c libjs/guest/snd.h libjs/guest/snd.c $(ls .img_g 2>/dev/null) c4rlink32 $LC_SRCS -newer $OUT/c4ix32.c4r -type f -print -quit)" ]; then
    say "C4IX, compiled $G (c4lc)"
    rm -rf $PB
    mkdir -p $PB/kernel $PB/lib $PB/libc $PB/user $PB/desktop $PB/bin
    objs=""
    step "C4IX's kernel:"
    for m in $C4IX_MODS; do
        item $m
        lc32 -c $C4IX_CELLS -O $G -c -I src/c4ix src/c4ix/$m.c .c4bb_ix_$m.c4o > /dev/null
        objs="$objs .c4bb_ix_$m.c4o"
        keep .c4bb_ix_$m.c4o kernel/$m.c4o
    done
    echo
    ./c4rlink32 $objs -o $OUT/c4ix32.c4r
    keep $OUT/c4ix32.c4r c4ix.c4r
    say "C4IX's libraries: libc4ix and libarc, static and shared, and libgui"
    lc32 -c $C4IX_CELLS -O $G -c -I src/c4ix/include src/c4ix/lib/libc4ix.c .c4bb_ix_lib.c4o > /dev/null
    ./c4rlink32 -r .c4bb_ix_lib.c4o -o .c4bb_libc4ix32.c4l
    keep .c4bb_ix_lib.c4o lib/libc4ix.c4o
    keep .c4bb_libc4ix32.c4l lib/libc4ix.c4l
    # ... and as C4IX's first shared library, /lib/libc4ix.c4s: the same
    # image, which programs linked with -l load at run time. c4rlink
    # records /lib/ and the base name, so the copy it reads is named so.
    mkdir -p .c4bb_lib
    # libarc: inflate, CRC-32 and tar, for vfsload's root archive. -mfuse
    # like c4sp.c4r below: unpacking the archive is the one long job a
    # boot starts, and both machines that read this disk run fused code.
    lc32 -c $C4IX_CELLS -O $G -mfuse -c -I src/c4ix/include src/c4ix/lib/archive.c .c4bb_ix_arc.c4o > /dev/null
    ./c4rlink32 -r .c4bb_ix_arc.c4o -o .c4bb_libarc32.c4l
    keep .c4bb_ix_arc.c4o lib/libarc.c4o
    keep .c4bb_libarc32.c4l lib/libarc.c4l
    # ... and C4IX's shared libraries, which its programs load (c4rlink -l):
    # -fpic, so their code is loaded once and shared by every task. libc4ix
    # has window.h's and cpustat.h's functions too, and libgui the
    # display's (gui.h) and the sound card's (snd.h), so a program built
    # -D C4IX_SHARED carries none of
    # them itself (docs/c4ix-design.md, "Code out of the headers").
    LCPIC="lc32 -c $C4IX_CELLS -O $G -fpic -c -D C4IX_SHARED -I src/c4ix/include"
    $LCPIC src/c4ix/lib/libc4ix.c .c4bb_ix_s_libc4ix.c4o > /dev/null
    $LCPIC src/c4ix/include/window.c .c4bb_ix_s_window.c4o > /dev/null
    $LCPIC src/c4ix/include/wkapp.c .c4bb_ix_s_wkapp.c4o > /dev/null
    $LCPIC src/c4ix/include/cpustat.c .c4bb_ix_s_cpustat.c4o > /dev/null
    ./c4rlink32 -r .c4bb_ix_s_libc4ix.c4o .c4bb_ix_s_window.c4o .c4bb_ix_s_wkapp.c4o .c4bb_ix_s_cpustat.c4o -o .c4bb_lib/libc4ix.c4s > /dev/null
    $LCPIC -mfuse src/c4ix/lib/archive.c .c4bb_ix_s_arc.c4o > /dev/null
    ./c4rlink32 -r .c4bb_ix_s_arc.c4o -o .c4bb_lib/libarc.c4s > /dev/null
    $LCPIC -I libjs/guest libjs/guest/gui.c .c4bb_ix_s_gui.c4o > /dev/null
    $LCPIC -I libjs/guest libjs/guest/snd.c .c4bb_ix_s_snd.c4o > /dev/null
    ./c4rlink32 -r .c4bb_ix_s_gui.c4o .c4bb_ix_s_snd.c4o -o .c4bb_lib/libgui.c4s > /dev/null
    for m in libc4ix window wkapp cpustat arc gui snd; do keep .c4bb_ix_s_$m.c4o lib/shared-$m.c4o; done
    for m in libc4ix libarc libgui; do
        keep .c4bb_lib/$m.c4s lib/$m.c4s
        cp .c4bb_lib/$m.c4s $DISK/c4ix-$m.c4s
    done
    # libc: C4IX's C library (src/c4ix/libc), the second shared library,
    # /lib/libc.c4s. Built -fno-builtin, so printf, malloc and the rest
    # are its own -- except opcodes.c, which is where the VM's opcodes
    # are -- and with libc4ix's syscall layer linked in. Built -fpic,
    # all of it, so its code is loaded once and shared by every task.
    # fp.c (printf's %f, strtod) and math.c are the units that say double.
    step "C4IX's libc:"
    # crypt.c is musl's crypt, whose escapes (\x, octal) want -conforming
    for m in string stdlib stdio unix fp math net netdb posix wchar regcomp regexec tremem fnmatch crypt users musl; do
        item $m
        lc32 -c $C4IX_CELLS -O $G $([ $m = crypt ] && echo -conforming) -fno-builtin -fpic -c -I src/c4ix/libc/include -I src/c4ix/libc src/c4ix/libc/$m.c .c4bb_ix_libc_$m.c4o > /dev/null
        keep .c4bb_ix_libc_$m.c4o libc/$m.c4o
    done
    lc32 -c $C4IX_CELLS -O $G -fpic -c src/c4ix/libc/opcodes.c .c4bb_ix_libc_opcodes.c4o > /dev/null
    lc32 -c $C4IX_CELLS -O $G -fpic -c -I src/c4ix/include src/c4ix/lib/libc4ix.c .c4bb_ix_libc_u.c4o > /dev/null
    ./c4rlink32 -r .c4bb_ix_libc_string.c4o .c4bb_ix_libc_stdlib.c4o .c4bb_ix_libc_stdio.c4o .c4bb_ix_libc_unix.c4o \
        .c4bb_ix_libc_fp.c4o .c4bb_ix_libc_math.c4o .c4bb_ix_libc_net.c4o .c4bb_ix_libc_netdb.c4o .c4bb_ix_libc_posix.c4o \
        .c4bb_ix_libc_wchar.c4o .c4bb_ix_libc_regcomp.c4o .c4bb_ix_libc_regexec.c4o .c4bb_ix_libc_tremem.c4o .c4bb_ix_libc_fnmatch.c4o .c4bb_ix_libc_crypt.c4o .c4bb_ix_libc_users.c4o .c4bb_ix_libc_musl.c4o .c4bb_ix_libc_opcodes.c4o .c4bb_ix_libc_u.c4o -o .c4bb_lib/libc.c4s > /dev/null
    echo
    keep .c4bb_ix_libc_opcodes.c4o libc/opcodes.c4o
    keep .c4bb_ix_libc_u.c4o libc/libc4ix.c4o
    keep .c4bb_lib/libc.c4s lib/libc.c4s
    cp .c4bb_lib/libc.c4s $DISK/c4ix-libc.c4s
    # libiconv (iconv.h): static, beside libc, for the programs that convert
    # text (-l $PB/lib/libiconv.c4l before libc); its tables, musl's, are
    # octal escapes: -conforming
    lc32 -c $C4IX_CELLS -O $G -conforming -fno-builtin -c -I src/c4ix/libc/include -I src/c4ix/libc src/c4ix/libc/iconv.c .c4bb_ix_libc_iconv.c4o > /dev/null
    ./c4rlink32 -r .c4bb_ix_libc_iconv.c4o -o .c4bb_lib/libiconv.c4l > /dev/null
    keep .c4bb_ix_libc_iconv.c4o libc/iconv.c4o
    keep .c4bb_lib/libiconv.c4l lib/libiconv.c4l
    say "libc's tests: libctest, pictest, unixtest, forktest, regextest, iconvtest, pthreadtest, nettest, randtest, bttest, ptytest, credtest, gamedirtest, permtest, privtest, fdtest, mmaptest, pipetest, sptest, boundtest, getpasstest"
    # libctest exercises it (libjs/tests/test-libjs.sh compares its output)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/libctest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-libctest.c4r > /dev/null
    # pictest: two at once must each keep their own libc data
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/pictest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-pictest.c4r > /dev/null
    # unixtest: lseek, fstat, links, waitpid, vfork and execve (M7c)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/unixtest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-unixtest.c4r > /dev/null
    # forktest: fork under the MMU, copies at the same addresses (docs/c4ix-mmu.md)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/forktest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-forktest.c4r > /dev/null
    # regextest: musl's regex, fnmatch and glob, wide characters, the file calls (B8)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/regextest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-regextest.c4r > /dev/null
    # iconvtest: libiconv, popen, aligned blocks (E6 of the editors' plan), glibc's answers
    lc32 -c $C4IX_CELLS -O $G -conforming -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/iconvtest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o .c4bb_lib/libiconv.c4l -l .c4bb_lib/libc.c4s -o $DISK/c4ix-iconvtest.c4r > /dev/null
    # nettest: BSD sockets over loopback, and the names (N5, docs/c4pc-network.md)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/nettest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-nettest.c4r > /dev/null
    # hvweb: the hypervisor on the web (docs/c4pc-hvweb.md), its page's files built in
    python3 -I tools/hvweb-www.py .c4bb_hvweb-www.h $(ls src/c4ix/user/hvweb/* | sort)
    mkdir -p .c4bb_hvweb && mv .c4bb_hvweb-www.h .c4bb_hvweb/hvweb-www.h
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include -I .c4bb_hvweb src/c4ix/user/hvweb.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-hvweb.c4r > /dev/null
    # pthreadtest: pthread.h, errno per thread, FILEs from four threads (docs/c4ix-threads.md)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/pthreadtest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-pthreadtest.c4r > /dev/null
    # randtest: the date and random numbers TLS needs (docs/c4ix-tls.md, TLS0)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/randtest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-randtest.c4r > /dev/null
    # bttest: what m4, flex and bison's gnulib ask of libc (plan-buildtools.md, T0)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/bttest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-bttest.c4r > /dev/null
    # strops: libc's string functions held to their loops, the c4str accelerators' (docs/accel.md 7)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/strops.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-strops.c4r > /dev/null
    # ptytest: pseudo-terminals, their line discipline, sessions (docs/c4ix-ssh.md, S1)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/ptytest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-ptytest.c4r > /dev/null
    # credtest: who a task is, its user and group ids (plan-users.md U1)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/credtest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-credtest.c4r > /dev/null
    # gamedirtest: where a game keeps a user's saves (c4games.h, plan-nonroot NR9)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/gamedirtest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-gamedirtest.c4r > /dev/null
    # permtest: what root and two users may do with files (plan-users.md U2)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/permtest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-permtest.c4r > /dev/null
    # privtest: the calls that are root's, and other users' tasks (plan-users.md U3)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/privtest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-privtest.c4r > /dev/null
    # fdtest: what each descriptor was opened for (docs/c4ix-users.md)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/fdtest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-fdtest.c4r > /dev/null
    # mmaptest: mmap, munmap, mprotect, msync, madvise (plan-mmap.md)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/mmaptest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-mmaptest.c4r > /dev/null
    # pipetest: a pipe's 64 KB, EAGAIN, EPIPE and PIPE_BUF (docs/c4ix-files.md)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/pipetest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-pipetest.c4r > /dev/null
    # sptest: socketpair, both ways, shut, gone, fork and exec (plan-socketpair)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/sptest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-sptest.c4r > /dev/null
    # boundtest: what a program may not hand the kernel (docs/c4ix-users.md);
    # boundops.c has the VM's own opcodes, so no -fno-builtin
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/boundtest.c .c4bb_ix_u.c4o > /dev/null
    lc32 -c $C4IX_CELLS -O $G -c src/c4ix/libc/tests/boundops.c .c4bb_ix_uo.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o .c4bb_ix_uo.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-boundtest.c4r > /dev/null
    # getpasstest: getpass, typed unseen, and cut short by Ctrl-C (libjs/tests/test-c4ix-noecho.mjs)
    lc32 -c $C4IX_CELLS -O $G -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/getpasstest.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc.c4s -o $DISK/c4ix-getpasstest.c4r > /dev/null
    step "C4IX's programs:"
    for u in $C4IX_USER; do
        item $u
        lc32 -c $C4IX_CELLS -O $G -c -D C4IX_SHARED -I src/c4ix/include src/c4ix/user/$u.c .c4bb_ix_u.c4o > /dev/null
        # each loads libc4ix at run time; gui, the display's demo, libgui too
        if [ $u = gui ]; then
            ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libgui.c4s -l .c4bb_lib/libc4ix.c4s -o $DISK/c4ix-$u.c4r > /dev/null
        else
            ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libc4ix.c4s -o $DISK/c4ix-$u.c4r > /dev/null
        fi
        keep .c4bb_ix_u.c4o user/$u.c4o
        keep $DISK/c4ix-$u.c4r bin/c4ix-$u.c4r
    done
    # cedb, the code engine's database server (docs/codeengine.md): src/c4ix/ce's
    # five modules, linked together (BUILD.B4K's names for their objects)
    item cedb
    for m in ce_ces1:ce_ces1 c4rx:ce_c4rx pgwire:ce_pgwire cepg:ce_cepg cedb:cedb; do
        lc32 -c $C4IX_CELLS -O $G -c -D C4IX_SHARED -I src/c4ix/include src/c4ix/ce/${m%%:*}.c .c4bb_ix_${m##*:}.c4o > /dev/null
        keep .c4bb_ix_${m##*:}.c4o user/${m##*:}.c4o
    done
    ./c4rlink32 .c4bb_ix_ce_ces1.c4o .c4bb_ix_ce_c4rx.c4o .c4bb_ix_ce_pgwire.c4o .c4bb_ix_ce_cepg.c4o .c4bb_ix_cedb.c4o -l .c4bb_lib/libc4ix.c4s -o $DISK/c4ix-cedb.c4r > /dev/null
    keep $DISK/c4ix-cedb.c4r bin/c4ix-cedb.c4r
    rm -f .c4bb_ix_ce_ces1.c4o .c4bb_ix_ce_c4rx.c4o .c4bb_ix_ce_pgwire.c4o .c4bb_ix_ce_cepg.c4o .c4bb_ix_cedb.c4o
    # vmd is vm, its argv[0] saying autostart (src/c4ix/user/vm.c)
    cp $DISK/c4ix-vm.c4r $DISK/c4ix-vmd.c4r
    keep $DISK/c4ix-vmd.c4r bin/c4ix-vmd.c4r
    for u in $C4IX_ARC_USER; do
        item $u
        # splash runs while the boot unpacks the root archive, before
        # anything else may have been: it carries its libraries itself
        if [ $u = splash ]; then
            lc32 -c $C4IX_CELLS -O $G -c -I src/c4ix/include src/c4ix/user/$u.c .c4bb_ix_u.c4o > /dev/null
            ./c4rlink32 .c4bb_ix_u.c4o .c4bb_libarc32.c4l .c4bb_libc4ix32.c4l -o $DISK/c4ix-$u.c4r > /dev/null
        else
            lc32 -c $C4IX_CELLS -O $G -c -D C4IX_SHARED -I src/c4ix/include src/c4ix/user/$u.c .c4bb_ix_u.c4o > /dev/null
            ./c4rlink32 .c4bb_ix_u.c4o -l .c4bb_lib/libarc.c4s -l .c4bb_lib/libc4ix.c4s -o $DISK/c4ix-$u.c4r > /dev/null
        fi
        keep .c4bb_ix_u.c4o user/$u.c4o
        keep $DISK/c4ix-$u.c4r bin/c4ix-$u.c4r
    done
    echo
    # the desktop: several modules, linked together (docs/c4ix-desktop.md)
    dobjs=""
    step "C4IX's desktop:"
    # (the C4IX shell's own, then the window kit's, src/winkit, which grin shares)
    for m in shell tools host term files taskmgr apps edit hl explore wall machines netmgr installer pkgq pkggui appwin draw ui wmcore dialog look95 look31 textgrid savers calc notepad clock; do
        item $m
        src=src/c4ix/user/desktop/$m.c
        [ -f $src ] || src=src/winkit/$m.c
        lc32 -c $C4IX_CELLS -O $G -c -D C4IX_SHARED -I src/c4ix/include -I src/c4ix/user/desktop \
            -I src/winkit $src .c4bb_ix_d_$m.c4o > /dev/null
        dobjs="$dobjs .c4bb_ix_d_$m.c4o"
        keep .c4bb_ix_d_$m.c4o desktop/$m.c4o
    done
    # the Calculator's decimal conversions are libc's fp.c, linked in
    lc32 -c $C4IX_CELLS -O $G -c src/c4ix/libc/fp.c .c4bb_ix_d_fp.c4o > /dev/null
    dobjs="$dobjs .c4bb_ix_d_fp.c4o"
    echo
    keep .c4bb_ix_d_fp.c4o desktop/fp.c4o
    ./c4rlink32 $dobjs -l .c4bb_lib/libgui.c4s -l .c4bb_lib/libarc.c4s -l .c4bb_lib/libc4ix.c4s -o $DISK/c4ix-desktop.c4r > /dev/null
    keep $DISK/c4ix-desktop.c4r bin/c4ix-desktop.c4r
    rm -f $dobjs .c4bb_ix_d_*.pp.c
    # the VFS loader: c4ix-vfsload.c4r, NOT plain vfsload.c4r - C4KE
    # has its own boot-time loader of the same name on this shared
    # disk (src/c4ke/bin/vfsload.c), and the two would otherwise
    # silently overwrite each other (they did, until this was caught:
    # C4IX's build ran second, so C4KE started running C4IX's loader
    # under itself - "c4ix-" keeps it consistent with every other
    # C4IX binary here, all of which face the same shared-disk risk).
    say "C4IX's vfsload"
    lc32 -c $C4IX_CELLS -O $G -c -I src/c4ix/include src/c4ix/user/vfsload.c .c4bb_ix_u.c4o > /dev/null
    ./c4rlink32 .c4bb_ix_u.c4o .c4bb_libc4ix32.c4l -o $DISK/c4ix-vfsload.c4r > /dev/null
    keep .c4bb_ix_u.c4o user/vfsload.c4o
    keep $DISK/c4ix-vfsload.c4r bin/c4ix-vfsload.c4r
    # the libraries are kept: the root archive ships them in /usr/lib,
    # so a program can be linked inside the machine
    mv .c4bb_libc4ix32.c4l $OUT/libc4ix32.c4l
    rm -rf .c4bb_lib
    mv .c4bb_libarc32.c4l $OUT/libarc32.c4l
    rm -f .c4bb_ix_*.c4o .c4bb_ix_*.pp.c
else
    say "C4IX is up to date"
fi
# Busybox's network applets (docs/busybox-port.md), beside C4IX's own
# tools: /bin/busybox, and the applets' names in /usr/busybox/bin.
# tools/bb-build.sh compiles them again only when they changed, and links
# them against the libc kept above
C4LC32=$C4LC32 G=$G tools/bb-build.sh 32 $PB/lib/libc.c4s $DISK/c4ix-busybox.c4r $OUT/build-busybox
# ... and /bin/busybox-suid, su and passwd alone, the setuid one (U4)
C4LC32=$C4LC32 G=$G tools/bb-build.sh 32 $PB/lib/libc.c4s $DISK/c4ix-busybox-suid.c4r $OUT/build-busybox-suid suid
# ... and /bin/doas, the setuid OpenDoas (plan-users.md U5)
C4LC32=$C4LC32 G=$G tools/doas-build.sh 32 $PB/lib/libc.c4s $DISK $OUT/build-doas
# ... and /bin/busybox-mmu, the same applets with CONFIG_NOMMU off: they
# fork (C4IX's MMU) where busybox re-executes itself. Names in
# /usr/busybox/mmu/bin.
C4LC32=$C4LC32 G=$G tools/bb-build.sh 32 $PB/lib/libc.c4s $DISK/c4ix-busybox-mmu.c4r $OUT/build-busybox-mmu mmu
# Dropbear (docs/c4ix-ssh.md): /bin/dropbearmulti, and dropbear, dropbearkey,
# dbclient and scp its names. No host key: `sshd on` makes a machine's own.
# tools/db-build.sh compiles again only when the tree changed; DB_LINK: the
# server alone, not its known-answer test and benchmark
DB_LINK=dropbearmulti C4LC32=$C4LC32 G=$G tools/db-build.sh 32 $PB/lib/libc.c4s $DISK $OUT/build-dropbear
# OpenSSH's sftp-server (docs/c4ix-ssh.md, S7): /bin/sftp-server, which
# Dropbear runs for a client's sftp subsystem. tools/sftp-build.sh
# compiles again only when its tree changed
C4LC32=$C4LC32 G=$G tools/sftp-build.sh 32 $PB/lib/libc.c4s $DISK/c4ix-sftp-server.c4r $OUT/build-sftp
# fetch (docs/c4ix-tls.md): /bin/fetch, http and https over libtls and
# BearSSL. The roots it trusts go in /etc/ssl/certs (vfs-games.py).
# BR_LINK: fetch alone, not BearSSL's tests
BR_LINK=fetch C4LC32=$C4LC32 G=$G tools/br-build.sh 32 $PB/lib/libc.c4s $DISK $OUT/build-bearssl

# The games (games/README.md): each one checked out links itself for C4IX
# here, from the objects its c4.mk made, against the libc kept from the
# last time C4IX was built, and puts its data on the disk
# (games/NAME/c4-images.sh).
GAMES=$(for g in games/*/c4-images.sh; do if [ -f "$g" ]; then dirname "$g"; fi; done)
for g in $GAMES; do . $g/c4-images.sh c4ix; done
# ... and none of a game that is not checked out (any more): its programs
# would stay on the disk from an earlier build, in no manifest but on the
# site all the same (libjs/pages.sh leaves Super Blit Kart out)
for g in $(sed -n "s|^[[:space:]]*path = games/||p" .gitmodules); do
    [ -f games/$g/c4-images.sh ] || rm -f $DISK/c4ix-$g.c4r $DISK/c4ix-$g-*.c4r
done
# The ports (ports/README.md), the same way: each one checked out links its
# programs for C4IX (ports/NAME/c4-images.sh c4ix), and one that is not here
# leaves none behind. Only C4IX has them.
PORTS=$(sh tools/ports.sh)
for p in $PORTS; do . $p/c4-images.sh c4ix; done
for p in $(sed -n "s|^[[:space:]]*path = ports/||p" .gitmodules); do
    [ -f ports/$p/c4-images.sh ] || rm -f $DISK/c4ix-$p.c4r $DISK/c4ix-$p-*
done

# ... and with no C4IX under them: the bare machine, and C4DOS (c4's bare
# libc, make libc-bare-objs). The same game objects, but for the C4IX
# platform's (plat-bare.c, dg-bare.c), with libc. Their disk, $OUT/games,
# has the games' files unpacked, since neither the bare machine nor DOS
# can write to a drive, and C4DOS's own files, so it boots C4DOS too.
GAMESDISK=$OUT/games
GAMES_ON_DISK=
GAMEFILES=$OUT/.gamefiles
GAMESTAGE=$OUT/.gamestage
rm -rf $OUT/wolf3d $GAMESDISK $GAMEFILES $GAMESTAGE
mkdir -p $GAMEFILES
# A bare program carries what it uses of libc and no more: c4rlink drops
# every function nothing reaches, in every link (docs/c4dos-design.md
# "Linking a bare program").
if [ -n "$GAMES" ] && ls .libc-bare/*.c4o > /dev/null 2>&1; then
    mkdir -p $GAMESDISK
    step "linking the games for the bare machine and C4DOS:"
    # The games disk stays flat (the bare machine has no directories), but
    # the page's C4DOS disks give each game a directory of its own
    # (\GAMES\DOOM), so what each one put here is noted: $GAMEFILES/NAME.
    # Two games may not put the same name here: the second would replace the
    # first's file, unnoticed until the first was played (The Ace of
    # Penguins and the BSD games each have a canfield.c4r). So each game
    # puts its files in an empty $GAMESTAGE, whose list is that game's, and
    # they go on the disk only if no name of theirs is there already.
    for g in $GAMES; do
        gamefiles=$GAMEFILES/$(basename $g | tr a-z A-Z)
        rm -rf $GAMESTAGE; mkdir -p $GAMESTAGE
        GAMESDISK=$GAMESTAGE
        . $g/c4-images.sh bare
        GAMESDISK=$OUT/games
        (cd $GAMESTAGE && find . -type f) | sed 's|^\./||' | LC_ALL=C sort > $gamefiles
        clash=$( (cd $GAMESDISK && find . -type f) | sed 's|^\./||' | LC_ALL=C sort | LC_ALL=C comm -12 - $gamefiles)
        if [ -n "$clash" ]; then
            echo; echo "build-images: ${gamefiles##*/} puts on the games disk what another game put there:" $clash >&2
            exit 1
        fi
        cp -pR $GAMESTAGE/. $GAMESDISK/
    done
    rm -rf $GAMESTAGE
    echo
fi
if [ -n "$GAMES_ON_DISK" ]; then
    say "the games disk: their data, C4DOS's files, the indexes"
    # (C4DOS's own CONFIG.SYS, made as the C4DOS step below makes the
    # shared disk's, which in a fresh tree is not there yet)
    sed 's/SIZE=[0-9]*/SIZE=16777216/' src/c4dos/fs/CONFIG.SYS > $GAMESDISK/config.sys
    printf 'DEVICE=CONSOLE.SYS FLUSH\nDEVICE=DRIVES.SYS\n' >> $GAMESDISK/config.sys
    # The page runs C4DOS on libjs, whose heap keeps generations, so on
    # this disk a game's memory goes back when it quits (DEVICE=HEAP.SYS,
    # docs/c4dos-design.md "Memory"). Without the line Doom left 14 MB
    # behind each time it ran.
    echo 'DEVICE=HEAP.SYS' >> $GAMESDISK/config.sys
    list=$(echo $GAMES_ON_DISK | sed 's/ /, /g')
    printf '@ECHO OFF\nECHO Welcome to C4DOS\nVER\nECHO These games are on this disk: type %s to play.\n' "$list" > $GAMESDISK/autoexec.bat
    (cd $GAMESDISK && ls -p | grep -v '/$' | grep -v '^manifest.json$' > c4dos.dir)
    # with the files the machine makes from a game's package when it opens
    # them (QUAKE_AS_ZIP=1: pak0.pak from quake106.zip, libjs/unpack.js)
    python3 -I src/c4bb/tests/unpacked.py listings $GAMESDISK
    (cd $GAMESDISK && find . -type f -not -name manifest.json | sed 's|^\./||') | \
        awk 'BEGIN{printf "["} NR>1{printf ","} {printf "\"%s\"", $0} END{print "]"}' > $GAMESDISK/manifest.json
    # and lazy for the web page, as $DISK is below: a file is fetched the
    # first time the machine opens it, so a package's zip costs nothing
    (cd $GAMESDISK && find . -type f -not -name manifest.json -not -name index.json -printf '%s %P\n' | sort -k2) | \
        awk 'BEGIN{printf "["} NR>1{printf ","} {n=$0; sub(/^[0-9]+ /,"",n); printf "[\"%s\",%s]", n, $1} END{print "]"}' \
        > $GAMESDISK/index.json
    python3 -I src/c4bb/tests/unpacked.py index $GAMESDISK
else
    rm -rf $GAMESDISK
fi

# the C4IX VFS manifest and the plain-text sources it references -
# c4ix.vfs.txt is curated SOURCE (see src/c4bb/fs/), copied in like
# c4ke.vfs.txt above, not regenerated with the rest of images/.
# Sources are named c4ix-NAME.c, the same prefix the binaries already
# use, because C4KE and C4IX share this one flat disk and both have a
# "cat.c"/"ps.c"/"top.c" etc of their own - without the prefix the
# two systems' vfsload runs would silently overwrite each other's
# source copies.
say "C4IX's sources on the disk, and c4m as a C4IX program (c4lc)"
# with the block of each game and port that is on the disk (games/NAME/c4ix.vfs.txt,
# ports/NAME/c4ix.vfs.txt): its program, c4ix-NAME*.c4r, or for a port of
# files and no program (ports/fonts: the faces NetSurf draws in) the first
# disk file its block names. Without that, /usr/share/fonts/c4ix was not
# in the manifest and NetSurf drew every page in its internal font
on_disk () {
    ls $DISK/c4ix-$(basename $1)*.c4r > /dev/null 2>&1 && return 0
    [ -f $1/c4ix.vfs.txt ] || return 1
    grep -v '^[[:space:]]*#' $1/c4ix.vfs.txt | grep -q '\.c4r[[:space:]]*$' && return 1
    local f=$(grep -v '^[[:space:]]*#' $1/c4ix.vfs.txt | sed -n 's/^[[:space:]]*[^:]*: \(c4ix-[^[:space:]]*\)[[:space:]]*$/\1/p' | head -1)
    [ -n "$f" ] && [ -f $DISK/$f ]
}
python3 -I src/c4bb/tests/vfs-games.py src/c4bb/fs/c4ix.vfs.txt $DISK/c4ix.vfs.txt \
    $(for g in $GAMES $PORTS; do if on_disk $g; then echo $g; fi; done)
# ... and far enough from vfsload's MAX_ENTRIES: past it the boot drops
# files without a word to the build (tools/vfs-count.py: 80% stops it)
python3 -I tools/vfs-count.py $DISK/c4ix.vfs.txt src/c4ix/user/vfsload.c
# the installer's GRUB entries (/usr/share/install/versions.txt: plan-installer.md)
cp src/c4pc/pc/versions.txt $DISK/c4ix-versions.txt
# the boot logo, for splash (src/c4ix/art/mkc4p.py made it from Kiln's PNG),
# 4:3 and 16:9; and the C4PC hypervisor's control C4IX's, both (Kiln's JPEGs)
cp src/c4ix/art/c4ix.c4p.gz $DISK/c4ix-splash.c4p.gz
cp src/c4ix/art/c4ix-wide.c4p.gz $DISK/c4ix-splash-wide.c4p.gz
cp src/c4ix/art/hv.c4p.gz $DISK/c4ix-splash-hv.c4p.gz
cp src/c4ix/art/hv-wide.c4p.gz $DISK/c4ix-splash-hv-wide.c4p.gz
for n in $C4IX_USER $C4IX_ARC_USER; do
    cp src/c4ix/user/$n.c $DISK/c4ix-$n.c
done
# the desktop's modules, one after another, as its one source file
cat src/winkit/winkit.h src/winkit/wkwin.h src/winkit/textgrid.h src/c4ix/user/desktop/desktop.h \
    src/c4ix/user/desktop/*.c src/winkit/*.c > $DISK/c4ix-desktop.c
cp src/c4ix/c4ix.h $DISK/c4ix.h
cp src/c4ix/include/c4ix_user.h $DISK/c4ix_user.h
cp src/c4ix/include/c4ix_accel.h $DISK/c4ix_accel.h
# c4m as a C4IX program: c4m.c built the way cc builds it inside the
# machine (a C4KE program, run through C4IX's compatibility layer). It
# runs an image as c4m always has -- c4m load-c4r.c -- /usr/lib/c4ke.c4r --
# and lends its guest the FLT of the machine under it.
lc32 -c $C4IX_CELLS -O $G -P -I src/c4ix/include -I include -I . -D C4CC=1 -D __c4cc__=1 c4m.c $DISK/c4ix-c4m.c4r > /dev/null
# what C4IX's own compilers are for (docs/c4ix-desktop.md, part three)
cp src/c4ix/include/window.h $DISK/c4ix-window.h
cp src/c4ix/include/wkapp.h $DISK/c4ix-wkapp.h
# configure's config.guess and config.sub (/usr/share/misc: c4configure)
cp src/c4ix/misc/config.guess $DISK/c4ix-config.guess
cp src/c4ix/misc/config.sub $DISK/c4ix-config.sub
cp src/c4ix/misc/config.site $DISK/c4ix-config.site
# /usr/bin/more: Busybox's less (c4ix.vfs.txt)
cp src/c4ix/misc/more $DISK/c4ix-more
for f in README.txt hello.c bounce.c mouselock.c appdemo.c; do cp src/c4ix/examples/$f $DISK/c4ix-examples-$f; done
# c4th, the Forth that compiles images to stdout (the C4IX shell's
# redirection is its file write), with the sources it reads.
cp c4th32.c4r $DISK/c4th.c4r
mkdir -p $DISK/src/c4th/forth $DISK/src/c4th/tests
cp src/c4th/forth/*.f $DISK/src/c4th/forth/
cp src/c4th/tests/self1.f src/c4th/tests/self1-c4r.f src/c4th/tests/run-main.f $DISK/src/c4th/tests/

# ---- the ladder ------------------------------------------------------
# The ladder's premise is that you climb this disk: C4DOS boots, C4DOS
# boots C4KE, C4KE's RAM filesystem is what finally lets a compiler
# WRITE, and that is what makes C4IX buildable. So the systems above
# each rung have to BE here, as images the machine can load.
#
# The rung is closed as of the DOS API work: C4DOS has a RAM disk
# (DEVICE=RAMDISK.SYS), transients reach it through __c4dos_api
# (include/c4dos.h), so cpp and c4cc can WRITE under DOS -- and the
# kernel extension c4ke_dos.c copies that whole RAM disk into C4KE's
# own RAM filesystem at boot, so the kernel and init C4DOS just built
# are what actually run. c4sp/c4lc still only know how to find C4KE's
# ramfs (custom opcodes a trap-free DOS does not offer), which is
# correct: they are the C4KE rung's tools, used to build C4IX.
# docs/ladder-plan.md tracked the whole climb.
say "the ladder: c4sp (c4lc -O -mfuse), cpp, dostar, dosload and the build kit"
cp $OUT/c4ke32.c4r $DISK/c4ke.c4r
cp $OUT/c4ix32.c4r $DISK/c4ix.c4r

# The toolchain, as machine-loadable images. c4/c4m/c4cc/c4rlink/
# c4rdump are copied by the BIN_ALL loop above; these two were only
# ever host binaries.
# c4sp is the compiler's host, so it is the one image on this disk worth
# building the expensive way: c4lc -O rather than c4cc (A1.5), and -mfuse
# because THIS MACHINE HAS ALL TEN FUSED OPCODES and nothing else that
# reads this disk does. Measured on a real C4IX module, c4lc -R -O -c:
# 1,646,519,810 instructions unfused against 888,446,891 fused, 81.20s
# against 51.84s. The image is smaller too, 124,361 -> 105,864 bytes.
# docs/fused-opcodes.md F7.
$PREPROC -DC4SP_DOS=1 src/c4sp/c4sp.c > .c4bb_c4sp_pp.c
lc32 -R -O -mfuse .c4bb_c4sp_pp.c $DISK/c4sp.c4r > /dev/null
rm -f .c4bb_c4sp_pp.c
$CC -o $DISK/cpp.c4r include/c4dos.h src/c4dos/cpp.c > /dev/null

# c4lc is not an image at all -- it is Lisp that c4sp reads at runtime,
# by bare filename, from the working directory. On this machine that
# directory is the disk, so the whole toolchain has to sit at the top
# level beside c4sp.c4r or none of it loads.
cp src/c4sp/lisp/*.lisp $DISK/

# u0.h is what a C4KE program is compiled against, and the C4IX kernel
# sources are what c4lc is FOR. Both go under src/, mirroring the repo:
# the disk is flat but its keys hold slashes, so a path is just a
# longer name, and src/c4ix/init.c stops colliding with C4KE's own
# init.c at the top level.
cp include/u0.h $DISK/u0.h
mkdir -p $DISK/src/c4ix/include $DISK/src/c4ix/lib $DISK/src/c4ix/user $DISK/src/c4sp
# Two sources the disk carried the BINARIES of but not the source: you
# could run c4sp and C4IX's vfsload on this machine and not rebuild
# either of them, which is exactly the thing the ladder is about.
cp src/c4sp/c4sp.c              $DISK/src/c4sp/c4sp.c
cp src/c4ix/user/vfsload.c      $DISK/src/c4ix/user/vfsload.c
for m in $C4IX_MODS; do cp src/c4ix/$m.c $DISK/src/c4ix/$m.c; done
cp src/c4ix/c4ix.h              $DISK/src/c4ix/c4ix.h
cp src/c4ix/include/c4ix_user.h $DISK/src/c4ix/include/c4ix_user.h
cp src/c4ix/include/c4ix_accel.h $DISK/src/c4ix/include/c4ix_accel.h
cp src/c4ix/include/c4ix_fmt.h  $DISK/src/c4ix/include/c4ix_fmt.h
cp src/c4ix/lib/libc4ix.c       $DISK/src/c4ix/lib/libc4ix.c

# The build kit: one archive of every source a kernel build reaches
# for, the tool that unpacks it, and the batch that drives the whole
# thing. This is the ladder made runnable -- boot c4dos32.c4r on this
# disk, type BUILD, and the machine compiles its own next operating
# system out of the RAM disk.
$CC -o $DISK/dostar.c4r include/c4dos.h src/c4dos/dostar.c > /dev/null
# dosload: LOADLIN for C4DOS. Not required to boot a kernel (plain RUN
# works and injects the API too) -- it is what frees DOS's 4MB scratch
# first and gives the kernel a command line of its own.
$CC -o $DISK/dosload.c4r include/c4dos.h src/c4dos/dosload.c > /dev/null
cp c4ke-src.tar $DISK/ 2>/dev/null || make c4ke-src.tar > /dev/null 2>&1 && cp c4ke-src.tar $DISK/
cp src/c4dos/fs/BUILD.BAT $DISK/build.bat

# ---- C4DOS ----------------------------------------------------------
# The third system on this disk. Built with our own cpp rather than
# gcc -E, because c4dos.c's whole point is that the toolchain can eat
# its own food; raw c4cc32 would skip the '#' lines and compile both
# sides of the clock #if into one image. The clock build is the one
# worth shipping: c4bb HAS a TIME device, and DEVICE=CLOCK.SYS gates it
# at runtime anyway.
#
# config.sys/autoexec.bat/c4dos.dir go on the disk so c4dos32.c4r boots
# against the SAME disk as c4ke32 and c4ix32 -- an embedder that
# already serves this directory gets DOS for the cost of one more
# image. c4dos.dir is generated last, below, because it has to list
# whatever actually ended up here.
if [ -x ./cpp ]; then
    say "C4DOS"
    ./cpp -DC4DOS_CLOCK=1 src/c4dos/c4dos.c > .c4bb_dos_pp.c
    $CC -o $OUT/c4dos32.c4r .c4bb_dos_pp.c > /dev/null
    rm -f .c4bb_dos_pp.c
    sed 's/SIZE=[0-9]*/SIZE=16777216/' src/c4dos/fs/CONFIG.SYS > $DISK/config.sys
    # The board's UART emits each byte as it is written, so the tight
    # A> prompt works here. DOS defaults to a prompt on its own line,
    # because a host libc buffers a partial one.
    echo 'DEVICE=CONSOLE.SYS FLUSH' >> $DISK/config.sys
    # ...and the drives, for the same announced-never-probed reason.
    echo 'DEVICE=DRIVES.SYS' >> $DISK/config.sys
    cp src/c4dos/fs/AUTOEXEC.BAT $DISK/autoexec.bat
else
    echo "c4bb: no ./cpp, skipping c4dos32 (run 'make cpp')" >&2
fi

# C4DOS's directory service IS a file: DIR types c4dos.dir, because the
# raw disk cannot enumerate itself. It is also the name resolver --
# dos_open falls back to a case-insensitive scan of this listing and
# opens the spelling it finds -- so it must carry TRUE on-disk names.
# Generated here, after every other copy.
if [ -f $DISK/config.sys ]; then
    (cd $DISK && ls -p | grep -v '/$' | grep -v '^manifest.json$' > c4dos.dir)
    python3 -I src/c4bb/tests/unpacked.py listings $DISK
fi

# ---- the page's C4DOS disk: libjs/images/dos -------------------------------
# What ?system=c4dos boots (docs/grin-plan.md 3.9): C4DOS, starting grin,
# its graphical shell, from AUTOEXEC.BAT (File > Exit grin comes back to
# A>, where GRIN starts it again), and the games with their data, linked
# from the games disk where the filesystem allows. CONFIG.SYS is its own:
# HEAP.SYS, because libjs's heap keeps generations and a game's memory
# goes back when it quits; DRIVES.SYS HOME=B:, so that a file saved with
# no drive goes to B:, which the page keeps in the browser (the c4dos
# store), and is still there at the next visit; REDIR.SYS TAP, so that
# > >> < and | work at A> and in grin's DOS Prompt windows, for c4cc
# programs too (the machine's console tap). grin is linked whole with the
# bare libc, as the games are, from the objects make grin-objs compiled.
#
# The page disks' directories: listings, lj_put, game_of, games_put,
# games_dirs and disk_indexes, in page-disks.sh (climb-disks.sh uses
# them too, when the Makefile runs it on its own).
. src/c4bb/tests/page-disks.sh

LJDOS=libjs/images/dos
rm -rf $LJDOS
# Its directories: GRIN (grin and its applications), BIN (DOS programs),
# NET (C4DOS's network: NET.SYS and its programs, plan-c4dos-net.md),
# GAMES\NAME (each game and its data); at the root only C4DOS and its two
# files. AUTOEXEC.BAT puts GRIN, BIN and NET on the PATH.
if ls .grin/*.c4o > /dev/null 2>&1 && ls .libc-bare/*.c4o > /dev/null 2>&1 && [ -f $OUT/c4dos32.c4r ]; then
    say "the page's C4DOS disk, booting into grin: $LJDOS"
    mkdir -p $LJDOS/GRIN $LJDOS/BIN
    # libc's objects as library members: only those it needs
    ./c4rlink32 .grin/*.c4o --start-lib .libc-bare/libc-*.c4o -o $LJDOS/GRIN/grin.c4r > /dev/null
    # its applications (docs/grin-plan.md 3.4): main, the kit's class, and
    # import.c in the kit's place; EXITKEY is test-grin's
    for app in clock calc notepad exitkey; do
        [ -f .grinapp/$app.c4o ] || continue
        kit=; [ -f .grinapp/wk-$app.c4o ] && kit=.grinapp/wk-$app.c4o
        ./c4rlink32 .grinapp/$app.c4o $kit .grinapp/import.c4o --start-lib .libc-bare/libc-*.c4o -o $LJDOS/GRIN/$app.c4r > /dev/null
    done
    # DOS programs for trying redirection with, and test-grin's: ASKLINE
    # (bare.c: reads a line through DOS), DOSFILT (a filter; -r is a plain
    # c4cc program's READ and printf, the tap's) and HELLO (c4cc's printf)
    [ -f .grinapp/askline.c4o ] && ./c4rlink32 .grinapp/askline.c4o --start-lib .libc-bare/libc-*.c4o -o $LJDOS/BIN/askline.c4r > /dev/null
    # C4DOS's network (plan-c4dos-net.md N6, D3): NET.SYS and its programs
    # in NET, which CONFIG.SYS loads (with no card it says so, and costs
    # nothing else), and grin's network windows (Program Manager's Network
    # group shows them where NET.SYS has a card); make dosnet32 and
    # grin-netapps built them
    net=
    if [ -f .dosnet/NET.SYS ]; then
        net=1
        mkdir -p $LJDOS/NET
        cp .dosnet/NET.SYS $LJDOS/NET/
        for p in ifconfig ipconfig ping nslookup dhcp nc netstat fetch ftp ftpd update; do
            [ -f .dosnet/$p.c4r ] && cp .dosnet/$p.c4r $LJDOS/NET/
        done
        # the roots FETCH's https trusts (N7): the same bundle as C4IX's
        # /etc/ssl/certs (third_party/ca-certificates)
        cp third_party/ca-certificates/ca-certificates.crt $LJDOS/NET/CACERTS.CRT
        for app in nstatus nping ndown nftp nftpd; do
            [ -f .grinapp/$app.c4r ] && cp .grinapp/$app.c4r $LJDOS/GRIN/
        done
    fi
    $CC -o $LJDOS/BIN/dosfilt.c4r include/c4dos.h src/tests/dosfilt.c > /dev/null
    cp $OUT/hello32.c4r $LJDOS/BIN/hello.c4r
    cp $OUT/c4dos32.c4r $LJDOS/
    if [ -d $GAMESDISK ]; then games_put $LJDOS; uploads_readme $LJDOS B; fi
    sed 's/SIZE=[0-9]*/SIZE=16777216/' src/c4dos/fs/CONFIG.SYS > $LJDOS/config.sys
    printf 'DEVICE=CONSOLE.SYS FLUSH\nDEVICE=DRIVES.SYS HOME=B:\nDEVICE=HEAP.SYS\nDEVICE=REDIR.SYS TAP\n' >> $LJDOS/config.sys
    [ -n "$net" ] && printf 'DEVICE=\\NET\\NET.SYS\n' >> $LJDOS/config.sys
    list=$(echo $GAMES_ON_DISK | sed 's/ /, /g')
    {
        printf '@ECHO OFF\nECHO Welcome to C4DOS\nVER\nPATH \\GRIN;\\BIN%s\n' "${net:+;\\NET}"
        if [ -n "$list" ]; then
            printf 'ECHO The games on this disk, each in its directory in \\GAMES: %s.\n' "$list"
            printf 'ECHO CD \\GAMES\\DOOM, then DOOM, plays Doom; CD \\ comes back.\n'
        fi
        # (no > in an ECHO here: REDIR.SYS would take it for a redirection)
        printf 'ECHO Starting grin: its File menu has Exit grin, back to the prompt.\nGRIN\n'
    } > $LJDOS/autoexec.bat
    listings $LJDOS
    disk_indexes $LJDOS
fi

# c4sc, the compiled c4lc, so C4IX can rebuild itself: /usr's
# BUILD.B4K files run it (docs/c4sc-design.md). The c4ke-root disk below
# carries the same image.
[ -f c4sc32-fused.c4r ] && cp c4sc32-fused.c4r $DISK/c4sc.c4r
# It is copied, not built: `make c4bb-images` builds it first (about two
# minutes after a change to c4lc). Run on its own, this script says when
# the copy is older than what it is compiled from -- C4IX would rebuild
# itself with yesterday's compiler, which once overran the stack
# compiling c4ke.c in test-libjs.
if [ -f c4sc32-fused.c4r ]; then
    for src in src/c4sp/lisp/c4lc*.lisp src/c4sp/lisp/c4r.lisp src/c4sp/lisp/c4opt.lisp \
               src/c4sp/include/gc.h src/c4sc/c4sc.lisp src/c4sc/c4sc-main.c src/c4sc/*.h; do
        if [ "$src" -nt c4sc32-fused.c4r ]; then
            echo "c4bb: WARNING: c4sc32-fused.c4r is older than $src." >&2
            echo "c4bb:          It is COPIED here, not built -- run 'make c4sc32-fused.c4r'." >&2
            break
        fi
    done
fi

# ---- the C4IX root archive -----------------------------------------
# One gzipped tar of the repo itself, unpacked over / by C4IX's vfsload
# at boot (ARCHIVES in c4ix.vfs.txt, in the background).
# The point is the request count: the web page fetches each disk file
# separately, so a few hundred more files as manifest entries would be a
# few hundred more round trips, where this is one. /usr IS the repo as
# git has it (text files only): its src/ is /usr/src, its include/ is
# /usr/include -- beside C4IX's own headers, so a C4 program's
# `#include <u0.h>` and a C4IX program's <c4ix_user.h> both just work --
# and its docs, Makefile and BUILD.B4K are /usr's. The C4IX libraries
# are in /usr/lib. Reproducible: fixed order, owner and times, gzip -n.
# Not libjs/vendor: SpessaSynth's 1.3 MB of JavaScript is the page's,
# and in the RAM filesystem it left too little for C4KE's 256 KB stacks
# when innerbench boots C4KE inside C4IX (test-c4ix-innerbench).
#
# At its end, /build: what `b4ke -C /usr` makes, already made
# (PB above), so a build inside C4IX -- the IDE's, or b4ke's -- starts
# with everything up to date and remakes only what was edited. Order is
# what makes that true: a file's mtime (ST_MTIME, the order of changes;
# its date is the image's, below) is the RAM filesystem's clock when it
# was written (vfs.c), and the archive is written in order, so
# these come after every source, objects before the libraries made from
# them, and libraries before what links them. (In the same archive, not
# a second one: vfsload unpacks each archive in its own task, at once.)
say "the C4IX root archives, c4ix-root.tgz (minimal) and c4ix-dev.tar (/build, for init --dev)"
ROOT=.c4bb_ix_root
rm -rf $ROOT
mkdir -p $ROOT/usr/lib $ROOT/usr/include
if git rev-parse --git-dir > /dev/null 2>&1; then
    git ls-files -- src docs include libjs README.md LICENSE Makefile BUILD.B4K INSTALL.B4K c4.c c4m.c c4m_float.c c4l.c load-c4r.c |
        grep -v '^src/c4bb/images/\|^src/c4or1k/images/\|^libjs/vendor/' |
        while read -r f; do
            [ -f "$f" ] && grep -Iq . "$f" 2>/dev/null || continue
            mkdir -p "$ROOT/usr/$(dirname "$f")"
            cp "$f" "$ROOT/usr/$f"
        done
else
    echo "c4bb: not a git checkout, the root archive carries no sources" >&2
fi
[ -f $OUT/libc4ix32.c4l ] && cp $OUT/libc4ix32.c4l $ROOT/usr/lib/libc4ix.c4l
[ -f $OUT/libarc32.c4l ] && cp $OUT/libarc32.c4l $ROOT/usr/lib/libarc.c4l
cp src/c4ix/include/*.h src/c4ix/include/*.c libjs/guest/gui.h libjs/guest/gui.c libjs/guest/snd.h libjs/guest/snd.c $ROOT/usr/include/
# libc's headers with their directories (sys/, netinet/, arpa/), for
# -fno-builtin -I /usr/include/libc
mkdir -p $ROOT/usr/include/libc
cp -r src/c4ix/libc/include/. $ROOT/usr/include/libc/
# ... and the ports' beside them (PORT/c4/headers.txt): ncurses's curses.h
# and the rest, for c99 ... -lncurses (plan-bsdbuild B1)
sh tools/port-headers.sh $ROOT/usr/include/libc $PORTS
mkdir -p $ROOT/build/bin
cp -r $PB/. $ROOT/build/
# src/c4cc/BUILD.B4K's: built by c4cc above, as they are inside C4IX
for t in c4cc c4rdump c4rlink cpp c4 c4m; do cp $DISK/$t.c4r $ROOT/build/bin/; done
cp $OUT/c4m.pp.c $ROOT/build/c4m.pp.c
BUILT=$(cd $ROOT && {
    find build -name '*.c4o' -o -name '*.pp.c' | sort
    echo build/lib/libc4ix.c4l build/lib/libc4ix.c4s build/lib/libarc.c4l build/lib/libarc.c4s build/lib/libgui.c4s build/lib/libc.c4s
    find build/bin -type f | sort
    echo build/c4ix.c4r
})
# The image's date (image-date.sh): when what this archive holds last
# changed. Its files carry it (tar's mtimes, which persist's unpack sets),
# and vfsload gives c4ix-root.tgz.date to the kernel (SYS_CLOCK 3), which
# dates the system's lazy files by it: they have no time of their own.
IMAGE_DATE=$(bash src/c4bb/tests/image-date.sh)
# Two archives of this tree (plan-minroot, plan-devarch). c4ix-root.tgz,
# what every boot unpacks, is the minimal part: what cc needs
# (/usr/include, /usr/lib's static libraries), /usr's README.md and
# LICENSE, and the examples the headers name -- half a megabyte, where
# the whole is 35, which a 64 MB machine with no MMU and no drive 1 could
# not hold. Its directories by name (--no-recursion), then what is under
# each. c4ix-dev.tar is /build, in the order above, a plain tar: init
# --dev boots with both (DEV_ARCHIVES), and its /usr is the disk's lazy
# usr/ (below), so the whole tree is there. persist does not unpack it:
# each file is read from its span of the tar on the disk, where it is
# (persist.c, boot), so a --dev boot costs no more as the tree grows,
# where inflating the whole tree (c4ix-dev.tgz until 2026-12-24) took 3e9
# cycles and 35 MB of RAM. tools/c4ixtree.py cuts the build package from
# it, and src and devel from usr/.
tar --format=ustar --mtime=@$IMAGE_DATE --owner=0 --group=0 --numeric-owner \
    -C $ROOT -cf $DISK/c4ix-dev.tar --no-recursion $BUILT
rm -f $DISK/c4ix-dev.tgz $DISK/c4ix-dev.tgz.id $DISK/c4ix-dev.tgz.date
MINDIRS=usr
MINALL="usr/include usr/lib"
for m in usr/README.md usr/LICENSE; do [ -f $ROOT/$m ] && MINALL="$MINALL $m"; done
[ -d $ROOT/usr/src/c4ix/examples ] && { MINDIRS="$MINDIRS usr/src usr/src/c4ix"; MINALL="$MINALL usr/src/c4ix/examples"; }
tar --format=ustar --sort=name --mtime=@$IMAGE_DATE --owner=0 --group=0 --numeric-owner \
    -C $ROOT -cf - --no-recursion $MINDIRS --recursion $MINALL | gzip -9n > $DISK/c4ix-root.tgz
# Each one's id, which C4IX's persist keeps with its unpacked copy on
# drive 1: a boot whose archive has the same id unpacks that copy, not this
# (src/c4ix/user/persist.c); and its date, the image's, which vfsload gives
# the kernel (the first archive's, so a --dev boot's too). The id is
# "DIGEST CRC TARSIZE": the tar's CRC-32 (8 hex digits) and size, which
# persist checks against what the archive inflates to, tell a stale copy a
# browser kept from the archive the id names (plan-pgup; the CRC since
# 2026-12-28, the size last, where an older persist reads it)
for a in c4ix-root; do
    echo $IMAGE_DATE > $DISK/$a.tgz.date
    echo "$(sha256sum $DISK/$a.tgz | cut -c1-16) $(python3 -I -c 'import sys, gzip, zlib; print("%08x" % zlib.crc32(gzip.open(sys.argv[1]).read()))' $DISK/$a.tgz) $(gzip -dc $DISK/$a.tgz | wc -c)" > $DISK/$a.tgz.id
done
# ... and /usr's sources, docs and top files as lazy files on the disk too
# (c4ix.vfs.txt's usr/: hostdir(usr/)), as the games' and Busybox's are: the
# IDE's Code tab, cat and cc find them on a boot of the minimal archive, and
# nothing is read until it is opened. Not include/ and lib/, which the
# archive has. A host's lazy file is stamped 0 (vfs.c), older than anything
# made since the boot: a /build installed later (pkg install build) is newer
# than these, and b4ke finds it up to date. c4pc's disk.tar leaves them out
# (Makefile): a PC holds all of disk.tar in memory, and its CD has `src`
rm -rf $DISK/usr
mkdir -p $DISK/usr
cp -a $ROOT/usr/. $DISK/usr/
rm -rf $DISK/usr/include $DISK/usr/lib
rm -rf $ROOT
# What a boot of this disk is made of, as packages: every component the
# installer offers here (c4ix-components.txt) but build, which only
# c4ix-dev.tar has. pkg counts each as installed when something depends on
# it (pkg.c, provided): `pkg install build` installs build, not base and the
# kernel again. c4pc's disk.tar has no usr/, and says src no more (Makefile)
{ echo "# c4ix-provides.txt: the packages a boot of this disk is made of (pkg.c, provided)"
  awk '/^name: /{print $2}' $DISK/c4ix-components.txt | grep -vx build; } > $DISK/c4ix-provides.txt

# The disk's own package repository, /usr/share/pkgs (c4ix.vfs.txt's
# hostdir(pkgs/), /etc/pkg.conf's first line): what `make disk-pkgs` put in
# .c4pc/pkgs-disk (tools/mkpkg.py --disk-repo), the system's packages this
# disk leaves out -- build, and src, devel and libc-tests for a system to
# install -- so that pkg installs them on the page and under cli.js with no
# network. None until that has run: pkg then says no repository has them
rm -rf $DISK/pkgs
if [ -f .c4pc/pkgs-disk/INDEX ]; then
    mkdir -p $DISK/pkgs
    cp -a .c4pc/pkgs-disk/. $DISK/pkgs/
fi

say "the games' sources, for the IDE's Code tab"
# Each game on the disk brings its repository's text files (not data/),
# at their paths in this tree: the source maps of its images name
# games/doom/am_map.c, and C4IX has it at /usr/games/doom/am_map.c
# (c4ix.vfs.txt's games/: hostdir(games/)), where the IDE's Code tab
# looks (explore.c xp_where). Megabytes nobody should download to boot,
# so they are lazy files in c4ix.sizes and index.json and in no
# manifest.json; index.json gives each a hash, by which the page keeps
# what it has read (docs/c4ix-desktop.md, part twenty-one).
# One with a c4/disk-sources.txt brings only the paths that names: c4pc loads
# the whole disk into the PC's memory, and ncurses's documentation, configure
# and Ada95 were 19 MB of it, which left C4IX 32 MB of a 512 MB PC for 64.
rm -rf $DISK/games $DISK/ports
for g in $GAMES $PORTS; do
    ls $DISK/c4ix-$(basename $g)*.c4r > /dev/null 2>&1 || continue
    only=
    [ ! -f $g/c4/disk-sources.txt ] || only=$(grep -v '^#' $g/c4/disk-sources.txt)
    git -C $g ls-files -- $only 2> /dev/null | grep -v '^data/\|^\.\|/\.' |
        while read -r f; do
            [ -f "$g/$f" ] && grep -Iq . "$g/$f" 2>/dev/null || continue
            mkdir -p "$DISK/$g/$(dirname "$f")"
            cp "$g/$f" "$DISK/$g/$f"
        done
done

# Busybox's sources too, for the same Code tab: its source map names
# third_party/busybox/... (tools/bb-build.sh), C4IX's /usr/third_party/busybox
# (c4ix.vfs.txt's hostdir(third_party/)). Lazy as the games' are: in the
# root archive they were 2.2 MB more, and a 64 MB machine could not unpack it
rm -rf $DISK/third_party
git ls-files -- third_party 2> /dev/null |
    while read -r f; do
        [ -f "$f" ] && grep -Iq . "$f" 2>/dev/null || continue
        mkdir -p "$DISK/$(dirname "$f")"
        cp "$f" "$DISK/$f"
    done

# The hostdir(PREFIX) directories of C4IX's manifest, listed: each
# directory under PREFIX gets a .c4ix-dir, from which the kernel makes its
# entries when something first looks in it (vfs.c, vfs_lazydir). The
# boot makes one entry for each hostdir, not one for each of the games'
# thousands of sources and data files, which took seconds.
HOSTDIRS=$(grep -o 'hostdir([^)]*)' $DISK/c4ix.vfs.txt | sed 's/^hostdir(//; s/)$//' | sort -u)
find $DISK -name .c4ix-dir -delete
python3 -I src/c4bb/tests/host-dirs.py $DISK $HOSTDIRS > /dev/null

say "the disk's manifest, sizes and index"
# manifest for the web app's disk loader (recursive: some entries,
# like src/c4ke/c4ke.c, are real subdirectories on purpose - see the
# innerbench comment above); not the games' sources, which are lazy only
(cd $DISK && find . -type f -not -name manifest.json -not -path './games/*' -not -path './ports/*' -not -path './third_party/*' -not -path './usr/*' -not -path './pkgs/*' | sed 's|^\./||') | \
    awk 'BEGIN{printf "["} NR>1{printf ","} {printf "\"%s\"", $0} END{print "]"}' > $DISK/manifest.json

# LAZY LOADING (docs/c4ix-desktop.md, part three). c4ix.sizes is a
# "SIZE NAME" line per file: C4IX's vfsload reads it and makes each
# entry a lazy RAM file that the kernel reads from the host only when
# something first uses it. index.json is the same table for the web
# page, whose worker then fetches a file on first read instead of all
# of them before boot. Written last, after every copy above. The games'
# sources come after the rest: only hostdir(games/) looks for them, and
# vfsload's lookup of a manifest entry finds it before their ~580 lines.
# Every file on the disk is in $OUT/.disk-sizes, for index.json; those in
# the host directories are left out of c4ix.sizes, where vfsload has no
# use for them (their listings name them), but for each one's own
# PREFIX.c4ix-dir: vfsload looks there to know a listing is on the disk.
# The files the machine makes from a game's package when it opens them
# (libjs/unpack.js: QUAKE_AS_ZIP=1's pak0.pak) are in both, as if on the
# disk, after its own files and before the games' sources.
UNPACKED=$(python3 -I src/c4bb/tests/unpacked.py sizes $DISK)
(cd $DISK && { find . -type f -not -name manifest.json -not -name c4ix.sizes -not -name index.json -not -name c4ix.sizes.tmp \
    -not -path './games/*' -not -path './ports/*' -not -path './third_party/*' -not -path './usr/*' -not -path './pkgs/*' -printf '%s %P\n' | sort -k2
    if [ -n "$UNPACKED" ]; then echo "$UNPACKED"; fi
    if [ -d games ]; then find games -type f -printf '%s %p\n' | sort -k2; fi
    if [ -d ports ]; then find ports -type f -printf '%s %p\n' | sort -k2; fi
    if [ -d third_party ]; then find third_party -type f -printf '%s %p\n' | sort -k2; fi
    if [ -d usr ]; then find usr -type f -printf '%s %p\n' | sort -k2; fi
    if [ -d pkgs ]; then find pkgs -type f -printf '%s %p\n' | sort -k2; fi; }) > $OUT/.disk-sizes
awk -v pfx="$HOSTDIRS" 'BEGIN { n = split(pfx, p, " ") }
    { name = substr($0, index($0, " ") + 1)
      for (i = 1; i <= n; i++) if (name == p[i] ".c4ix-dir") { print; next }   # one PREFIX in another too: ports/nano/syntax/
      for (i = 1; i <= n; i++) if (index(name, p[i]) == 1) next; print }' \
    $OUT/.disk-sizes > $DISK/c4ix.sizes.tmp
mv $DISK/c4ix.sizes.tmp $DISK/c4ix.sizes
# index.json lists every file, and c4ix.sizes -- a lazy disk serves only
# what its index names, and without the table vfsload falls back to
# copying all. The games' sources have their hashes in it.
python3 -I src/c4bb/tests/lazy-index.py $DISK $OUT/.disk-sizes games/ ports/ third_party/ usr/ pkgs/
python3 -I src/c4bb/tests/unpacked.py index $DISK
# and the manifest again, so the eager loader sees c4ix.sizes too
(cd $DISK && find . -type f -not -name manifest.json -not -path './games/*' -not -path './ports/*' -not -path './third_party/*' -not -path './usr/*' -not -path './pkgs/*' | sed 's|^\./||') | \
    awk 'BEGIN{printf "["} NR>1{printf ","} {printf "\"%s\"", $0} END{print "]"}' > $DISK/manifest.json

# ---- per-system disks -----------------------------------------------
# APPEND-ONLY SECTION. Everything above builds the ONE shared disk that
# test-c4bb.sh boots, and must not move. This derives two curated disks
# from it by copying named subsets -- no new compilation, so nothing
# here can change what the shared disk contains.
#
# Why two more disks at all: the shared disk is a demonstration that
# three operating systems can live on one, which is a fine thing to
# show and a bad thing to BUILD on. A recovery floppy that boots DOS
# and rebuilds the kernel should not carry C4IX's userland, and a C4KE
# root filesystem carrying its own compiler should not have to share a
# manifest with C4DOS's config.sys.
say "the derived disks: dos-recovery, climb, c4ke-root"
DOSDISK=$OUT/dos-recovery
ROOTDISK=$OUT/c4ke-root
rm -rf $DOSDISK $ROOTDISK
mkdir -p $DOSDISK $ROOTDISK

# --- the emergency recovery disk: DOS, a compiler, and the sources ---
# Boot with: node src/c4bb/sim/cli.js -i -d $DOSDISK $OUT/c4dos32.c4r
# then type BUILD, then RUN dosload.c4r c4ke.c4r
if [ -f $DISK/config.sys ]; then
    cp $DISK/config.sys $DISK/autoexec.bat $DOSDISK/
    for f in dostar.c4r cpp.c4r c4cc.c4r dosload.c4r c4ke-src.tar build.bat; do
        [ -f $DISK/$f ] && cp $DISK/$f $DOSDISK/
    done
    # c4sh is NOT built by BUILD.BAT and the init that is built spawns
    # it, so it has to be here or the kernel comes up with no shell.
    # init.c4r is deliberately absent: the one that boots must be the
    # one the machine just compiled, which is the whole point.
    cp $DISK/c4sh.c4r $DOSDISK/
    # The whole climb, when the pieces exist: LADDER builds C4KE from
    # source with cpp and c4cc, IX builds C4IX with the COMPILED c4lc
    # (docs/c4sc-design.md), and dosload boots either. c4sc.c4r and the
    # C4IX sources are what make the second half possible; without them
    # this stays the C4KE recovery disk it has always been.
    for f in ladder.bat ix.bat c4ix.objs tools-src.tar c4ix-src.tar \
             c4sc.c4r c4rlink.c4r init.c4r c4ke.vfs.c4r \
             c4ix-sh.c4r c4ix-ls.c4r c4ix-cat.c4r c4ix-ps.c4r; do
        [ -f ../../../c4dos-c4ix32/$f ] && cp ../../../c4dos-c4ix32/$f $DOSDISK/
        [ -f $OUT/../../../c4dos-c4ix32/$f ] && cp $OUT/../../../c4dos-c4ix32/$f $DOSDISK/
    done
    [ -f c4dos-c4ix32/config.sys ] && cp c4dos-c4ix32/config.sys $DOSDISK/config.sys
    (cd $DOSDISK && ls -p | grep -v '/$' | grep -v '^manifest.json$' > c4dos.dir)
    (cd $DOSDISK && find . -type f -not -name manifest.json | sed 's|^\./||') | \
        awk 'BEGIN{printf "["} NR>1{printf ","} {printf "\"%s\"", $0} END{print "]"}' > $DOSDISK/manifest.json
fi

# --- the C4KE root filesystem: userland plus the toolchain -----------
# Boot with: node src/c4bb/sim/cli.js -i -m 64 -d $ROOTDISK $OUT/c4ke32.c4r
# The manifest is the base one plus src/c4bb/fs/c4ke-dev.vfs.txt, which
# names the toolchain and C4IX's sources -- both were physically on the
# shared disk and in no manifest, so from inside C4KE they did not
# exist. Concatenated, not duplicated, so it cannot drift.
# Derived by SUBTRACTION, not by listing what to keep. The manifest
# names ~106 entries and every one of them has to be on the disk or the
# boot reports failures, so a hand-curated include list is a standing
# invitation to drift. Copy the shared disk and remove the things that
# belong to the other two systems instead -- what is left is by
# construction everything C4KE's manifest can ask for.
cp -r $DISK/. $ROOTDISK/
# --- the climb disk and the page's ladder disk ------------------------
# Copies of the climb floppy, in climb-disks.sh, which the Makefile's
# c4bb-images runs again on its own after it has remade the floppy from
# what this script built. The games on the disk are written down for it.
echo "$GAMES_ON_DISK" > $OUT/.games-on-disk
. src/c4bb/tests/climb-disks.sh

rm -f $ROOTDISK/manifest.json $ROOTDISK/c4dos.dir
rm -f $ROOTDISK/config.sys $ROOTDISK/autoexec.bat $ROOTDISK/build.bat
rm -f $ROOTDISK/c4ke-src.tar $ROOTDISK/dostar.c4r $ROOTDISK/dosload.c4r
# C4IX's binaries go; C4IX's SOURCES stay, because building them is
# what this disk is for.
rm -f $ROOTDISK/c4ix.c4r $ROOTDISK/c4ix-*.c4r $ROOTDISK/c4ix.vfs.txt
rm -f $ROOTDISK/c4ix-*.c $ROOTDISK/c4ix.h $ROOTDISK/c4ix_user.h $ROOTDISK/c4ix_accel.h
rm -rf $ROOTDISK/games
# The build tools, so C4KE can build C4IX the way it is meant to:
# b4ke drives it, c4sc is the compiled c4lc, c4rlink joins the objects.
# docs/c4sc-design.md and src/c4ke/bin/c4ix.b4k.
$CC -o $ROOTDISK/b4ke.c4r $U0 $BIN/b4ke.c > /dev/null
# tar unpacks an archive into the ramfs (dostar's job, one rung up), and
# save writes the ramfs onto a drive, so what C4KE builds can outlive it.
# docs/climbing-the-ladder.md, docs/c4bb-storage.md.
$CC -o $ROOTDISK/tar.c4r $U0 $BIN/tar.c > /dev/null
$CC -o $ROOTDISK/save.c4r $U0 include/c4bb.h $BIN/save.c > /dev/null
cp c4ix-src.tar $ROOTDISK/ 2>/dev/null || true
[ -f c4sc32-fused.c4r ] && cp c4sc32-fused.c4r $ROOTDISK/c4sc.c4r
cp $BIN/c4ix.b4k $ROOTDISK/
# Every module c4ix.b4k links, or C4KE cannot see what it builds from:
# mmu.c was missing from the developer manifest from the MMU's arrival
# until 2026-11-27.
for o in $(sed -n 's/^LIST c4ix\.objs //p' $BIN/c4ix.b4k); do
    f=src/c4ix/${o%.c4o}.c
    grep -q "^[[:space:]]*${f##*/}: $f\$" src/c4bb/fs/c4ke-dev.vfs.txt ||
        { echo "c4bb: $f (c4ix.b4k's) is not in src/c4bb/fs/c4ke-dev.vfs.txt" >&2; exit 1; }
done
cat src/c4bb/fs/c4ke.vfs.txt src/c4bb/fs/c4ke-dev.vfs.txt > $ROOTDISK/c4ke.vfs.txt
(cd $ROOTDISK && find . -type f -not -name manifest.json | sed 's|^\./||') | \
    awk 'BEGIN{printf "["} NR>1{printf ","} {printf "\"%s\"", $0} END{print "]"}' > $ROOTDISK/manifest.json

echo "c4bb: images built in $OUT"
echo "c4bb: derived disks: $DOSDISK ($(ls $DOSDISK | wc -l) files), $ROOTDISK ($(find $ROOTDISK -type f | wc -l) files)"
