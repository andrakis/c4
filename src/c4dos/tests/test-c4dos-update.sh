#!/bin/bash
# test-c4dos-update: C4DOS's updates (plan-c4dos-net.md N8, n8-design.md).
#   1. the boot (C4DOS itself): the home drive's \SYSTEM, by its VERSION
#      against the running one -- the same: its files stand in for the
#      system drive's (the overlay); newer: A:\NET\UPDATE /BOOT checks it
#      and only a good one is started (/UPDATED), which takes the overlay
#      and never starts another; a bad one, or an older VERSION: the
#      system as it is. UPDATE /BOOT is a stand-in here, exiting 0 or 1;
#      C4DOS under cli.js, at 32 bits.
#   2. UPDATE (C4DOS on c4pc-host and c4pc-host64w, against repositories
#      mkdosrepo.py made and a key of the run's signed, through a QEMU's
#      user network): refused, the system unchanged -- no INDEX.sig,
#      another key's, an INDEX changed after signing, a file not INDEX's, an
#      older version; /CHECK and UPDATE take the good 1.2, its serial kept;
#      the next boot checks it (UPDATE /BOOT) and starts it, with the
#      overlay and the network; a damaged staged file, not started; a lower
#      serial (a replay) and none once one was kept, refused; no
#      accelerators, refused; /UNDO, 1.1 again, the serial kept.
#      C4DOS_UPDATE_BITS="32 64" which; C4DOS_UPDATE_NO_NET=1 leg 1 alone.
# Leg 2 needs openssl, python3, nc and qemu-system-x86_64
# (~/opt/pctools/env.sh on helios).
set -u
cd "$(dirname "$0")/../../.."
T=$(mktemp -d "${TMPDIR:-/tmp}/c4dosupd.XXXXXX")
trap 'rm -rf "$T"' EXIT
fail=0
ok()  { echo "test-c4dos-update: $1 OK"; }
bad() { echo "test-c4dos-update: $1 FAILED"; [ -n "${2:-}" ] && printf '%s\n' "$2" | tail -20 | sed 's/^/  /'; fail=1; }
has() { grep -qF -- "$2" <<<"$1"; }
for f in c4dos32.c4r cpp c4sc-host32 c4rlink32; do
  [ -e $f ] || { echo "test-c4dos-update: $f is missing (make test-c4dos-update builds it)"; exit 1; }
done
ls .libc-bare/libc-*.c4o > /dev/null 2>&1 || { echo "test-c4dos-update: no bare libc (make libc-bare-objs)"; exit 1; }

# a C4DOS 1.2: the same source with another minor version
./cpp -DC4DOS_CLOCK=1 -DC4DOS_VMINOR=2 src/c4dos/c4dos.c > $T/c4dos12.c
./c4sc-host32 -c 400000 compile -O $T/c4dos12.c $T/c4dos12.c4r > $T/c4dos12.log 2>&1 || { echo "test-c4dos-update: the 1.2 image did not build"; tail -3 $T/c4dos12.log; exit 1; }
# UPDATE /BOOT's stand-in: says what it was asked, and exits $1
stub() {
  printf '#include <stdio.h>\nint main(int argc, char **argv) { printf("stand-in UPDATE %%s: %s\\n", argc > 1 ? argv[1] : "-"); return %s; }\n' \
    "$([ $1 = 0 ] && echo good || echo bad)" $1 > $T/stub$1.c
  ./c4sc-host32 -c 400000 compile -O -c -fno-builtin -I src/c4ix/libc/include $T/stub$1.c $T/stub$1.c4o > /dev/null &&
    ./c4rlink32 $T/stub$1.c4o --start-lib .libc-bare/libc-*.c4o -o $T/stub$1.c4r > /dev/null
}
stub 0 && stub 1 || { echo "test-c4dos-update: the stand-in did not build"; exit 1; }

