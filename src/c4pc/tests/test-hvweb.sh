#!/bin/bash
# test-hvweb.sh -- hvweb's server and login (plan-hvweb W1, docs/c4pc-hvweb.md,
# src/c4ix/user/hvweb.c), with test-hvweb.py driving it over HTTP:
#   test-hvweb.sh host   hvweb built for Linux (make test-hvweb-host:
#                        .c4pc/hvweb-host), its files under .c4pc/hvweb-host-root;
#                        behind a proxy too (test-hvweb-proxy.py: proxy-only); the
#                        view's Scale menu, mouse and reconnects under node
#                        (test-hvweb-scale.js, a DOM stand-in: no browser)
#   test-hvweb.sh view   (make test-hvweb-view) the view (W3) in QEMU: test-hvweb-view.py
#                        at a text guest b (its pixels, then its cells: W8) and VM 0's
#                        display, then view.js under node (test-hvweb-view.js) on its
#                        frames: the unpacker, and the text view's rows in a DOM of
#                        its own
#   test-hvweb.sh admin  (make test-hvweb-admin) the admin API (W5) in QEMU:
#                        test-hvweb-admin.py, with /vm on hd0
#   test-hvweb.sh measure  (make test-hvweb-measure) what the view costs (W4):
#                        VM 0 at its desktop, Machines showing a text guest a;
#                        test-hvweb-measure.py's "measure:" lines
#   test-hvweb.sh        (make test-hvweb-auth) c4pc.elf --hv in QEMU with KVM:
#                        VM 0 types hvweb on, which makes its own vm forward tcp
#                        8080 0:8080; QEMU forwards a host port to the PC's 8080.
# Both: test-hvweb.py's checks (the cookie, the login page, wrong passwords
# and the growing waits, the session, another site's Origin, logout, a new
# password ending every session, hvweb allow), then hvweb's log: the web half
# is nobody and was refused the window, each failure and refusal is there,
# and the password is nowhere but hvweb status's lines.
# Needs python3; the QEMU run c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and
# .c4pc/disk.tar (make c4pc.iso) and QEMU with KVM.
#   PORT=N   the host's port (default 19000 + PID % 2000)
set -u
cd "$(dirname "$0")/../../.."
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
P=${PORT:-$((19000 + $$ % 2000))}

# the log's lines that must be there (FILE)
logchecks () {
  grep -qaE "the web half: task [0-9]+, user 65534, the window refused" $1 && ok "the web half is nobody (65534), and the window was refused it" || bad "no line of the web half's, nobody's, in the log"
  grep -qaE "login failed from [0-9.]+ \(1;" $1 && ok "a failed login logged, with its address" || bad "no failed login in the log"
  grep -qa "a POST from another site's page refused" $1 && ok "another site's POST logged" || bad "no refused POST in the log"
  grep -qaE "refused [0-9.]+ \(not in allow\)" $1 && ok "an address not allowed logged" || bad "no refused address in the log"
  grep -qaE "login from [0-9.]+ \(the check [0-9]+ ms\)" $1 && ok "a login logged ($(grep -aoE 'the check [0-9]+ ms' $1 | sort -t' ' -k3 -n | tail -1), the longest password check)" || bad "no login in the log"
}

