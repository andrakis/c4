#!/bin/bash
# test-pi.sh [USER@PI] -- C4IX on a Raspberry Pi (docs/c4ix-pi.md)
#
# Here, always (what the gate can check with no Pi):
#   - c4pc-host-pi is an ARMv6 program, and the bundle holds what c4ix-pi needs;
#   - c4pc-host --net lan: on an interface that is not there says so and
#     ends, and a malformed address is refused;
#   - root.img with an /etc/rc boots: the script runs, the console's shell
#     comes up beside it, and the script's shell, ended, is no zombie;
#   - c4ix-pi before a start (with debugfs): a kernel pkg put in C4IX's
#     /boot taken; /etc/rc's two lines of the RAM /var (mkdir /var/lib,
#     the /var/lib/pkg link) taken out, the rest kept;
#   - sshd on, then on again: the second server listens on port 22 too;
#   - the console's shell edits its line where the host's terminal is one
#     (c4pc-host -i on a pty, con-edit.py): arrows, Up, Ctrl-C, Tab.
# With USER@PI (make test-pi PI=USER@PI), reached by ssh with
# a key, where ~/c4ix has been set up (c4ix-pi init, with this machine's key
# in its authorized_keys):
#   - the bundle goes there (c4ix-pi update: root.img kept), and C4IX starts;
#   - its address, from c4ix-pi status, answers ping;
#   - ssh root@ADDRESS: a command and its status back, the time a login takes;
#   - a C program sent over ssh, compiled there with cc and run: its output
#     and its exit status;
#   - scp a 200 KB file there and back: the same bytes (crc32 there too);
#   - c4ix-pi stop and start: the host key is the same afterwards.
# It leaves C4IX running, as it found it or not.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
PI=${1:-}
W=$ROOT/.c4pc/pi/test
rm -rf "$W"; mkdir -p "$W"
pass=0 fail=0
ok() { echo "  ok: $*"; pass=$((pass + 1)); }
bad() { echo "  FAIL: $*"; fail=$((fail + 1)); }
cd "$ROOT"

echo "test-pi: here"
file c4pc-host-pi | grep -q 'ARM, EABI5' && ok "c4pc-host-pi is an ARM program" || bad "c4pc-host-pi: $(file c4pc-host-pi)"
if command -v readelf > /dev/null; then
  readelf -A c4pc-host-pi | grep -q 'Tag_CPU_arch: v6' && ok "for ARMv6 (the Pi 1 and Zero)" || bad "not ARMv6: $(readelf -A c4pc-host-pi | grep CPU_arch)"
fi
tar -tzf .c4pc/c4ix-pi.tgz > "$W/list" 2>/dev/null
miss=
for f in c4pc-host-pi c4ix32.c4r root.img c4ix-pi c4ix.service README.txt; do grep -qx "c4ix/$f" "$W/list" || miss="$miss $f"; done
[ -z "$miss" ] && ok "the bundle holds c4ix/: c4pc-host-pi c4ix32.c4r root.img c4ix-pi c4ix.service README.txt" || bad "the bundle lacks:$miss"
./c4pc-host --net lan:c4nosuch0 .c4pc/kernel/c4ix32.c4r < /dev/null > "$W/nosuch.out" 2>&1
st=$?
[ $st != 0 ] && grep -q 'no interface c4nosuch0' "$W/nosuch.out" && ok "--net lan:c4nosuch0: 'no interface', status $st" || bad "--net lan:c4nosuch0: status $st, $(head -c 300 "$W/nosuch.out")"
./c4pc-host --net lan:lo=10.1.2 .c4pc/kernel/c4ix32.c4r < /dev/null > "$W/badaddr.out" 2>&1
st=$?
[ $st != 0 ] && grep -q 'not lan:IFACE=A.B.C.D/N' "$W/badaddr.out" && ok "--net lan:lo=10.1.2 refused, status $st" || bad "--net lan:lo=10.1.2: status $st, $(head -c 300 "$W/badaddr.out")"

# a kernel pkg put in C4IX's /boot (kernel-32) is the one started next, once;
# the one before it is kept, and c4ix-pi old goes back to it
if command -v debugfs > /dev/null || [ -x /sbin/debugfs ]; then
  K=$W/k; mkdir -p "$K"; cp src/c4pc/pi/c4ix-pi "$K/"; cp .c4pc/kernel/c4ix32.c4r "$K/c4ix32.c4r"; cp --sparse=always .c4pc/pi/root.img "$K/root.img"
  python3 -I -c 'import sys; b = open(sys.argv[1], "rb").read(); assert b.count(b"release 1\n") == 1; open(sys.argv[2], "wb").write(b.replace(b"release 1\n", b"release 2\n"))' "$K/c4ix32.c4r" "$K/two"
  dbg() { PATH=$PATH:/sbin debugfs -w -f /dev/stdin "$K/root.img?offset=1048576" >> "$K/dbg" 2>&1; }
  dbg <<< "rm /usr/lib/pkg/records/kernel-32.files