list() { (cd "$1" && { ls -p | grep '/$' || true; ls -p | grep -v '/$' | grep -v '^c4dos.dir$' || true; echo c4dos.dir; } > c4dos.dir); }
# boot NAME STUB [VERSION [STAGED]]: A: with NET\X.TXT "the disk's", B: with
# SYSTEM\VERSION, SYSTEM\NET\X.TXT "the update's" and the staged image
boot() {
  local a=$T/$1/a b=$T/$1/b
  mkdir -p $a/NET $b
  cp c4dos32.c4r $a/
  cp $T/stub$2.c4r $a/NET/UPDATE.C4R
  printf "the disk's X.TXT\r\n" > $a/NET/X.TXT
  printf 'DEVICE=CLOCK.SYS\r\nDEVICE=CONSOLE.SYS FLUSH\r\nDEVICE=DRIVES.SYS HOME=B:\r\n' > $a/config.sys
  printf '@ECHO OFF\r\nECHO autoexec ran\r\n' > $a/autoexec.bat
  if [ -n "${3:-}" ]; then
    mkdir -p $b/SYSTEM/NET
    printf '%s\r\n' "$3" > $b/SYSTEM/VERSION
    printf "the update's X.TXT\r\n" > $b/SYSTEM/NET/X.TXT
    [ -n "${4:-}" ] && cp $4 $b/SYSTEM/C4DOS32.C4R
    list $b/SYSTEM/NET; list $b/SYSTEM; list $b
  fi
  list $a/NET; list $a
  printf 'VER\nTYPE \\NET\\X.TXT\nEXIT\n' | timeout 120 node libjs/cli.js -d $a -w $b $a/c4dos32.c4r 2>&1 | tr -d '\r'
}

echo "  ---   the boot"
out=$(boot plain 0)
has "$out" "C4DOS version 1.1" && has "$out" "the disk's X.TXT" && ! has "$out" "SYSTEM" && ok "no \\SYSTEM on B:: the system as it is" || bad "no \\SYSTEM" "$out"
out=$(boot same 0 1.1)
has "$out" "the system: C4DOS 1.1's updated files from B:\\SYSTEM" && has "$out" "the update's X.TXT" && ! has "$out" "the disk's X.TXT" \
  && ok "VERSION 1.1, this C4DOS's: B:\\SYSTEM's files stand in for A:'s" || bad "the overlay" "$out"
out=$(boot chain 0 1.2 $T/c4dos12.c4r)
if has "$out" "1.2 is staged in B:\\SYSTEM: checking it" && has "$out" "stand-in UPDATE /BOOT: good" && has "$out" "starting C4DOS 1.2 from B:\\SYSTEM\\C4DOS32.C4R" \
   && has "$out" "C4DOS version 1.2"; then ok "VERSION 1.2, checked good: 1.2 started from B:\\SYSTEM"; else bad "the chain" "$out"; fi
has "$out" "the system: C4DOS 1.2's updated files from B:\\SYSTEM" && has "$out" "the update's X.TXT" \
  && ok "... which takes the overlay" || bad "the chained system's overlay" "$out"
[ "$(grep -c 'is staged in' <<<"$out")" = 1 ] && [ "$(grep -c 'autoexec ran' <<<"$out")" = 1 ] \
  && ok "... starts no other (/UPDATED), and runs AUTOEXEC.BAT once" || bad "the chain ran twice, or AUTOEXEC.BAT" "$out"
out=$(boot refused 1 1.2 $T/c4dos12.c4r)
has "$out" "stand-in UPDATE /BOOT: bad" && has "$out" "did not check out, so C4DOS 1.1 starts as it is" && ! has "$out" "C4DOS version 1.2" \
  && has "$out" "the disk's X.TXT" && ok "checked bad: 1.1 as it is, no overlay" || bad "a staged update that fails its check" "$out"
