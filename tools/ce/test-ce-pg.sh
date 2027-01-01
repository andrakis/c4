#!/bin/bash
# test-ce-pg -- the code engine's store in PostgreSQL (plan-cepg P2): a real PostgreSQL 17 in
# 32-bit C4IX (c4pc-host --mmu, the images' c4ix32.c4r and disk, as the port's test-postgres
# runs it), and a 32-bit cedb loading a CES1 store into it with `cedb load`: c4lc's tests
# compiled two ways (ce-corpus.sh lc lcO, builds 1 and 2 of a set) and four of the 64-bit
# disk's programs (build 3). Every table of every build checked against the store, row for
# row (tools/ce/ce-pgcheck.mjs: a count and an MD5 each, the images', patch tables' and
# sources' bytes too), after a load that fails in the middle of a COPY first (a store with its
# images cut short: the COPY given up, no protocol error, nothing kept); a load of a build there refused; build 2 dropped (its rows gone, the
# blobs and texts only it used gone, those builds 1 and 3 share kept); a drop of a build not
# there refused; build 2 loaded again, every check as before. Then (plan-cepg P3) cedb
# -b pg answering ce-dbtest.mjs's quick list (CE_ALL=1 the whole list), every answer
# the oracle's, and cedb -b ces1 the same list from the store, both timed in the
# machine. The machine runs tools/ce/ce-pg-run.sh.
# test-ce-pg64 (CE_PG64=1): the same in 64-bit C4IX (c4pc-host64w, c4ix.c4r, the 64-bit
# disk), the 32-bit PostgreSQL through compat32 with the images' 32-bit libraries at
# /lib32, and a 64-bit cedb: Cyron's db's shape. Then (P4, tools/ce/ce-pg-ce.sh) ce's own
# way to it, with this build's ce: ce pg init (a cluster of its own, owned by postgres, 700),
# ce pg load, ce on --backend pg answering on 7070, ce stop taking PostgreSQL down with it.
#   CE_PGSQL=DIR   the postgres install tree (bin, share, lib: the port's build.py --stage)
#   CE_KEEP=1      keep the work folder (.c4pc/cepg, .c4pc/cepg64)
#   CE_PG_RUN=FILE the machine runs FILE in place of tools/ce/ce-pg-run.sh (measuring:
#                  the checks then fail, and its console is out.txt; CE_KEEP=1 keeps it)
#   CE_LIB32=DIR   test-ce-pg64's /lib32 from DIR (libc.c4s, libc4ix.c4s, libarc.c4s, libgui.c4s:
#                  the lib32-32 package's lib/), not from the images' disk
set -u
cd "$(dirname "$0")/../.."
I=${PG_IMAGES:-src/c4bb/images}
if [ -n "${CE_PG64:-}" ]; then
  T=test-ce-pg64; W=.c4pc/cepg64; HOST=./c4pc-host64w; KERNEL=c4ix.c4r; MEM=${CE_PG_MEM:-768}
  LC=./c4sc-host; LINK=./c4rlink; NEED="./c4pc-host64w c4ix.c4r ./c4sc-host ./c4rlink .c4pc/d64/lib/libc4ix.c4s"
  L32=${CE_LIB32:-}; [ -n "$L32" ] && NEED="$NEED $L32/libc4ix.c4s" || NEED="$NEED $I/disk/c4ix-libc4ix.c4s"
else
  T=test-ce-pg; W=.c4pc/cepg; HOST=./c4pc-host; KERNEL=$I/c4ix32.c4r; MEM=${CE_PG_MEM:-512}
  LC=./c4sc-host32; LINK=./c4rlink32; NEED="./c4pc-host ./c4sc-host32 ./c4rlink32 $I/c4ix32.c4r $I/disk/c4ix-libc4ix.c4s"