rm /boot/c4ix32.c4r
write $K/two /boot/c4ix32.c4r"
  bash "$K/c4ix-pi" kernel; cmp -s .c4pc/kernel/c4ix32.c4r "$K/c4ix32.c4r" && ok "a kernel in C4IX's /boot that no package put there is left alone" || bad "a kernel of no package was taken"
  echo "/boot/c4ix32.c4r 1 2" > "$K/rec"
  dbg <<< "mkdir /usr/lib/pkg
mkdir /usr/lib/pkg/records
write $K/rec /usr/lib/pkg/records/kernel-32.files"
  bash "$K/c4ix-pi" kernel; cmp -s "$K/two" "$K/c4ix32.c4r" && cmp -s .c4pc/kernel/c4ix32.c4r "$K/c4ix32.c4r.old" && ok "a new kernel in C4IX's /boot is taken, the one before kept" || bad "the kernel in /boot was not taken: $(ls -l "$K" | tr '\n' ';')"
  echo 'cat /proc/version' | ./c4pc-host -m 64 --mmu --disk "$K/root.img" "$K/c4ix32.c4r" --root hd0p1 2>&1 | tr -d '\r' | grep -qx 'release 2' && ok "and it runs" || bad "it does not run"
  bash "$K/c4ix-pi" old > /dev/null; bash "$K/c4ix-pi" kernel; cmp -s .c4pc/kernel/c4ix32.c4r "$K/c4ix32.c4r" && ok "c4ix-pi old: the one before again, and it stays" || bad "c4ix-pi old did not keep the old kernel"
  # /etc/rc's lines of the RAM /var (the Pi's, until c4pc 0569da40): gone
  # before the next start, the rest of the script, its mode and owner kept,
  # and C4IX reads it; a second start writes nothing
  printf '%s\n' 'echo rc-one' 'mkdir /var/lib' 'ln -s /etc/pkg/records /var/lib/pkg' 'echo rc-two' > "$K/rc"
  dbg <<< "rm /etc/rc
write $K/rc /etc/rc
sif /etc/rc mode 0100750
sif /etc/rc uid 0
sif /etc/rc gid 0"
  bash "$K/c4ix-pi" kernel
  dfs() { PATH=$PATH:/sbin debugfs -R "$1" "$K/root.img?offset=1048576" 2> /dev/null; }
  [ "$(dfs 'cat /etc/rc')" = "$(printf 'echo rc-one\necho rc-two')" ] && dfs 'stat /etc/rc' | grep -q 'Mode: *0750' && dfs 'stat /etc/rc' | grep -q '^User: *0 *Group: *0' \
    && ok "/etc/rc's old /var/lib/pkg lines taken out before the start, the rest, its mode and owner kept" || bad "/etc/rc after c4ix-pi: '$(dfs 'cat /etc/rc' | tr '\n' '|')', $(dfs 'stat /etc/rc' | grep -o 'Mode: *[0-7]*')"
  bash "$K/c4ix-pi" kernel
  [ "$(grep -c '/etc/rc: its old /var/lib/pkg lines taken out' "$K/c4ix.log")" = 1 ] && ok "once gone, nothing is written again" || bad "c4ix.log: $(grep -c '/etc/rc:' "$K/c4ix.log") /etc/rc lines"
  echo 'cat /etc/rc' | ./c4pc-host -m 64 --mmu --disk "$K/root.img" "$K/c4ix32.c4r" --root hd0p1 2>&1 | tr -d '\r' | grep -qx 'echo rc-two' && ok "C4IX reads the /etc/rc written" || bad "C4IX does not read /etc/rc"
  rm -rf "$K"
fi