out=$(boot older 0 1.0)
! has "$out" "is staged" && ! has "$out" "updated files" && has "$out" "the disk's X.TXT" && ok "VERSION 1.0, older: left alone" || bad "an older VERSION" "$out"

# ---- 2. UPDATE against repositories of its own (c4pc-host, 32 and 64 bits)
# A key made for the run signs them (mkdosrepo.py); its .PUB is in the
# system drive's \NET\KEYS. python3's http.server serves them, reached
# through a QEMU's user network at 10.4.0.10 (test-c4dos-tls's cable). One
# URL, /r/, serves what the test points it at between boots, as a mirror
# would: a good 1.2, then an older serial (a replay), then none.
if [ -n "${C4DOS_UPDATE_NO_NET:-}" ]; then echo "  ---   UPDATE: skipped (C4DOS_UPDATE_NO_NET)"; else
. src/c4pc/tests/ports.sh
for t in openssl python3 qemu-system-x86_64 nc ss; do
  command -v $t > /dev/null || { echo "test-c4dos-update: no $t (QEMU: . ~/opt/pctools/env.sh)"; exit 1; }
done
pids=
trap 'for p in $pids; do kill $p 2> /dev/null; done; rm -rf "$T"' EXIT
keyline() {   # keyline KEY.pem: "ed25519 KEYID PUB"
  python3 - "$1" << 'PY'
import hashlib, subprocess, sys
der = subprocess.run(['openssl', 'pkey', '-in', sys.argv[1], '-pubout', '-outform', 'DER'], capture_output=True, check=True).stdout
pub = der[-32:]
print(f'ed25519 {hashlib.sha256(pub).hexdigest()[:16]} {pub.hex()}')
PY
}
openssl genpkey -algorithm ed25519 -out $T/key.pem 2> /dev/null && openssl genpkey -algorithm ed25519 -out $T/other.pem 2> /dev/null \
  || { echo "test-c4dos-update: openssl made no Ed25519 key"; exit 1; }
WWW=$T/www; mkdir -p $WWW
hp=
for try in $(seq $PORT_TRIES); do
  hp=$(free_ports tcp 1) || break
  (cd $WWW && exec python3 -m http.server --bind 127.0.0.1 $hp) > $T/http.log 2>&1 &
  p=$!
  has_port tcp $hp $p && break
  kill $p 2> /dev/null; wait $p 2> /dev/null; p=; hp=
done
[ -n "$hp" ] || { echo "test-c4dos-update: python3's http.server did not start"; exit 1; }
pids="$pids $p"
FWD=",guestfwd=tcp:10.4.0.10:80-cmd:nc -N 127.0.0.1 $hp"

# boot NAME HOST DISK HOMEDIR IN [FLAGS...]: one boot on a cable to a QEMU of its own
boot2() {
  local name=$1 host=$2 d=$3 hd=$4 in=$5 udp q st try
  shift 5
  for try in $(seq $PORT_TRIES); do
    udp=$(free_ports udp 2) || { st=1; break; }
    qemu-system-x86_64 -M none -nodefaults -display none \
      -netdev "user,id=u,net=10.4.0.0/24,host=10.4.0.254,dhcpstart=10.4.0.100,restrict=on$FWD" \
      -netdev dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port=$((udp + 1)),remote.type=inet,remote.host=127.0.0.1,remote.port=$udp \
      -netdev hubport,id=h0,hubid=0,netdev=u -netdev hubport,id=h1,hubid=0,netdev=c > $T/qemu-$name.log 2>&1 &
    q=$!
    st=1
    if has_port udp $((udp + 1)) $q; then
      timeout -k 10 600 ./$host -hz 200 "$@" --net udp:$udp:127.0.0.1:$((udp + 1)) --net-id 1 -d $d -w $hd $d/c4dos.c4r < $in > $T/$name.out 2>&1
      st=$?
      kill $q 2> /dev/null; wait $q 2> /dev/null
      break
    fi
    kill $q 2> /dev/null; wait $q 2> /dev/null
  done
  tr -d '\r' < $T/$name.out
  return $st
}
cmds() { printf '%s\n' "$@" EXIT > $T/in.txt; }
point() { rm -f $WWW/r; ln -s $1 $WWW/r; }   # what /r/ serves