if [ "${1:-}" = host ]; then
  B=$PWD/.c4pc/hvweb-host; R=$PWD/.c4pc/hvweb-host-root
  [ -x $B ] || { echo "test-hvweb: $B is not built (make test-hvweb-host)"; exit 1; }
  rm -rf $R; mkdir -p $R/tmp
  echo "test-hvweb: hvweb built for Linux, on port $P, its files under $R"
  # a head's limit 3 s here, not 10 (test-hvweb.py's slow heads)
  export HVWEB_HEAD_MS=3000
  # the boot line's start (c4si's "hvweb -d"), no password yet: one made
  mkdir -p $R/etc; echo "port $P" > $R/etc/hvweb.conf
  # the pid file (review 1): another task's number in it, or in /tmp, is not
  # hvweb's; a link where its .new goes is not followed
  sleep 300 & sl=$!
  echo 1 > $R/tmp/hvweb.pid
  mkdir -p $R/etc/hvweb; echo "$sl $P" > $R/etc/hvweb/hvweb.pid
  echo keep > $R/victim; ln -s $R/victim $R/etc/hvweb/hvweb.pid.new
  HVWEB_ROOT=$R HVWEB_BIN=$B $B -d > $R/d.out 2>&1; sleep 1
  HVWEB_ROOT=$R HVWEB_BIN=$B $B status > $R/st.out 2>&1
  grep -qE "^hvweb: password [A-HJ-NP-Z2-9]{8}$" $R/st.out && grep -q "^hvweb: running" $R/st.out && ok "hvweb -d with no password yet (c4si's boot line): running, a password made" || bad "hvweb -d's first start: $(cat $R/st.out | tr '\n' ' ')"
  grep -q "already running" $R/d.out && bad "hvweb -d took task $sl (not hvweb's) for itself" || ok "another task's number in the pid file: not taken for hvweb's"
  [ "$(cat $R/victim)" = keep ] && ok "a link at hvweb.pid.new: not followed" || bad "a link at hvweb.pid.new was written through"
  [ "$(stat -c %a $R/etc/hvweb/hvweb.pid)" = 600 ] && [ "$(stat -c %a $R/etc/hvweb)" = 700 ] && ok "the pid file is in root's /etc/hvweb (0700), 0600" || bad "the pid file's mode: $(stat -c %a $R/etc/hvweb/hvweb.pid) in $(stat -c %a $R/etc/hvweb)"
  HVWEB_ROOT=$R HVWEB_BIN=$B $B off > /dev/null 2>&1
  kill -0 $sl 2> /dev/null && ok "hvweb off: the task that was not hvweb's still runs" || bad "hvweb off killed task $sl, not hvweb's"
  kill $sl 2> /dev/null
  # (to a file: the server started holds its standard output, and a pipe would wait for it)
  HVWEB_ROOT=$R HVWEB_BIN=$B $B on -p $P > $R/on.out 2>&1; sed 's/^/  | /' $R/on.out
  python3 src/c4pc/tests/test-hvweb.py host $B $R $P || fail=1
  echo "test-hvweb: the view's page and WebSocket (no hypervisor here: no screens)"
  python3 src/c4pc/tests/test-hvweb-view.py host $B $R $P $R/frames || fail=1
  echo "test-hvweb: the admin API's refusals (no vm here)"
  python3 src/c4pc/tests/test-hvweb-admin.py host $B $R $P || fail=1
  echo "test-hvweb: behind a proxy (the conf's proxy, proxy-only and allow)"
  python3 src/c4pc/tests/test-hvweb-proxy.py $B $R $P || fail=1
  echo "test-hvweb: the view's scale, its mouse through it, and connecting again (node, no browser)"
  command -v node > /dev/null || { [ -f ~/.nvm/nvm.sh ] && . ~/.nvm/nvm.sh > /dev/null; }
  if command -v node > /dev/null; then node src/c4pc/tests/test-hvweb-scale.js || fail=1; else bad "no node for test-hvweb-scale.js"; fi
  echo "test-hvweb: New disk image (admin.js, node, no browser)"
  if command -v node > /dev/null; then node src/c4pc/tests/test-hvweb-newdisk.js || fail=1; else bad "no node for test-hvweb-newdisk.js"; fi
  echo "test-hvweb: the home page as Machines: the list and the chosen one's screen, switched by a click (node, no browser)"
  if command -v node > /dev/null; then node src/c4pc/tests/test-hvweb-split.js || fail=1; else bad "no node for test-hvweb-split.js"; fi
  HVWEB_ROOT=$R HVWEB_BIN=$B $B on -p $P > $R/on.out 2>&1
  # the password from standard input, never argv (review 7)
  HVWEB_ROOT=$R HVWEB_BIN=$B $B password WORDWORD > $R/pa.out 2>&1 && bad "hvweb password WORD (argv) taken" || ok "hvweb password WORD (argv, which ps shows): refused"
  echo SHORT7x | HVWEB_ROOT=$R HVWEB_BIN=$B $B password - > $R/pa.out 2>&1 && bad "a password of 7 taken" || ok "a password of 7 characters: refused"
  echo HVWEBTEST29 | HVWEB_ROOT=$R HVWEB_BIN=$B $B password - > $R/pa.out 2>&1
  HVWEB_ROOT=$R HVWEB_BIN=$B $B status > $R/st.out 2>&1
  grep -qx "hvweb: password HVWEBTEST29" $R/st.out && ok "echo WORD | hvweb password -: the new password" || bad "hvweb password -: $(tr '\n' ' ' < $R/pa.out)"
  HVWEB_ROOT=$R HVWEB_BIN=$B $B off > $R/off.out 2>&1; sed 's/^/  | /' $R/off.out
  logchecks $R/var/log/hvweb.log
  pw=$(cat $R/etc/hvweb/password)
  ! grep -qaF "$pw" $R/var/log/hvweb.log && ok "the password is not in the log" || bad "the password is in the log"
  [ "$(stat -c %a $R/etc/hvweb.conf)" = 600 ] && [ "$(stat -c %a $R/etc/hvweb/password)" = 600 ] && ok "the conf and the password file are 0600" || bad "the conf's or password file's mode"
  grep -q "^hvweb -d$" $R/etc/rc 2> /dev/null && bad "hvweb off left its line in /etc/rc" || ok "hvweb off took its line out of /etc/rc"
  [ $fail = 0 ] && echo "test-hvweb-host: passed" || echo "test-hvweb-host: FAILED"
  exit $fail
