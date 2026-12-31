#!/bin/bash
# p6-disk.sh -- plan-cepg P6: the disk for the code engine's PostgreSQL comparison in the browser
# (libjs, 32-bit C4IX: the page has no compat32), as a directory both the page (?disk=URL, lazy:
# index.json) and cli.js (-d DIR) boot from. It is the 32-bit images' disk (links to its files)
# with /cepg.tar and /p6-run.sh added, as ordinary files of the disk (c4ix.sizes, index.json,
# manifest.json). A lazy disk's directories are C4IX's only with listings of their own (the
# images' hostdirs: .c4ix-dir), so /cepg is one archive, which the run unpacks into RAM:
#   cepg/pg        PostgreSQL's tree (bin, share, lib: the port's build.py --stage)
#   cepg/db        test-ce-pg's store: c4lc's tests two ways (builds 1, 2: a set), four 64-bit
#                  programs (3); the OpenRISC pair's store too
#   cepg/cedb.c4r  this tree's 32-bit cedb, linked as build-images.sh links it
#   cepg/req.txt   ce-dbtest.mjs's quick list (CE_ALL=1 the whole)
#   cepg/ces1-ref.txt  the store's answers to them from this host's 32-bit cedb, every one first
#                  checked against the oracle here (ce-dbtest --answers); the machine's must be
#                  the same bytes (C4IX has no md5sum)
#   cepg/www       the code engine's page (src/c4ix/ce/www), for the smoke check
#   cepg/run.sh    the run (tools/ce/p6-run.sh)
#   tools/ce/p6-disk.sh [OUT]     (.c4pc/p6disk)
#   CE_PGSQL=DIR (the tree), PG_IMAGES=DIR (src/c4bb/images: disk/, c4ix32.c4r)
set -u
cd "$(dirname "$0")/../.."
OUT=${1:-.c4pc/p6disk}
I=${PG_IMAGES:-src/c4bb/images}
PGSQL=${CE_PGSQL:-}
W=.c4pc/p6work
say() { echo "p6-disk: $*"; }
[ -n "$PGSQL" ] && [ -x "$PGSQL/bin/postgres" ] || { say "CE_PGSQL must name a postgres install tree"; exit 1; }
for f in $I/disk/index.json $I/disk/c4ix.sizes $I/disk/c4ix-libc4ix.c4s $I/c4ix32.c4r ./c4sc-host32 ./c4rlink32 .c4pc/disk64/c4ix-cat.c4r; do
  [ -e $f ] || { say "no $f"; exit 1; }
done
rm -rf $OUT $W; mkdir -p $W
cp -rs "$(realpath $I/disk)" $OUT
mkdir -p $W/cepg
C=$W/cepg
# the store, as test-ce-pg makes it
bash tools/ce/ce-corpus.sh --out $W/corpus --db $C/db --id 1 --set cmp-test lc lcO > $W/corpus.out 2>&1 || { say "ce-corpus failed"; tail -5 $W/corpus.out; exit 1; }
mkdir -p $W/sub
cp .c4pc/disk64/c4ix-cat.c4r .c4pc/disk64/c4ix-ls.c4r .c4pc/disk64/c4ix-sh.c4r .c4pc/disk64/c4ix-echo.c4r $W/sub/
node tools/ce/ce-import.mjs -q --images $W/sub --db $C/db --id 3 --label 'four programs' > $W/import3.out 2>&1 || { say "build 3 failed"; cat $W/import3.out; exit 1; }
say "the store: builds 1-3 ($(du -sh $C/db | cut -f1))"
# the 32-bit cedb
mkdir -p $W/lib && cp $I/disk/c4ix-libc4ix.c4s $W/lib/libc4ix.c4s
for m in ce_ces1 c4rx pgwire cepg cedb; do
  ./c4sc-host32 compile -O -g -c -D C4IX_SHARED -I src/c4ix/include src/c4ix/ce/$m.c $W/$m.c4o > $W/cc-$m.log 2>&1 < /dev/null || { say "cedb's $m.c"; grep -v '^;;' $W/cc-$m.log | tail -5; exit 1; }
done
./c4rlink32 $W/ce_ces1.c4o $W/c4rx.c4o $W/pgwire.c4o $W/cepg.c4o $W/cedb.c4o -l $W/lib/libc4ix.c4s -o $C/cedb.c4r > $W/link.log 2>&1 || { say "cedb linked"; cat $W/link.log; exit 1; }
# the requests, and the store's answers to them here, checked against the oracle, as an MD5
Q=--quick; [ "${CE_ALL:-}" = 1 ] && Q=
node tools/ce/ce-dbtest.mjs --requests $C/req.txt $C/db $Q > /dev/null || { say "ce-dbtest --requests"; exit 1; }
CE_M32=1 bash tools/ce/cedb-host.sh $W/cedb32 > /dev/null || { say "the host's 32-bit cedb"; exit 1; }
$W/cedb32 -1 -D $C/db - < $C/req.txt > $W/ans-ces1.txt || { say "the host's answers"; exit 1; }
node tools/ce/ce-dbtest.mjs --answers $W/ans-ces1.txt $C/db $Q --label 'p6-disk: the reference: ' | head -1
node tools/ce/ce-dbtest.mjs --answers $W/ans-ces1.txt $C/db $Q > /dev/null || { say "the reference answers are not the oracle's"; exit 1; }
cp $W/ans-ces1.txt $C/ces1-ref.txt
say "$(wc -l < $C/req.txt) requests; the store's answers $(wc -c < $C/ces1-ref.txt) bytes, every one the oracle's"
# PostgreSQL's tree, the page, the run
mkdir -p $C/pg && cp -a $PGSQL/bin $PGSQL/share $PGSQL/lib $C/pg/ || { say "PostgreSQL's tree"; exit 1; }
cp -r src/c4ix/ce/www $C/www
# one archive (ustar, which C4IX's tar reads), and the run beside it
tar --format=ustar -cf $OUT/cepg.tar -C $W cepg || { say "the archive"; exit 1; }
cp tools/ce/p6-run.sh $OUT/p6-run.sh
# the disk's tables, as real files of its own (the images' are links): the two files added
for f in c4ix.sizes index.json manifest.json; do rm -f $OUT/$f; done
python3 -I - "$I/disk" "$OUT" <<'EOF'
import json, os, sys
src, out = sys.argv[1], sys.argv[2]
add = [(n, os.path.getsize(os.path.join(out, n))) for n in ('cepg.tar', 'p6-run.sh')]
sizes = open(os.path.join(src, 'c4ix.sizes')).read()
sizes += ''.join(f'{s} {n}\n' for n, s in add)
open(os.path.join(out, 'c4ix.sizes'), 'w').write(sizes)
idx = [e for e in json.load(open(os.path.join(src, 'index.json'))) if e[0] != 'c4ix.sizes']
idx += [[n, s] for n, s in add] + [['c4ix.sizes', os.path.getsize(os.path.join(out, 'c4ix.sizes'))]]
json.dump(idx, open(os.path.join(out, 'index.json'), 'w'))
man = json.load(open(os.path.join(src, 'manifest.json')))
json.dump(man + [n for n, s in add], open(os.path.join(out, 'manifest.json'), 'w'))
print(f'p6-disk: /cepg.tar {add[0][1] >> 20} MB, /p6-run.sh')
EOF
cp $I/c4ix32.c4r $OUT/../p6-c4ix32.c4r
rm -rf $W/cepg
say "done: $OUT (kernel $(dirname $OUT)/p6-c4ix32.c4r)"