# a --root boot runs /etc/rc beside the console's shell (init.c), and both
# load while the disk's reads let the other run (loader.c, loader_uva)
cp --sparse=always .c4pc/pi/root.img "$W/rc.img"
printf "echo 'echo rc-ran > /tmp/rcx' > /etc/rc\nshutdown\n" | ./c4pc-host -m 64 --mmu --disk "$W/rc.img" .c4pc/kernel/c4ix32.c4r --root hd0p1 > "$W/rc1.out" 2>&1
printf 'cat /tmp/rcx\necho shell-up\nps\nshutdown\n' | ./c4pc-host -m 64 --mmu --disk "$W/rc.img" .c4pc/kernel/c4ix32.c4r --root hd0p1 > "$W/rc2.out" 2>&1
tr -d '\r' < "$W/rc2.out" > "$W/rc2.txt"
grep -qx rc-ran "$W/rc2.txt" && grep -qx shell-up "$W/rc2.txt" && ! grep -q 'page fault' "$W/rc2.txt" &&
  ok "root.img booted with an /etc/rc: it ran, and the console's shell is up beside it" ||
  bad "root.img with an /etc/rc: $(grep -m2 'page fault\|cannot' "$W/rc2.txt")"
# and nobody's zombie once it has ended (init.c gives it to the reaper)
grep -q ' zombie ' "$W/rc2.txt" && bad "/etc/rc's shell left a zombie: $(grep ' zombie ' "$W/rc2.txt")" ||
  ok "/etc/rc's shell, ended, is no zombie of init's"
# sshd on twice: the second stops the first server and starts another,
# which finds port 22 free (sshd.c waits for the first's zombie to go)
k=$(head -1 ~/.ssh/id_ed25519.pub 2>/dev/null)
[ -n "$k" ] || k='ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIBT0Qn5c0fZ1E5tJr1G3y2gm4pTq6bJ8qkW1z9v7v8Xx test'
printf "mkdir /root/.ssh\necho '%s' > /root/.ssh/authorized_keys\nsshd on -s\nsshd on -s\nnetstat\nshutdown\n" "$k" |
  ./c4pc-host -m 64 --mmu --disk "$W/rc.img" .c4pc/kernel/c4ix32.c4r --root hd0p1 > "$W/sshd.out" 2>&1
tr -d '\r' < "$W/sshd.out" > "$W/sshd.txt"
[ "$(grep -c '^sshd: on: listening on port 22' "$W/sshd.txt")" = 2 ] && grep -q '^tcp .*:22 .*LISTEN' "$W/sshd.txt" &&
  ok "sshd on, then again: the second server listens on port 22 too" ||
  bad "sshd on twice: $(grep -m2 'did not start\|Address already' "$W/sshd.txt")"
rm -f "$W/rc.img"
# the console's line editor, typed at as the Pi's terminal is (c4pc-host -i
# on a pty): sh asks for the raw keys (ESC _ T e) while it reads a line
cp --sparse=always .c4pc/pi/root.img "$W/ed.img"
python3 "$HERE/con-edit.py" ./c4pc-host -i -hz 200 -m 64 --mmu --disk "$W/ed.img" .c4pc/kernel/c4ix32.c4r --root hd0p1 < /dev/null > "$W/ed.out" 2>&1
while IFS= read -r l; do
  case "$l" in "ok "*) ok "console: ${l#ok }";; "FAIL "*) bad "console: ${l#FAIL }";; esac
done < "$W/ed.out"
grep -q '^ok ' "$W/ed.out" || bad "console: con-edit.py said nothing: $(tail -c 300 "$W/ed.out")"
rm -f "$W/ed.img"

