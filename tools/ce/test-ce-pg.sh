#!/bin/bash
# test-ce-pg -- the code engine's store in PostgreSQL (plan-cepg P2): a real PostgreSQL 17 in
# 32-bit C4IX (c4pc-host --mmu, the images' c4ix32.c4r and disk, as the port's test-postgres
# runs it), and a 32-bit cedb loading a CES1 store into it with `cedb load`: c4lc's tests
# compiled two ways (ce-corpus.sh lc lcO, builds 1 and 2 of a set) and four of the 64-bit
# disk's programs (build 3). Every table of every build checked against the store, row for
# row (tools/ce/ce-pgcheck.mjs: a count and an MD5 each, the images', patch tables' and
# sources' bytes too); a load of a build there refused; build 2 dropped (its rows gone, the
# blobs and texts only it used gone, those builds 1 and 3 share kept); a drop of a build not
# there refused; build 2 loaded again, every check as before. The machine runs
# tools/ce/ce-pg-run.sh.
#   CE_PGSQL=DIR   the postgres install tree (bin, share, lib: the port's build.py --stage)
#   CE_KEEP=1      keep the work folder (.c4pc/cepg)
set -u
cd "$(dirname "$0")/../.."
I=${PG_IMAGES:-src/c4bb/images}
W=.c4pc/cepg
fail=0
ok()  { echo "  ok    $*"; }
bad() { echo "  FAIL  $*"; fail=1; }
PGSQL=${CE_PGSQL:-}
[ -n "$PGSQL" ] && [ -x "$PGSQL/bin/postgres" ] || { echo "test-ce-pg: CE_PGSQL must name a postgres install tree (bin/postgres; make postgres-built)"; exit 1; }
for f in ./c4pc-host ./c4sc-host32 ./c4rlink32 $I/c4ix32.c4r $I/disk/c4ix-libc4ix.c4s .c4pc/disk64/c4ix-cat.c4r; do
  [ -e $f ] || { echo "test-ce-pg: no $f"; exit 1; }
done
command -v mke2fs > /dev/null || { echo "test-ce-pg: no mke2fs"; exit 1; }
rm -rf $W; mkdir -p $W/disk/pg $W/sub
# the store: builds 1 and 2 (a set), and 3
bash tools/ce/ce-corpus.sh --out $W/corpus --db $W/disk/db --id 1 --set cmp-test lc lcO > $W/corpus.out 2>&1 || { bad "ce-corpus"; tail -5 $W/corpus.out; exit 1; }
cp .c4pc/disk64/c4ix-cat.c4r .c4pc/disk64/c4ix-ls.c4r .c4pc/disk64/c4ix-sh.c4r .c4pc/disk64/c4ix-echo.c4r $W/sub/
node tools/ce/ce-import.mjs -q --images $W/sub --db $W/disk/db --id 3 --label 'four programs' > $W/import3.out 2>&1 || { bad "build 3"; cat $W/import3.out; exit 1; }
ok "the store: builds 1 and 2 (c4lc's tests, -O -mfuse and -O), 3 (four 64-bit programs)"
rm -rf $W/corpus
# a 32-bit cedb, as build-images.sh links it: against the images' libc4ix by its
# name in the machine (/lib/libc4ix.c4s), as .c4bb_lib holds it there
mkdir -p $W/lib && cp $I/disk/c4ix-libc4ix.c4s $W/lib/libc4ix.c4s
for m in ce_ces1 c4rx pgwire cepg cedb; do
  ./c4sc-host32 compile -O -g -c -D C4IX_SHARED -I src/c4ix/include src/c4ix/ce/$m.c $W/$m.c4o > $W/cc-$m.log 2>&1 < /dev/null || { bad "cedb's $m.c at 32 bits"; grep -v '^;;' $W/cc-$m.log | tail -5; exit 1; }
done
./c4rlink32 $W/ce_ces1.c4o $W/c4rx.c4o $W/pgwire.c4o $W/cepg.c4o $W/cedb.c4o -l $W/lib/libc4ix.c4s -o $W/disk/cedb.c4r > $W/link.log 2>&1 || { bad "cedb linked"; cat $W/link.log; exit 1; }
# the checks: every build loaded, build 2 out, every build again
node tools/ce/ce-pgcheck.mjs $W/disk/db --sql $W/disk/check.sql --want $W/want13.txt 1 2 3 > /dev/null || { bad "ce-pgcheck"; exit 1; }
node tools/ce/ce-pgcheck.mjs $W/disk/db --sql $W/check2.sql --want $W/want2.txt --gone 2 1 2 3 > /dev/null || { bad "ce-pgcheck --gone"; exit 1; }
cmp -s $W/disk/check.sql $W/check2.sql || { bad "the check's SQL differs with --gone"; exit 1; }
echo "1 2 3" > $W/disk/builds.txt; echo 2 > $W/disk/drop.txt
cp -a $PGSQL/bin $PGSQL/share $PGSQL/lib $W/disk/pg/
cp tools/ce/ce-pg-run.sh $W/disk/run.sh
mke2fs -q -t ext2 -b 4096 -N 200000 -d $W/disk $W/disk.img 1024M || exit 1
rm -rf $W/disk/pg
printf "wait 4\nmount hd0 /mnt/a\ncd /mnt/a\nash /mnt/a/run.sh < /dev/null 2>&1\necho \"== end\"\nsync\nexit\n" > $W/cmds.txt
t0=$(date +%s)
timeout -k 5 ${CE_PG_TIMEOUT:-3600} ./c4pc-host --mmu -m ${CE_PG_MEM:-512} -d $I/disk --disk $W/disk.img $I/c4ix32.c4r < $W/cmds.txt 2>&1 | tr -d '\r' > $W/out.txt
echo "  ---   c4pc-host ${PIPESTATUS[0]}, $(( $(date +%s) - t0 )) s"
grep -E '^(PG|CE) ' $W/out.txt | grep -v '^CE load [0-9]: ' | sed 's/^/        /'
for s in initdb start createdb; do grep -q "^PG $s rc=0" $W/out.txt || bad "postgres: $s"; done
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
grep -q '^PG stop rc=0' $W/out.txt || bad "postgres: stop"
grep -n 'c4ix: task.*\(fault\|killed\)\|panic' $W/out.txt | head -5
[ -z "${CE_KEEP:-}" ] && [ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-ce-pg: OK" || { echo "test-ce-pg: FAILED (the machine's console: $W/out.txt)"; exit 1; }