for b in ${C4DOS_UPDATE_BITS:-32 64}; do
  if [ $b = 32 ]; then host=c4pc-host img=c4dos32.c4r O=.dosnet CC="./c4sc-host32 -c 400000 compile"
  else host=c4pc-host64w img=c4dos-clock.c4r O=.dosnet64 CC="./c4sc-host compile"; fi
  for f in $host $img $O/NET.SYS $O/update.c4r $O/fetch.c4r; do [ -f $f ] || { echo "test-c4dos-update: $f is missing"; exit 1; }; done
  echo "  ---   UPDATE at $b bits ($host)"
  # the system drive: 1.1, \NET with NET.SYS, UPDATE, FETCH, the key, HELLO.TXT
  D=$T/sys$b H=$T/home$b
  rm -rf $D $H; mkdir -p $D/NET/KEYS $H
  cp $img $D/c4dos.c4r
  cp $O/NET.SYS $O/update.c4r $O/fetch.c4r $D/NET/
  printf "1.1's HELLO.TXT\r\n" > $D/NET/HELLO.TXT
  keyline $T/key.pem > $D/NET/KEYS/TEST.PUB
  printf 'DEVICE=CLOCK.SYS\r\nDEVICE=RAMDISK.SYS SIZE=4194304\r\nDEVICE=CONSOLE.SYS FLUSH\r\nDEVICE=DRIVES.SYS HOME=B:\r\nDEVICE=\\NET\\NET.SYS\r\n' > $D/config.sys
  printf '@ECHO OFF\r\nPATH \\NET\r\n' > $D/autoexec.bat
  list $D/NET/KEYS; list $D/NET; list $D
  # the 1.2 at these bits, and repositories of it
  ./cpp -DC4DOS_CLOCK=1 -DC4DOS_VMINOR=2 src/c4dos/c4dos.c > $T/v12.c
  $CC -O $T/v12.c $T/c4dos12-$b.c4r > /dev/null 2>&1 || { bad "$b bits: the 1.2 image"; continue; }
  N=$T/new$b; rm -rf $N; mkdir -p $N/NET
  cp $D/NET/NET.SYS $D/NET/update.c4r $D/NET/fetch.c4r $N/NET/
  printf "1.2's HELLO.TXT\r\n" > $N/NET/HELLO.TXT
  repo() {    # repo NAME VERSION [mkdosrepo flags...]
    local n=$1 v=$2; shift 2
    python3 tools/mkdosrepo.py --disk $N --image $T/c4dos12-$b.c4r --version $v --bits $b --dirs NET --out $WWW/$n-$b "$@" > /dev/null
  }
  repo good 1.2 --sign $T/key.pem --serial 20261224T120000Z
  repo replay 1.3 --sign $T/key.pem --serial 20261201T000000Z
  repo noserial 1.3 --sign $T/key.pem --serial 20261225T000000Z
  sed -i '1d' $WWW/noserial-$b/INDEX && python3 - $T/key.pem $WWW/noserial-$b << 'PY'