if [ -n "$PI" ]; then
  echo "test-pi: on $PI"
  R() { ssh -o BatchMode=yes -o ConnectTimeout=10 "$PI" "$@" 2> /dev/null; }
  was=0; R '~/c4ix/c4ix-pi status' | grep -q '^running' && was=1
  scp -q .c4pc/c4ix-pi.tgz "$PI:c4ix-pi.tgz" && R '[ -f ~/c4ix/root.img ] && [ -f ~/c4ix/authorized_keys ]' &&
    ok "the bundle copied to $PI ($(du -h .c4pc/c4ix-pi.tgz | cut -f1)), ~/c4ix set up" || { bad "no bundle copied, or ~/c4ix not set up (c4ix-pi init)"; echo "test-pi: $pass passed, $fail failed"; exit 1; }
  R '~/c4ix/c4ix-pi update ~/c4ix-pi.tgz; ~/c4ix/c4ix-pi start' > "$W/start.out"
  ip=
  for k in $(seq 90); do
    ip=$(R '~/c4ix/c4ix-pi status' | sed -n 's/^address \([0-9.]*\).*/\1/p')
    [ -n "$ip" ] && ping -c 1 -W 1 "$ip" > /dev/null 2>&1 && break
    ip=; sleep 1
  done
  [ -n "$ip" ] && ok "C4IX is on the LAN at $ip (ping)" || { bad "no address answers ping: $(tail -3 "$W/start.out")"; echo "test-pi: $pass passed, $fail failed"; exit 1; }
  SO=(-o BatchMode=yes -o ConnectTimeout=20 -o StrictHostKeyChecking=accept-new -o UserKnownHostsFile="$W/known_hosts")
  # sshd: until its port answers (it starts when the boot script runs)
  for k in $(seq 60); do ssh "${SO[@]}" root@"$ip" true < /dev/null > /dev/null 2>&1 && break; sleep 2; done
  t0=$(date +%s.%N)
  ssh "${SO[@]}" root@"$ip" 'echo hi from $(hostname); exit 3' < /dev/null > "$W/a.out" 2> "$W/a.err"
  st=$? t=$(echo "$(date +%s.%N) - $t0" | bc)
  [ $st = 3 ] && grep -q '^hi from ' "$W/a.out" && ok "ssh root@$ip 'echo ...; exit 3': $(tr -d '\r' < "$W/a.out"), status 3, in ${t%???????} s" ||
    bad "ssh root@$ip: status $st, $(head -c 200 "$W/a.out") $(head -c 300 "$W/a.err")"
  printf '#include <stdio.h>\nint main(int argc, char **argv) {\n  int k, s = 0;\n  for (k = 1; k <= 100; k++) s += k * k;\n  printf("sum of squares %%d\\n", s);\n  return 7;\n}\n' > "$W/sq.c"
  ssh "${SO[@]}" root@"$ip" 'cat > /tmp/sq.c' < "$W/sq.c" 2> "$W/c.err"
  t0=$(date +%s.%N)
  ssh "${SO[@]}" root@"$ip" 'cc -o /tmp/sq.c4r /tmp/sq.c && /tmp/sq.c4r' < /dev/null > "$W/c.out" 2>> "$W/c.err"
  st=$? t=$(echo "$(date +%s.%N) - $t0" | bc)
  [ $st = 7 ] && grep -q 'sum of squares 338350' "$W/c.out" && ok "a C program sent over ssh, cc'd there and run: 'sum of squares 338350', status 7, in ${t%???????} s" ||
    bad "cc and run: status $st, $(head -c 200 "$W/c.out") $(head -c 300 "$W/c.err")"
  head -c 200000 /dev/urandom > "$W/blob"
  want=$(python3 -c 'import sys, zlib; print("%08x" % (zlib.crc32(open(sys.argv[1], "rb").read()) & 0xffffffff))' "$W/blob")
  t0=$(date +%s.%N)
  scp "${SO[@]}" -O "$W/blob" root@"$ip":/tmp/blob > "$W/scp.err" 2>&1 && scp "${SO[@]}" -O root@"$ip":/tmp/blob "$W/blob.back" >> "$W/scp.err" 2>&1
  st=$? t=$(echo "$(date +%s.%N) - $t0" | bc)
  there=$(ssh "${SO[@]}" root@"$ip" 'crc32 /tmp/blob' < /dev/null 2> /dev/null | tr -d '\r' | grep -io '[0-9a-f]\{8\}' | head -1 | tr A-F a-f)
  cmp -s "$W/blob" "$W/blob.back" && [ "$there" = "$want" ] && ok "scp 200 KB there and back: the same bytes, crc32 $want there too, in ${t%???????} s" ||
    bad "scp: status $st, crc32 there '$there' (want $want), $(head -c 300 "$W/scp.err")"
  ssh-keyscan -t ed25519 "$ip" 2> /dev/null | awk '{ print $3 }' > "$W/key1"
  R '~/c4ix/c4ix-pi stop; ~/c4ix/c4ix-pi start' > "$W/restart.out"
  for k in $(seq 90); do ssh "${SO[@]}" root@"$ip" true < /dev/null > /dev/null 2>&1 && break; sleep 2; done
  ssh-keyscan -t ed25519 "$ip" 2> /dev/null | awk '{ print $3 }' > "$W/key2"
  [ -s "$W/key1" ] && cmp -s "$W/key1" "$W/key2" && ok "c4ix-pi stop and start: back, with the same host key" ||
    bad "after stop and start: host key '$(cut -c1-20 "$W/key1")' then '$(cut -c1-20 "$W/key2")'; $(tail -2 "$W/restart.out")"
  [ $was = 0 ] && R '~/c4ix/c4ix-pi stop' > /dev/null
fi
echo "test-pi: $pass passed, $fail failed"
[ $fail = 0 ]