fi

[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
command -v node > /dev/null || { [ -f ~/.nvm/nvm.sh ] && . ~/.nvm/nvm.sh > /dev/null; }
VIEW=; [ "${1:-}" = view ] && VIEW=1
ADMIN=; [ "${1:-}" = admin ] && ADMIN=1
MEASURE=; [ "${1:-}" = measure ] && MEASURE=1
TOP="--no-top"; [ -n "$MEASURE" ] && TOP="--desktop --no-top"
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/hvweb; rm -rf $W; mkdir -p $W
for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-hvweb: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "hvweb in QEMU (no qemu-system-x86_64 with KVM)"; fi
echo "test-hvweb: hvweb in VM 0, at http://127.0.0.1:$P/ (QEMU's forward to the PC's 8080)${VIEW:+: the view}"
if [ -n "$VIEW" ]; then
  python3 src/c4pc/tests/test-hvweb-view.py qemu http://127.0.0.1:$P/ $W/s.txt $W $W/frames > $W/py.out 2>&1 &
elif [ -n "$ADMIN" ]; then
  python3 src/c4pc/tests/test-hvweb-admin.py qemu http://127.0.0.1:$P/ $W/s.txt $W > $W/py.out 2>&1 &
elif [ -n "$MEASURE" ]; then
  python3 src/c4pc/tests/test-hvweb-measure.py http://127.0.0.1:$P/ $W/s.txt $W > $W/py.out 2>&1 &
else
  python3 src/c4pc/tests/test-hvweb.py qemu http://127.0.0.1:$P/ $W/s.txt $W > $W/py.out 2>&1 &
fi
py=$!
truncate -s 512M $W/hd.img
timeout 2100 "$Q" -accel kvm -cpu host -smp ${SMP:-4} -m ${QEMU_MEM:-768} -machine pc,vmport=off -display none -no-reboot \
  -nic user,model=e1000,hostfwd=tcp:127.0.0.1:$P-:8080 \
  -serial unix:$W/ser.sock,server=on,wait=off \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
  -kernel c4pc.elf -append "--hv --mmu --no-store --gui 1024x768 -- $TOP" \
  -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err &
q=$!
if [ -n "$VIEW" ]; then
  QSER_T=180 python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
    "cmd:hvweb on" "cmd:hvweb status" \
    "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:2" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
    "send:vm create b 0 0 c4ix-text\\n" "expect:vm up b starts it" \
    "send:vm up b\\n" "expect:vm1 b: c4ix-sh" \
    "until:900:$W/v.done" "cmd:cat /var/log/hvweb.log" "cmd:hvweb off" > $W/qser.out
elif [ -n "$MEASURE" ]; then
  QSER_T=180 python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:4" \
    "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:2" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
    "send:vm create a 0 0 c4ix-text\\n" "expect:vm up a starts it" \
    "send:vm up a\\n" "expect:vm1 a: c4ix-sh" "sleep:2" \
    "cmd:hvweb on" "cmd:hvweb status" \
    "send:vm view a\\n" "expect:Machines shows a" \
    "until:900:$W/m.done" "cmd:vm info 0" "cmd:hvweb off" > $W/qser.out
elif [ -n "$ADMIN" ]; then
  QSER_T=180 python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
    "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:2" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
    "cmd:hvweb on" "cmd:hvweb status" \
    "until:1200:$W/w5.done" "cmd:vm" "cmd:hvweb off" > $W/qser.out
else
  QSER_T=180 python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
    "cmd:hvweb on" "cmd:hvweb status" "cmd:vm forward" \
    "until:900:$W/a.done" "cmd:hvweb password" "cmd:hvweb status" \
    "until:400:$W/b.done" "cmd:hvweb allow 10.9.9.9" \
    "until:400:$W/c.done" "cmd:hvweb allow -" \
    "until:400:$W/d.done" "cmd:cat /var/log/hvweb.log" "cmd:ls -l /etc/hvweb" "cmd:hvweb off" "cmd:hvweb status" "cmd:vm forward" > $W/qser.out
fi
st=$?
kill $q 2> /dev/null; wait $q 2> /dev/null
wait $py; pst=$?
rm -f $W/hd.img
tr -d '\r' < $W/s.txt > $W/s.lf
L=$W/s.lf
cat $W/py.out
[ $st = 0 ] && ok "every step's answer came" || bad "a step's answer never came (qser: $(cat $W/qser.out))"
[ $pst = 0 ] || bad "test-hvweb${VIEW:+-view}${ADMIN:+-admin}${MEASURE:+-measure}.py failed"
if [ -n "$ADMIN" ]; then
  [ $fail = 0 ] && echo "test-hvweb-admin: passed" || echo "test-hvweb-admin: FAILED"
  exit $fail
fi
if [ -n "$MEASURE" ]; then
  [ $fail = 0 ] && echo "test-hvweb-measure: passed" || echo "test-hvweb-measure: FAILED"
  exit $fail
fi
if [ -n "$VIEW" ]; then
  node src/c4pc/tests/test-hvweb-view.js $W/frames || fail=1
  [ $fail = 0 ] && echo "test-hvweb-view: passed" || echo "test-hvweb-view: FAILED"
  exit $fail
fi
grep -qa "vm: tcp 8080 forwarded to 0 port 8080" $L && ok "hvweb on made the forward of the PC's 8080 to VM 0's" || bad "no forward of 8080 to VM 0 ($(grep -a '^vm: ' $L | head -2))"
grep -qaE "^hvweb: on: http on port 8080 \(task [0-9]+\)" $L && ok "hvweb on: serving, and at every boot" || bad "hvweb on's line ($(grep -a '^hvweb' $L | head -3))"
grep -qa "^hvweb: off (stopped); not started at boot" $L && ok "hvweb off stopped it" || bad "hvweb off's line"
grep -qaE "^-rw-------.* hvweb\.pid$" $L && ok "the pid file: /etc/hvweb/hvweb.pid, 0600 (review 1)" || bad "no 0600 hvweb.pid in /etc/hvweb ($(grep -a 'hvweb.pid' $L | head -2))"
# hvweb off took the forward away (review 12): the last vm forward's list has no 8080
awk '/vm forward$/{b=""; on=1; next} on{b=b $0 "\n"} END{printf "%s", b}' $L > $W/after.txt
grep -qaE "8080.*no longer forwarded" $L && [ -s $W/after.txt ] && ! grep -qa 8080 $W/after.txt && ok "hvweb off took the forward of 8080 away" || bad "the forward of 8080 after hvweb off ($(grep -a 8080 $W/after.txt | head -3 | tr '\n' ' '))"
logchecks $L
n=0
for pw in $(grep -aoE "^hvweb: password [A-Z2-9]{8}$" $L | awk '{print $3}' | sort -u); do
  k=$(grep -acF "$pw" $L); s=$(grep -acE "^hvweb: password $pw$" $L)
  [ "$k" = "$s" ] || n=1
done
[ $n = 0 ] && ok "the passwords are on the console only where hvweb status printed them" || bad "a password on the console outside hvweb status"
[ $fail = 0 ] && echo "test-hvweb-auth: passed" || echo "test-hvweb-auth: FAILED"
exit $fail
