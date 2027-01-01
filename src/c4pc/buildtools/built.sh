#!/bin/bash
# built.sh NAME [DEP...] -- make NAME-built (helios ~/gate/plans/plan-buildtools.md,
# T1-T3): a build tool built inside 32-bit C4IX by its own configure and
# make, and its staged tree brought out for mkpkg (pkgs/NAME.txt's tree:).
#
# ports/NAME's files, as git has them, go onto an ext2 disk with the
# release tarball's file times (mtimes.py, from the fork's c4/mtimes): C4IX
# cannot set a file's time, and a checkout's times would have automake's
# rules remake aclocal.m4, configure, the Makefile.ins and the manuals
# (pdpmake takes a target as new as a prerequisite as out of date, so one
# time for all is not enough). Each DEP's staged tree (.c4pc/built/DEP/ix32,
# m4 for flex and bison) goes onto the disk too, its usr/bin first on the
# build's PATH (/mnt/a/deps/usr/bin). The session runs ports/NAME/c4/build.sh
# under ash (c4configure, make, make install DESTDIR=/mnt/a/stage); the
# stage comes back to .c4pc/built/NAME/ix32 and the build's log to
# .c4pc/built/NAME/build32.log.
#   BUILT_MB=N   the disk's size (default 256)   BUILT_MEM=N  C4IX's memory, MB (default 256)
#   BUILT_K=1    make keeps going past a failure (MAKEFLAGS=k): every unit
#                that fails, in one run, for a survey
#   BUILT_REUSE=1  the last run's disk, objects and all, with c4/build.sh as
#                it is now (a failed build keeps its disk): for trying fixes
#   BUILT_CACHE=1  configure starts from the last run's config.cache
#                  (.c4pc/built-work/NAME.cache): for trying fixes, never for
#                  the build a package is made from
#   BUILT_PRECOMPILE=1  ports/NAME/c4/precompile.sh first, on the host, in the
#                  disk's copy of the tree, with c99-host first on PATH as c99
#                  (C4IX's c99 compiler as it runs on the host: the same
#                  objects): a development build's objects in minutes, C4IX's
#                  make finding them up to date (plan-perl §3). Never for the
#                  build a package is made from
#   BUILT_RECORD=1  the session's compiles (-c) are written down, not made:
#                  c99-record first on PATH as c99 leaves an empty object
#                  and a line in /c4record.txt (a link, a probe that
#                  compiles and links at once, or a compile in the tree's
#                  top folder, BUILT_PRECOMPILE's, is C4IX's c99's). Its make
#                  fails at the first link of them, so BUILT_K=1 with it
#   BUILT_XSONLY=1  (perl, with BUILT_PRECOMPILE and BUILT_RECORD: make
#                  perl-cc-kit) C4_XSONLY for c4/build.sh: miniperl, then
#                  the static extensions only, no stage; the disk is kept
#                  for perlcc.py's kit, which needs their compiles written
#                  down and their generated sources
#   BUILT_REPLAY=1  with BUILT_REUSE=1, after a BUILT_RECORD session:
#                  replay.py runs the compiles written down on the host
#                  (c99-host: C4IX's compiler, the same objects), writes the
#                  objects onto the disk newer than all the session made,
#                  and takes c99-record away; the session then links and
#                  goes on. A port's objects that need its own programs run
#                  first (perl's extensions, from miniperl's xsubpp) in
#                  minutes, not hours. Never for the build a package is
#                  made from
#   BUILT_KEEP=1  a build that succeeds keeps its disk as well (the build
#                  tree, for running a port's own tests in C4IX after it,
#                  and for BUILT_REUSE)
set -u
N=${1:?NAME}; shift
P=ports/$N
W=.c4pc/built-work/$N
OUT=.c4pc/built/$N
IMAGES=${BUILT_IMAGES:-src/c4bb/images}
for t in mke2fs debugfs; do command -v $t > /dev/null || { echo "built: no $t (e2fsprogs)"; exit 1; }; done
[ -f $P/c4/build.sh ] || { echo "built: no $P/c4/build.sh (is ports/$N checked out?)"; exit 1; }
[ -f $IMAGES/c4ix32.c4r ] && [ -x ./c4pc-host ] || { echo "built: no $IMAGES/c4ix32.c4r or c4pc-host (make c4pc-host c4bb-images)"; exit 1; }
# configure's cache, on the disk: empty, or the last run's when asked
C="BUILT_CACHE=/mnt/a/config.cache "
[ "${BUILT_K:-0}" = 1 ] && C="${C}MAKEFLAGS=k "
[ "${BUILT_RECORD:-0}" = 1 ] && C="${C}BUILT_RECORD_TOP=/mnt/a/$N "
[ "${BUILT_XSONLY:-0}" = 1 ] && C="${C}C4_XSONLY=1 "
if [ "${BUILT_REUSE:-0}" = 1 ] && [ -f $W/disk.img ]; then
  # the last run's disk, its objects and all, with c4/build.sh as it is now:
  # for trying fixes to the build, never for the build a package is made from
  echo "built: the last run's disk again (BUILT_REUSE), c4/build.sh as it is now"
  e2fsck -fy $W/disk.img > /dev/null 2>&1     # (a session stopped by hand leaves it unclean)
  debugfs -w -R "rm /$N/c4/build.sh" $W/disk.img > /dev/null 2>&1
  debugfs -w -R "write $P/c4/build.sh /$N/c4/build.sh" $W/disk.img > /dev/null 2>&1
  if [ "${BUILT_REPLAY:-0}" = 1 ]; then
    echo "built: the last session's compiles on the host (BUILT_REPLAY)"
    python3 -I $(dirname $0)/replay.py $W $N . || { echo "built: replay failed ($W/replay.log)"; grep -B3 FAILED $W/replay.log | head -30; exit 1; }
  fi
  REUSED=1
  C="${C}BUILT_SKIPCONF=1 "