fi
fail=0
ok()  { echo "  ok    $*"; }
bad() { echo "  FAIL  $*"; fail=1; }
PGSQL=${CE_PGSQL:-}
[ -n "$PGSQL" ] && [ -x "$PGSQL/bin/postgres" ] || { echo "$T: CE_PGSQL must name a postgres install tree (bin/postgres; make postgres-built)"; exit 1; }
for f in $NEED .c4pc/disk64/c4ix-cat.c4r; do
  [ -e $f ] || { echo "$T: no $f"; exit 1; }
done
command -v mke2fs > /dev/null || { echo "$T: no mke2fs"; exit 1; }
rm -rf $W; mkdir -p $W/disk/pg $W/sub
# the store: builds 1 and 2 (a set), and 3
bash tools/ce/ce-corpus.sh --out $W/corpus --db $W/disk/db --id 1 --set cmp-test lc lcO > $W/corpus.out 2>&1 || { bad "ce-corpus"; tail -5 $W/corpus.out; exit 1; }
cp .c4pc/disk64/c4ix-cat.c4r .c4pc/disk64/c4ix-ls.c4r .c4pc/disk64/c4ix-sh.c4r .c4pc/disk64/c4ix-echo.c4r $W/sub/
node tools/ce/ce-import.mjs -q --images $W/sub --db $W/disk/db --id 3 --label 'four programs' > $W/import3.out 2>&1 || { bad "build 3"; cat $W/import3.out; exit 1; }
ok "the store: builds 1 and 2 (c4lc's tests, -O -mfuse and -O), 3 (four 64-bit programs)"
rm -rf $W/corpus
# a 32-bit cedb, as build-images.sh links it: against the images' libc4ix by its
# name in the machine (/lib/libc4ix.c4s), as .c4bb_lib holds it there; a 64-bit one
# as disk64.sh links it (.c4pc/d64/lib)
if [ -n "${CE_PG64:-}" ]; then LIB=.c4pc/d64/lib/libc4ix.c4s
else mkdir -p $W/lib && cp $I/disk/c4ix-libc4ix.c4s $W/lib/libc4ix.c4s; LIB=$W/lib/libc4ix.c4s; fi
for m in ce_ces1 c4rx pgwire cepg cedb; do
  $LC compile -O -g -c -D C4IX_SHARED -I src/c4ix/include src/c4ix/ce/$m.c $W/$m.c4o > $W/cc-$m.log 2>&1 < /dev/null || { bad "cedb's $m.c ($LC)"; grep -v '^;;' $W/cc-$m.log | tail -5; exit 1; }
done
$LINK $W/ce_ces1.c4o $W/c4rx.c4o $W/pgwire.c4o $W/cepg.c4o $W/cedb.c4o -l $LIB -o $W/disk/cedb.c4r > $W/link.log 2>&1 || { bad "cedb linked"; cat $W/link.log; exit 1; }
if [ -n "${CE_PG64:-}" ]; then
  $LC compile -O -g -c -D C4IX_SHARED -I src/c4ix/include src/c4ix/ce/ce.c $W/ce.c4o > $W/cc-ce.log 2>&1 < /dev/null || { bad "ce.c ($LC)"; grep -v '^;;' $W/cc-ce.log | tail -5; exit 1; }
  $LINK $W/ce.c4o -l $LIB -o $W/disk/ce.c4r > $W/link-ce.log 2>&1 || { bad "ce linked"; cat $W/link-ce.log; exit 1; }
  cp tools/ce/ce-pg-ce.sh $W/disk/run-ce.sh
fi
# the machine's own disk: the images' (32-bit), or the 64-bit disk with the 32-bit
# libraries at /lib32, as lib32-32 puts them (links to the disk's files, and copies)
ROOT=$I/disk
if [ -n "${CE_PG64:-}" ]; then
  ROOT=$W/root
  cp -rs "$(realpath .c4pc/disk64)" $ROOT
  mkdir -p $ROOT/lib32
  for l in libc libc4ix libarc libgui; do
    if [ -n "$L32" ]; then cp $L32/$l.c4s $ROOT/lib32/$l.c4s; else cp $I/disk/c4ix-$l.c4s $ROOT/lib32/$l.c4s; fi
  done
