#!/bin/bash
# test-c4ix-persistro.sh -- persist where drive 1 is c4pc's empty, read-only
# store place (no store on the machine: a PC, Hyper-V, QEMU booting the ISO).
# On Cyron's Hyper-V (2026-12-25) the desktop boot's persist -d 60 said
# "persist: cannot write 1:c4ix-persist.tar" every minute. Now:
#   - persist -d says once that drive 1 is read-only, and ends
#   - persist save says the same (no "cannot write"), and fails
#   - sync stays quiet
# c4pc-host with this tree's images and no store: drive 1 read-only, as the
# boot log says. A drive 1 that can be written (libjs's page, c4pc with a
# store) is test-persist's, and unchanged.
set -u
cd "$(dirname "$0")/../../.."
IMAGES=${PERSISTRO_IMAGES:-src/c4bb/images}
W=.c4pc/persistro
rm -rf $W && mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
cat > $W/in.txt << 'EOF'
echo == daemon
persist -d 1
echo == daemon-ended
echo == save
persist save
echo == save-ended
echo == sync
sync
echo == sync-ended
EOF
# drive 1 an empty, read-only folder (-d): c4pc's place for a store where it has none
mkdir -p $W/empty $W/store
timeout 300 ./c4pc-host --mmu -m 64 -d $IMAGES/disk -d $W/empty $IMAGES/c4ix32.c4r < $W/in.txt > $W/out.txt 2>&1
# ... and a writable one (-w, a store): the read-only line never said
timeout 300 ./c4pc-host --mmu -m 64 -d $IMAGES/disk -w $W/store $IMAGES/c4ix32.c4r < $W/in.txt > $W/outw.txt 2>&1
tr -d '\r' < $W/out.txt > $W/out.lf
L=$W/out.lf
grep -aq "^drive 1: read-only" $L && ok "drive 1 read-only, as the boot says (no store)" || bad "drive 1 not read-only here ($(grep -a '^drive 1' $L))"
d=$(sed -n '/^== daemon$/,/^== daemon-ended$/p' $L)
n=$(echo "$d" | grep -c "persist: drive 1 is read-only (no store on this machine): changes are not kept this boot")
[ "$n" = 1 ] && ok "persist -d: drive 1 read-only, said once" || bad "persist -d: the read-only line $n times ($(echo "$d" | grep -a persist: | head -2 | tr '\n' '|'))"
echo "$d" | grep -q "^== daemon-ended" && ok "... and it ended (not every minute, for ever)" || bad "persist -d never ended"
s=$(sed -n '/^== save$/,/^== save-ended$/p' $L)
echo "$s" | grep -q "persist: drive 1 is read-only (no store on this machine): changes are not kept$" && ok "persist save: drive 1 read-only, said" || bad "persist save said: $(echo "$s" | grep -a persist: | head -2 | tr '\n' '|')"
grep -aq "persist: cannot write" $L && bad "a 'cannot write' still said: $(grep -a 'persist: cannot write' $L | head -1)" || ok "no 'cannot write' (nothing was tried)"
y=$(sed -n '/^== sync$/,/^== sync-ended$/p' $L)
echo "$y" | grep -q "persist:" && bad "sync said: $(echo "$y" | grep persist: | head -1)" || ok "sync: quiet"
tr -d '\r' < $W/outw.txt > $W/outw.lf
grep -aq "^drive 1: writable" $W/outw.lf && ok "a store (-w): drive 1 writable" || bad "-w: drive 1 not writable ($(grep -a '^drive 1' $W/outw.lf))"
grep -aq "drive 1 is read-only" $W/outw.lf && bad "a store (-w): the read-only line said" || ok "... the read-only line not said there"
[ $fail = 0 ] && echo "test-c4ix-persistro: passed" || echo "test-c4ix-persistro: FAILED"
exit $fail