import hashlib, subprocess, sys
key, d = sys.argv[1], sys.argv[2]
der = subprocess.run(['openssl', 'pkey', '-in', key, '-pubout', '-outform', 'DER'], capture_output=True, check=True).stdout
raw = subprocess.run(['openssl', 'pkeyutl', '-sign', '-rawin', '-inkey', key, '-in', d + '/INDEX'], capture_output=True, check=True).stdout
open(d + '/INDEX.sig', 'w').write(f'ed25519 {hashlib.sha256(der[-32:]).hexdigest()[:16]} {raw.hex()}\n')
PY
  repo nosig 1.2 --serial 20261224T120000Z
  repo otherkey 1.2 --sign $T/other.pem --serial 20261224T120000Z
  repo changed 1.2 --sign $T/key.pem --serial 20261224T120000Z
  sed -i 's/^c4dos 1.2/c4dos 1.9/' $WWW/changed-$b/INDEX
  repo badsha 1.2 --sign $T/key.pem --serial 20261224T120000Z
  printf 'not the file INDEX names\r\n' > $WWW/badsha-$b/NET/HELLO.TXT
  repo older 1.0 --sign $T/key.pem --serial 20261226T000000Z
  U=http://10.4.0.10
  sysof() { ls $H/SYSTEM 2> /dev/null | grep -v -i '^serials$\|^c4dos.dir$' | tr '\n' ' '; }
  hf() { find $H -ipath "$H/$1" 2> /dev/null | head -1; }    # the home drive's file, whatever DOS's case

  # boot 1, 1.1: the refusals, then the good one installed
  cmds "ECHO @@ nosig" "UPDATE /SOURCE $U/nosig-$b/" "UPDATE" "ECHO @@ otherkey" "UPDATE /SOURCE $U/otherkey-$b/" "UPDATE" \
       "ECHO @@ changed" "UPDATE /SOURCE $U/changed-$b/" "UPDATE" "ECHO @@ badsha" "UPDATE /SOURCE $U/badsha-$b/" "UPDATE" \
       "ECHO @@ older" "UPDATE /SOURCE $U/older-$b/" "UPDATE" "ECHO @@ check" "UPDATE /SOURCE $U/r/" "UPDATE /CHECK" \
       "ECHO @@ install" "UPDATE" "ECHO @@ end"
  point good-$b
  out=$(boot2 u$b-1 $host $D $H $T/in.txt)
  p=$(awk '/@@ nosig/,/@@ otherkey/' <<<"$out"); has "$p" "has no INDEX.sig: an unsigned repository is refused" && ok "$b bits: no INDEX.sig: refused" || bad "$b bits: no INDEX.sig" "$p"
  p=$(awk '/@@ otherkey/,/@@ changed/' <<<"$out"); has "$p" "is signed by a key UPDATE has not" && ok "$b bits: another key's: refused" || bad "$b bits: another key" "$p"
  p=$(awk '/@@ changed/,/@@ badsha/' <<<"$out"); has "$p" "INDEX's signature is wrong" && ok "$b bits: INDEX changed after signing: refused" || bad "$b bits: a changed INDEX" "$p"
  p=$(awk '/@@ badsha/,/@@ older/' <<<"$out"); has "$p" "its SHA-256 is not INDEX's: refused, the system left as it was" && ok "$b bits: a file not INDEX's: refused" || bad "$b bits: a bad SHA-256" "$p"
  p=$(awk '/@@ older/,/@@ check/' <<<"$out"); has "$p" "nothing newer, nothing changed" && ok "$b bits: an older version: refused" || bad "$b bits: an older version" "$p"
  p=$(awk '/@@ check/,/@@ install/' <<<"$out"); has "$p" "has C4DOS 1.2 (serial 20261224T120000Z); this is 1.1" && has "$p" "NET/HELLO.TXT" \
    && ok "$b bits: /CHECK: 1.2, and what differs" || bad "$b bits: /CHECK" "$p"
  p=$(awk '/@@ install/,/@@ end/' <<<"$out"); has "$p" "C4DOS 1.2 is in B:\\SYSTEM" && [ -n "$(hf SYSTEM/VERSION)" ] \
    && ok "$b bits: UPDATE: 1.2 in B:\\SYSTEM ($(grep -o '([0-9]* s)' <<<"$p"))" || bad "$b bits: UPDATE" "$p"
  grep -q "20261224T120000Z $U/r/" "$(hf SYSTEM/SERIALS)" 2> /dev/null && ok "$b bits: ... its serial kept" || bad "$b bits: the serial kept" "$(cat "$(hf SYSTEM/SERIALS)" 2> /dev/null)"

  # boot 2: 1.2, checked and started; the overlay; the network on it
  cmds "VER" "TYPE \\NET\\HELLO.TXT" "FETCH $U/r/INDEX.sig" "ECHO @@ end"
  out=$(boot2 u$b-2 $host $D $H $T/in.txt)
  has "$out" "UPDATE: C4DOS 1.2, " && has "$out" "starting C4DOS 1.2 from B:\\SYSTEM" && has "$out" "C4DOS version 1.2" \
    && ok "$b bits: the next boot: UPDATE /BOOT checks it, 1.2 starts" || bad "$b bits: the boot into 1.2" "$out"
  has "$out" "1.2's HELLO.TXT" && has "$out" "ed25519 " && ok "$b bits: ... B:\\SYSTEM's files in A:'s place, NET.SYS working" || bad "$b bits: 1.2's overlay and network" "$out"
  # a staged file damaged: not started
  hel=$(hf SYSTEM/NET/HELLO.TXT); cp "$hel" $T/hello.keep; printf 'damaged\r\n' > "$hel"
  cmds "VER" "ECHO @@ end"
  out=$(boot2 u$b-3 $host $D $H $T/in.txt)
  has "$out" "not INDEX's (damaged, or changed since UPDATE checked it)" && has "$out" "did not check out, so C4DOS 1.1 starts as it is" && ! has "$out" "C4DOS version 1.2" \
    && ok "$b bits: a staged file damaged: 1.2 not started" || bad "$b bits: a damaged staged file" "$out"
  cp $T/hello.keep "$hel"
  # replays: /r/ now an older serial (1.3), then none
  point replay-$b
  cmds "UPDATE" "ECHO @@ end"
  out=$(boot2 u$b-4 $host $D $H $T/in.txt)
  has "$out" "its INDEX is older than one seen before (20261201T000000Z < 20261224T120000Z): a replay, or a mirror behind" && has "$out" "C4DOS version 1.2" \
    && ok "$b bits: a lower serial: refused (a replay)" || bad "$b bits: a replay" "$out"
  point noserial-$b
  out=$(boot2 u$b-5 $host $D $H $T/in.txt)
  has "$out" "its INDEX has no serial, but one from 20261224T120000Z was seen before" && ok "$b bits: no serial, once one was kept: refused" || bad "$b bits: no serial" "$out"
  # no accelerators: refused, never unchecked
  point good-$b
  cmds "UPDATE /CHECK" "ECHO @@ end"
  out=$(boot2 u$b-6 $host $D $H $T/in.txt --no-osaccel)
  has "$out" "no crypto accelerators" && ! has "$out" "C4DOS version 1.2" && ok "$b bits: no accelerators: refused, and 1.2 not started unchecked" || bad "$b bits: no accelerators" "$out"
  # /UNDO: 1.1 again, the serial kept
  cmds "UPDATE /UNDO" "ECHO @@ end"
  boot2 u$b-7 $host $D $H $T/in.txt > /dev/null
  cmds "VER" "TYPE \\NET\\HELLO.TXT" "ECHO @@ end"
  out=$(boot2 u$b-8 $host $D $H $T/in.txt)
  has "$out" "C4DOS version 1.1" && has "$out" "1.1's HELLO.TXT" && ! has "$out" "1.2" && [ -z "$(sysof | grep -iv '^net $')" ] && grep -q 20261224T120000Z "$(hf SYSTEM/SERIALS)" \
    && ok "$b bits: /UNDO: 1.1 again, the serial kept" || bad "$b bits: /UNDO" "$out
$(sysof)"
done
fi

[ $fail = 0 ] && echo "test-c4dos-update: all passed" || { echo "test-c4dos-update: FAILED"; exit 1; }