fi
# the checks: every build loaded, build 2 out, every build again
# images and patch tables loaded in parts of 4 KB (not 1 MB), so that most have several, and
# patch records (12 bytes) lie across two
echo 4096 > $W/disk/part.txt
node tools/ce/ce-pgcheck.mjs $W/disk/db --sql $W/disk/check.sql --want $W/want13.txt --part 4096 1 2 3 > /dev/null || { bad "ce-pgcheck"; exit 1; }
node tools/ce/ce-pgcheck.mjs $W/disk/db --sql $W/check2.sql --want $W/want2.txt --part 4096 --gone 2 1 2 3 > /dev/null || { bad "ce-pgcheck --gone"; exit 1; }
cmp -s $W/disk/check.sql $W/check2.sql || { bad "the check's SQL differs with --gone"; exit 1; }
echo "1 2 3" > $W/disk/builds.txt; echo 2 > $W/disk/drop.txt
# a store whose images are cut to half their size: its build 3's load fails in the middle of
# the blobs' COPY ("image 0 cannot be read"), first, and gives the COPY up (CopyFail) before it
# rolls back, so that PostgreSQL keeps the connection (no "protocol synchronization was lost")
cp -r $W/disk/db $W/disk/dbbad
find $W/disk/dbbad -path '*/img/*.c4r' | while read f; do truncate -s $(( $(stat -c %s "$f") / 2 )) "$f"; done
# the requests cedb answers there, both ways
Q=--quick; [ "${CE_ALL:-}" = 1 ] && Q=
node tools/ce/ce-dbtest.mjs --requests $W/disk/req.txt $W/disk/db $Q > /dev/null || { bad "ce-dbtest --requests"; exit 1; }
cp -a $PGSQL/bin $PGSQL/share $PGSQL/lib $W/disk/pg/
cp ${CE_PG_RUN:-tools/ce/ce-pg-run.sh} $W/disk/run.sh
mke2fs -q -t ext2 -b 4096 -N 200000 -d $W/disk $W/disk.img 1024M || exit 1
rm -rf $W/disk/pg
RUNCE=; [ -n "${CE_PG64:-}" ] && RUNCE="ash /mnt/a/run-ce.sh < /dev/null 2>&1\n"
printf "wait 4\nmount hd0 /mnt/a\ncd /mnt/a\nash /mnt/a/run.sh < /dev/null 2>&1\n${RUNCE}echo \"== end\"\nsync\nexit\n" > $W/cmds.txt
t0=$(date +%s)
timeout -k 5 ${CE_PG_TIMEOUT:-3600} $HOST --mmu -m $MEM -d $ROOT --disk $W/disk.img $KERNEL < $W/cmds.txt 2>&1 | tr -d '\r' > $W/out.txt
echo "  ---   $HOST ${PIPESTATUS[0]}, $(( $(date +%s) - t0 )) s"
grep -E '^(PG|CE) ' $W/out.txt | grep -v '^CE load [0-9]: ' | sed 's/^/        /'
for s in initdb start createdb; do grep -q "^PG $s rc=0" $W/out.txt || bad "postgres: $s"; done
grep -q '^CE bad rc=1 cannot=1 lost=0 copyfail=1 rolled=0$' $W/out.txt && ok "a load failing in the middle of a COPY (an image cut short): the COPY given up, no protocol error, nothing kept" || bad "the failing load: $(grep '^CE bad' $W/out.txt)"
for b in 1 2 3; do grep -q "^CE load $b rc=0" $W/out.txt && ok "cedb load $b ($(grep "^CE load $b rc=0" $W/out.txt | sed 's/.* rc=0 //'))" || { bad "cedb load $b"; grep "^CE load $b: " $W/out.txt | tail -4; }; done
for k in 1 2 3; do
  w=$W/want13.txt; [ $k = 2 ] && w=$W/want2.txt
  grep "^CHK $k " $W/out.txt | sed "s/^CHK $k /CHK /" > $W/got$k.txt
  if diff $w $W/got$k.txt > $W/diff$k.txt; then ok "check $k: $(wc -l < $w) lines, every table of every build as the store has it"
  else bad "check $k: $(grep -c '^[<>]' $W/diff$k.txt) lines differ"; head -12 $W/diff$k.txt; fi