else
REUSED=0
rm -rf $W && mkdir -p $W/src/$N $W/src/deps
(cd $P && git ls-files -z | tar --null -cf - -T -) | tar -xf - -C $W/src/$N || exit 1
for d in "$@"; do
  [ -d .c4pc/built/$d/ix32 ] || { echo "built: $N needs $d's staged tree: make $d-built first"; exit 1; }
  cp -a .c4pc/built/$d/ix32/. $W/src/deps/
done
python3 -I $(dirname $0)/mtimes.py $P $W/src/$N || exit 1
if [ "${BUILT_RECORD:-0}" = 1 ]; then
  echo "built: the session's compiles written down, not made (BUILT_RECORD)"
  mkdir -p $W/src/deps/usr/bin
  cp $(dirname $0)/c99-record $W/src/deps/usr/bin/c99 && chmod 755 $W/src/deps/usr/bin/c99
fi
touch -h -d @$(git -C $P log -1 --format=%ct) $W/src $W/src/deps
if [ "${BUILT_PRECOMPILE:-0}" = 1 ]; then
  [ -f $P/c4/precompile.sh ] || { echo "built: no $P/c4/precompile.sh for BUILT_PRECOMPILE"; exit 1; }
  echo "built: $N's objects made on the host first ($P/c4/precompile.sh, c99-host)"
  # built.sh runs at the tree's top (W, OUT and P are relative to it)
  mkdir -p $W/bin $OUT
  T=$(pwd)
  ln -sf $T/src/c4pc/buildtools/c99-host $W/bin/c99
  [ "$(PATH=$T/$W/bin:$PATH command -v c99)" = $T/$W/bin/c99 ] && [ -x $T/c4sc-host32 ] \
    || { echo "built: c99-host or c4sc-host32 missing"; exit 1; }
  (cd $W/src/$N && C4_TREE=$T PATH=$T/$W/bin:$PATH bash c4/precompile.sh) \
    > $OUT/precompile.log 2>&1 < /dev/null \
    || { echo "built: precompile failed ($OUT/precompile.log)"; tail -8 $OUT/precompile.log; exit 1; }
  tail -2 $OUT/precompile.log
fi
if [ "${BUILT_CACHE:-0}" = 1 ] && [ -f .c4pc/built-work/$N.cache ]; then
  cp .c4pc/built-work/$N.cache $W/src/config.cache
fi
mke2fs -q -t ext2 -b 1024 -N 65536 -d $W/src $W/disk.img ${BUILT_MB:-256}M || exit 1
fi
{
  echo 'mount hd0 /mnt/a'
  echo "cd /mnt/a/$N"
  # its output to the session too, as it goes, and to the disk
  echo "${C}PATH=/mnt/a/deps/usr/bin:/usr/busybox/mmu/bin:/usr/busybox/bin:/bin ash -c 'ash c4/build.sh /mnt/a/stage; echo BUILT-EXIT \$?' < /dev/null 2>&1 | tee /mnt/a/build.log"
  # BUILT_REPLAY's objects are made newer than this
  [ "${BUILT_RECORD:-0}" = 1 ] && echo 'touch /mnt/a/c4stamp'
  echo 'cd /'
  echo 'umount /mnt/a'
  echo 'exit'
} > $W/in.txt
t0=$(date +%s)
echo "built: $N inside 32-bit C4IX ($(git -C $P log -1 --format=%h) of ports/$N${*:+, with $*})"
# the real clock (host.c --clock), even from make: files dated as the host dates them, so
# BUILT_REUSE judges them right, and the guest's timeouts agree with the host's
timeout ${BUILT_TIMEOUT:-7200} ./c4pc-host --clock ${BUILT_CLOCK:-wall} --mmu -m ${BUILT_MEM:-256} -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r \
  < $W/in.txt 2>&1 | tr -d '\r' > $W/session.txt
rc=$(grep -a -o 'BUILT-EXIT [0-9]*' $W/session.txt | tail -1 | cut -d' ' -f2)
echo "built: session $(( $(date +%s) - t0 )) s, build.sh's status ${rc:-none}"
mkdir -p $OUT
debugfs -R "dump /build.log $OUT/build32.log" $W/disk.img > /dev/null 2>&1
debugfs -R "dump /config.cache .c4pc/built-work/$N.cache.new" $W/disk.img > /dev/null 2>&1
[ -s .c4pc/built-work/$N.cache.new ] && mv .c4pc/built-work/$N.cache.new .c4pc/built-work/$N.cache
[ "$rc" = 0 ] || { echo "built: $N's build failed: $OUT/build32.log, $W/session.txt"; tail -15 $OUT/build32.log 2>/dev/null; echo "built: the disk is kept for a look: $W/disk.img (debugfs; the next run removes it)"; exit 1; }
if [ "${BUILT_XSONLY:-0}" = 1 ]; then
  echo "built: BUILT_XSONLY: no stage; the disk is kept for perlcc.py kit: $W/disk.img"
  exit 0
fi
rm -rf $OUT/ix32 $W/stage
debugfs -R "rdump /stage $W" $W/disk.img > /dev/null 2>&1
[ -d $W/stage ] || { echo "built: no /stage on the disk"; exit 1; }
mv $W/stage $OUT/ix32
if [ "${BUILT_KEEP:-0}" = 1 ]; then echo "built: the disk is kept (BUILT_KEEP): $W/disk.img"; else rm -f $W/disk.img; fi
echo "built: $OUT/ix32: $(find $OUT/ix32 -type f | wc -l) files, $(du -sh $OUT/ix32 | cut -f1)"