done
grep -q '^CE again rc=1 1$' $W/out.txt && ok "a load of a build there: refused (never rewritten)" || bad "load again: $(grep '^CE again' $W/out.txt)"
grep -q '^CE drop 2 rc=0' $W/out.txt && ok "cedb drop 2: its rows gone; the blobs and texts only it used gone, the shared ones kept (check 2)" || bad "drop 2"
grep -q '^CE drop99 rc=1 1$' $W/out.txt && ok "a drop of a build not there: refused" || bad "drop 99: $(grep '^CE drop99' $W/out.txt)"
grep -q '^CE reload 2 rc=0' $W/out.txt && ok "build 2 loaded again (check 3)" || bad "reload 2"
for be in pg ces1; do
  if grep -q "^CE serve $be rc=0" $W/out.txt && debugfs -R "dump /ans-$be.txt $W/ans-$be.txt" $W/disk.img > /dev/null 2>&1; then
    node tools/ce/ce-dbtest.mjs --answers $W/ans-$be.txt $W/disk/db $Q --backend $be --label "cedb -b $be: " > $W/cmp-$be.txt 2>&1 || fail=1
    head -1 $W/cmp-$be.txt; grep FAIL $W/cmp-$be.txt | sed -n '2,10p'
    echo "        (in the machine: $(wc -l < $W/disk/req.txt) requests in $(grep "^CE serve $be rc=0" $W/out.txt | sed 's/.* rc=0 //'))"
  else bad "cedb -1 -b $be -: $(grep "^CE serve $be" $W/out.txt | head -3)"; fi
done
grep -q '^PG stop rc=0' $W/out.txt || bad "postgres: stop"
if [ -n "${CE_PG64:-}" ]; then
  grep '^CEP ' $W/out.txt | grep -v '^CEP \(ls\|pginit\|reinit\|on\|stop\): ' | sed 's/^/        /'
  cep() { if grep -q "$2" $W/out.txt; then ok "$1"; else bad "$1: $(grep "^CEP $3" $W/out.txt | head -3)"; fi; }
  cep "ce init" '^CEP init rc=0' init
  cep "ce pg, before: not made here" '^CEP state0: .*not made here' state0
  cep "ce pg init: a cluster in /var/ce/pg ($(grep '^CEP pginit rc=0' $W/out.txt | sed 's/.* rc=0 //'))" '^CEP pginit rc=0' pginit
  cep "... owned by postgres, 700" '^CEP ls: drwx------ .* postgres .* pg$' ls
  cep "... left as it was found: stopped" '^CEP state1: .*, stopped' state1
  cep "ce pg load 1 ($(grep '^CEP load rc=0' $W/out.txt | sed 's/.* rc=0 //'))" '^CEP load rc=0' load
  cep "ce pg load 1 again: refused" '^CEP again rc=1 1$' again
  cep "ce pg init on a cluster there, running: fine" '^CEP reinit rc=0' reinit
  cep "ce on --roles db --backend pg, PostgreSQL stopped and its log directory gone (as after a boot)" '^CEP on rc=0' on
  cep "... cedb on 7070 answering from PostgreSQL" '^CEP ping: {"cedb":1,"backend":"pg","build":1}' ping
  cep "... a build's images from it" '^CEP images: {"build":1,"items":\[{"id":0,' images
  cep "... ce.conf: backend = pg" '^CEP conf: backend = pg' conf
  cep "ce stop: PostgreSQL stopped with cedb" '^CEP stop: ce: stopped PostgreSQL' stop
  cep "... and stays stopped" '^CEP state3: .*, stopped' state3
  cep "ce off" '^CEP off rc=0' off
fi
grep -n 'c4ix: task.*\(fault\|killed\)\|panic' $W/out.txt | head -5
[ -z "${CE_KEEP:-}" ] && [ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "$T: OK" || { echo "$T: FAILED (the machine's console: $W/out.txt)"; exit 1; }
