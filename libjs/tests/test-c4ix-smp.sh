#!/bin/bash
# test-c4ix-smp.sh N [--parallel] -- C4IX on N processors (docs/c4ix-smp.md
# S3): the simulated engine, or with --parallel a thread per CPU.
#
# test-libjs's C4IX checks, the ones that say whether the kernel holds
# together with several CPUs in it: boot and ps, the root archive's
# unpack, cc inside C4IX (mandel.c; echo built byte for byte as the
# disk's), two compiles at once, libc, two tasks sharing libc's code
# (its data slot is in the CPU-local window), and unixtest's vfork,
# execve and waitpid. And S4's: ps and top's CPU columns, and b4ke -j
# rebuilding the libraries byte for byte. And what came after: the boot's
# account of memory and processors, and the shell's wildcards and rm -r.
# Every task id is N - 1 higher than on one CPU: each other CPU's idle
# task comes before init.
#
# Run from the repo root, after make c4bb-images. `make test-c4ix-smp`
# runs it at 1, 2 and 4 CPUs and at 2 on threads (test-c4ix-smp.sh all).
#
# all: the three simulated runs side by side, as many at once as there
# are processors to run them (nproc, 3 at most), each one's lines shown
# when it is done, in the order 1, 2, 4; then the run on threads, alone,
# since its interleaving is the host's. Each simulated run's machines have
# their cycle budgets, so what they see does not depend on how fast they
# go. One after another they took 15 minutes of a gate (2026-12-07)
if [ "${1:-}" = all ]; then
    j=$(nproc); [ "$j" -gt 3 ] && j=3
    d=$(mktemp -d); trap 'rm -rf $d' EXIT
    st=0
    for n in 1 2 4; do
        while [ "$(jobs -rp | wc -l)" -ge "$j" ]; do wait -n; done
        ( bash "$0" $n > $d/$n.out 2>&1; echo $? > $d/$n.st ) &
    done
    wait
    for n in 1 2 4; do
        cat $d/$n.out
        [ "$(cat $d/$n.st 2>/dev/null)" = 0 ] || { st=1; [ -f $d/$n.st ] || echo "test-c4ix-smp($n): ended early FAIL"; }
    done
    bash "$0" 2 --parallel || st=1
    exit $st
fi

N=${1:-2}
ENGINE="--cpus $N $2"
LIBJS="node libjs/cli.js --mmu $ENGINE"
IMAGES=src/c4bb/images
U=$((4 + N - 1))                  # the root archive's unpack, task 4 on one CPU
[ "$N" -lt 2 ] && U=4
TAG="test-c4ix-smp($N${2:+ parallel})"
fail=0
ok ()  { echo "$TAG: $1 OK"; }
bad () { echo "$TAG: $1 FAIL"; fail=1; }
c4ix () { timeout ${2:-300} $LIBJS -m ${3:-64} -c ${1} -d $IMAGES/disk $IMAGES/c4ix32.c4r --dev 2>/dev/null; }

# (shutdown waits for the background unpack: the budget is for both)
out=$(printf 'c4ix-ps.c4r\nexit\n' | c4ix 2000000000)
if echo "$out" | grep -qF "protected mode on for user tasks, preemption on" && echo "$out" | grep -qF "tasks," &&
   echo "$out" | grep -qF "shutdown complete, 0 tasks remain" && ! echo "$out" | grep -qE "cache .task. .*live [1-9]|panic|illegal"; then
    ok "boots, runs ps, and shuts down with every task freed"
else bad "boots, runs ps, and shuts down with every task freed"; echo "$out" | grep -E 'processors|tasks|panic|illegal|live|shutdown' | head -8; fi
# the layout: the kernel image, its arena, the heap, the guarded boot
# stack (sched.c, sched_banner), each [mem FIRST-LAST]
mem () { echo "$out" | grep -qE "^  \[mem 0x[0-9a-f]{8}-0x[0-9a-f]{8}\] $1"; }
if echo "$out" | grep -qxF 'c4ix: 64 MB of memory:' && mem 'Kernel image \(' && mem 'Kernel arena - ' &&
   mem 'Heap - ' && mem 'Boot stack, guarded \(1024 KB\)'; then
    ok "the boot says the memory and its layout"
else bad "the boot says the memory and its layout"; echo "$out" | grep -E 'memory|\[mem' | head -6; fi
if [ "$N" -ge 2 ]; then
    if [ -n "$2" ]; then how="a thread each, all at once"; else how="simulated, taking turns on one thread"; fi
    if echo "$out" | grep -qxF "c4ix: $N processors" && echo "$out" | grep -qxF "  $how" &&
       echo "$out" | grep -qxF "  CPUs share all memory and the heap" &&
       [ "$(echo "$out" | grep -cE ' idle[0-9]+$')" = $((N - 1)) ]; then
        ok "starts $N processors, an idle task each, and says how they run"
    else bad "starts $N processors, an idle task each, and says how they run"; echo "$out" | grep -E 'processors|idle' | head -6; fi
fi

# The shell's wildcards, and rm -r: what a rebuild from clean needs. After
# it ls /tmp shows no g, and shows .doas, doas's timestamps, which the kernel
# makes at boot (vfs.c, plan-nonroot NR5)
out=$(printf 'mkdir /tmp/g\nmkdir /tmp/g/sub\necho a > /tmp/g/a.txt\necho b > /tmp/g/b.txt\necho c > /tmp/g/c.c\necho d > /tmp/g/sub/d.txt\necho /tmp/g/*.txt /tmp/g/?.c /tmp/g/*.none\nrm /tmp/g/*.txt\nls /tmp/g\nrm /tmp/g\nrm -r /tmp/g\nls /tmp\nexit\n' | c4ix 400000000)
if echo "$out" | grep -qxF "/tmp/g/a.txt /tmp/g/b.txt /tmp/g/c.c /tmp/g/*.none" &&
   echo "$out" | grep -qxF "rm: /tmp/g is a directory with things in it: rm -r" &&
   echo "$out" | grep -qxF ".doas/" && ! echo "$out" | grep -qxF "g/" && echo "$out" | grep -qx "c.c" && echo "$out" | grep -qx "sub/" &&
   ! echo "$out" | grep -qxE "a.txt|b.txt"; then
    ok "wildcards expand, sorted; rm takes them, and rm -r a tree"
else bad "wildcards expand, sorted; rm takes them, and rm -r a tree"; echo "$out" | grep -E 'tmp|rm|txt|doas|^g/' | head -8; fi

out=$(printf "wait $U\nls /usr/lib\ncat /usr/src/c4ix/user/tar.c\nexit\n" | c4ix 2000000000)
if echo "$out" | grep -qF "unpacking c4ix-root.tgz in the background as task $U" &&
   echo "$out" | grep -qF "[$U] done (0)" && echo "$out" | grep -qF "libarc.c4l" &&
   echo "$out" | grep -qF "list or extract a tar archive, gzipped or not"; then
    ok "the root archive unpacks"
else bad "the root archive unpacks"; echo "$out" | grep -E 'unpack|done|tar:|cannot' | head -5; fi

out=$(printf "wait $U\ncc -o /tmp/hello2.c4r /usr/src/c4ix/examples/hello.c\n/tmp/hello2.c4r\ncc -O -D C4IX_SHARED -l /lib/libc4ix.c4s -o /tmp/echo.c4r /usr/src/c4ix/user/echo.c\n/tmp/echo.c4r cc built it\ncrc32 /tmp/echo.c4r\ncd /usr/src/tests\ncc -O mandel.c\n./mandel.c4r\nexit\n" | c4ix 8000000000)
a=$(echo "$out" | grep -oE '^[0-9a-f]{8} [0-9]+ /tmp/echo.c4r' | cut -d' ' -f1,2)
b=$(python3 -I libjs/tests/c4r-body.py $IMAGES/disk/c4ix-echo.c4r)   # its map aside
if echo "$out" | grep -qF "hello from a program compiled inside C4IX" && echo "$out" | grep -qxF "cc built it" &&
   [ -n "$a" ] && [ "$a" = "$b" ] && echo "$out" | grep -qE "^Mandelbrot rendered in [0-9]+ms"; then
    ok "cc compiles inside C4IX: hello, echo byte for byte, and mandel.c"
else bad "cc compiles inside C4IX: hello, echo byte for byte, and mandel.c"; echo "$out" | grep -E 'cc|crc|hello|mandel|illegal' | head -8; fi

# two compiles at once: on several CPUs, at the same time
C="cc -O /usr/src/tests/mandel.c -o"
out=$(printf "wait $U\n$C /tmp/m1.c4r &\n$C /tmp/m2.c4r\nwait\ncrc32 /tmp/m1.c4r /tmp/m2.c4r\nexit\n" | c4ix 8000000000)
a=$(echo "$out" | grep -oE '^[0-9a-f]{8} [0-9]+ /tmp/m1.c4r' | cut -d' ' -f1,2)
b=$(echo "$out" | grep -oE '^[0-9a-f]{8} [0-9]+ /tmp/m2.c4r' | cut -d' ' -f1,2)
if [ -n "$a" ] && [ "$a" = "$b" ] && ! echo "$out" | grep -qE "did not compile|illegal"; then
    ok "two compiles at once make the same program"
else bad "two compiles at once make the same program"; echo "$out" | grep -E 'cc|crc|illegal|cannot' | head -6; fi

out=$(printf 'libctest -v -n 3 one two\nexit\n' | c4ix 4000000000)
if echo "$out" | sed -n '/^printf: \[42/,/libctest: done/p' | cmp -s - src/c4ix/libc/tests/libctest.txt; then
    ok "libc: libctest's output is the reference"
else bad "libc: libctest's output is the reference"
     echo "$out" | sed -n '/^printf: \[42/,/libctest: done/p' | diff - src/c4ix/libc/tests/libctest.txt | head -10; fi

# libc is -fpic: its data slot is a word of the CPU-local window, which
# each CPU points at the data of the task it runs. On two threads the
# three and their cats came within a few cycles of 1.2G (2026-10-30, with
# the MMU and the boot log), so a run that lost a little to the threads
# stopped before B and C were shown: twice that.
out=$(printf 'pictest A 15 > /tmp/a &\npictest B 15 > /tmp/b &\npictest C 15 > /tmp/c &\nwait\ncat /tmp/a\ncat /tmp/b\ncat /tmp/c\nexit\n' | c4ix 2400000000)
if echo "$out" | grep -qx "A: ok" && echo "$out" | grep -qx "B: ok" && echo "$out" | grep -qx "C: ok" && ! echo "$out" | grep -qF "crossed"; then
    ok "three tasks share libc's code and keep their own data"
else bad "three tasks share libc's code and keep their own data"; echo "$out" | grep -E 'ok|crossed|loader' | head -6; fi

# S4: ps and top say which CPU runs each task, and top each CPU's load;
# on one CPU, the columns there always were
out=$(printf 'ps\ntop -b 1\nexit\n' | c4ix 1000000000)
if [ "$N" -ge 2 ]; then
    if echo "$out" | grep -qE '^  ID  PPID STATE    CPU PRIV' && echo "$out" | grep -qE '^%Cpu\(s\):.* 0: *[0-9]+% +1: *[0-9]+%' && echo "$out" | grep -qE 'PID +PPID USER +NI S +P +RES'; then
        ok "ps and top show the CPUs"
    else bad "ps and top show the CPUs"; echo "$out" | grep -E 'ID|CPU' | head -4; fi
else
    if echo "$out" | grep -qE '^  ID  PPID STATE   PRIV' && echo "$out" | grep -qE 'PID +PPID USER +NI S +RES' && ! echo "$out" | grep -qE '^%Cpu\(s\):.* 0: *[0-9]+%'; then
        ok "ps and top: one CPU, no CPU column"
    else bad "ps and top: one CPU, no CPU column"; echo "$out" | grep -E 'ID|CPU' | head -4; fi
fi

# nice: on one CPU a favoured program (nice -3: a turn of four slices)
# gets several times the cycles of a plain one beside it: more than three
# times, in most of the ps snapshots that show both (three at least). Each
# snapshot's two rows must be whole: ps writes a row in pieces, and a spin's
# tick on the same console can split one. Not the last snapshot alone: the
# spins tick on a timer, and while both are finishing the plain one catches
# up (4.2 times in five snapshots, 2.85 in the sixth, at c4pc-u1). The two
# spins are told apart by their parents -- the favoured one is nice's
# child, the plain one the shell's -- not by their ids: which task is made
# first, the shell's next ps or nice's spin, is the scheduler's to say
# (until 2026-12-27 the test took ids 6 and 9, and a faster sh made the
# favoured spin 8 and ps 9)
if [ "$N" -eq 1 ]; then
    out=$(printf "wait $U\nspin 300 &\nnice -n -3 spin 300 &\nps\nps\nps\nps\nps\nps\nexit\n" | c4ix 2500000000)
    shares=$(echo "$out" | awk '
        function cyc(v,  m) { m = 1; if (v ~ /k$/) m = 1e3; if (v ~ /M$/) m = 1e6; if (v ~ /G$/) m = 1e9; sub(/[kMG]$/, "", v); return v * m }
        function snap(  i, a, x, y) {
            x = ""; y = ""
            for (i = 1; i <= ns; i++) { split(sp[i], a, " "); if (nid != "" && a[1] == nid) y = a[2]; else x = a[2] }
            if (x != "" && y != "") { n++; if (cyc(y) > 3 * cyc(x)) good++; all = all " " x "/" y }
            ns = 0; nid = ""
        }
        /^  ID  PPID/ { snap(); next }
        NF == 8 && $8 == "nice" { nid = $1 }
        NF == 8 && $8 == "spin" { sp[++ns] = $2 " " $7 }
        END { snap(); print n + 0, good + 0, all }')
    n=${shares%% *}; rest=${shares#* }; good=${rest%% *}
    if [ "$n" -ge 3 ] && [ $((good * 2)) -gt "$n" ]; then
        ok "nice: a favoured program gets more of the CPU"
    else bad "nice: a favoured program gets more of the CPU"
         echo "  $good of $n snapshots over 3 times (plain/favoured:${rest#* })"; fi
fi

# pin: a program put on the last CPU runs there, and pin says what it can.
# ps is pinned to CPU 0, or on two CPUs it would be on spin's while it looks
if [ "$N" -ge 2 ]; then
    L=$((N - 1))
    out=$(printf "wait $U\npin $L spin 8 &\npin 0 ps\npin 0 ps\npin 0 ps\npin 0 ps\npin 7x echo no\nexit\n" | c4ix 1500000000)
    runs=$(echo "$out" | grep -E "^ +[0-9]+ +[0-9]+ run +[0-9]+ user .* spin$")
    if [ -n "$runs" ] && ! echo "$runs" | grep -qvE " run +$L user " &&
       echo "$out" | grep -qF "usage: pin CPUS COMMAND"; then
        ok "pin puts a program on a CPU"
    else bad "pin puts a program on a CPU"; echo "$out" | grep -E 'spin|pin' | head -6; fi
fi

# b4ke -j: the libraries rebuilt with steps at once are the disk's, byte for
# byte up to the source map cc does not write yet (c4r-body.py).
# 128 MB: N compilers at once, beside the unpacked root archive, take more than 64.
out=$(printf "wait $U\nb4ke -B -j $((N > 1 ? N : 2)) -C /usr/src/c4ix/lib\ncrc32 /build/lib/libc4ix.c4l /build/lib/libarc.c4l\nexit\n" | c4ix 40000000000 900 128)
a=$(echo "$out" | grep -oE '^[0-9a-f]{8} [0-9]+ /build/lib/libc4ix.c4l' | cut -d' ' -f1,2)
b=$(python3 -I libjs/tests/c4r-body.py $IMAGES/libc4ix32.c4l)
c=$(echo "$out" | grep -oE '^[0-9a-f]{8} [0-9]+ /build/lib/libarc.c4l' | cut -d' ' -f1,2)
d=$(python3 -I libjs/tests/c4r-body.py $IMAGES/libarc32.c4l)
if echo "$out" | grep -qF "c4ix/lib: 13 ran, 0 up to date, 0 failed" && [ -n "$a" ] && [ "$a" = "$b" ] && [ -n "$c" ] && [ "$c" = "$d" ]; then
    ok "b4ke -j rebuilds the libraries, byte for byte"
else bad "b4ke -j rebuilds the libraries, byte for byte"; echo "$out" | grep -E 'b4ke|crc|failed' | head -8; fi

out=$(printf 'unixtest\nexit\n' | c4ix 1000000000)
if echo "$out" | sed -n '/^lseek: set/,/unixtest: done/p' | cmp -s - src/c4ix/libc/tests/unixtest.txt; then
    ok "unixtest: vfork, execve, waitpid, lseek, fstat, links and truncate"
else bad "unixtest: vfork, execve, waitpid, lseek, fstat, links and truncate"
     echo "$out" | sed -n '/^lseek: set/,/unixtest: done/p' | diff - src/c4ix/libc/tests/unixtest.txt | head -10; fi

# fork (docs/c4ix-mmu.md): the copies on N processors, a child on one
# and its parent on another, each reaching its own frames at one address
out=$(printf "wait $U\nforktest\nexit\n" | c4ix 6000000000)
if echo "$out" | sed -n '/^copies: the child/,/forktest: done/p' | cmp -s - src/c4ix/libc/tests/forktest.txt; then
    ok "forktest: fork's copies, pipes, wait, exec, no leak"
else bad "forktest: fork's copies, pipes, wait, exec, no leak"
     echo "$out" | sed -n '/^copies: the child/,/forktest: done/p' | diff - src/c4ix/libc/tests/forktest.txt | head -10; fi

# BSD sockets (N5): a child echoing over loopback, poll, select, UDP, the
# names -- nettest.txt, line by line, on N processors
out=$(printf 'nettest\nexit\n' | c4ix 4000000000)
if echo "$out" | sed -n '/^htons 0x1234/,/nettest: done/p' | cmp -s - src/c4ix/libc/tests/nettest.txt; then
    ok "nettest: BSD sockets over loopback, and the names"
else bad "nettest: BSD sockets over loopback, and the names"
     echo "$out" | sed -n '/^htons 0x1234/,/nettest: done/p' | diff - src/c4ix/libc/tests/nettest.txt | head -10; fi

# Threads (docs/c4ix-threads.md): threadtest's checks, printed by its first
# thread after the others are joined, line by line as threadtest.txt has
# them, and the 200 lines four threads print at once, every one whole.
out=$(printf 'threadtest\nexit\n' | c4ix 2000000000)
if echo "$out" | grep -a '^threadtest:' | cmp -s - src/c4ix/tests/threadtest.txt &&
   [ "$(echo "$out" | grep -ac -E '^storm [0-3] [0-9]+ abcdefghij$')" = 200 ]; then
    ok "threadtest: threads, a mutex, a condition, printf from four at once, group exit"
else bad "threadtest: threads, a mutex, a condition, printf from four at once, group exit"
     echo "$out" | grep -a '^threadtest:' | diff - src/c4ix/tests/threadtest.txt | head -10
     echo "  storm lines whole: $(echo "$out" | grep -ac -E '^storm [0-3] [0-9]+ abcdefghij$') of 200"; fi

# pthreads in libc: pthread.h's names, errno each thread's own, a FILE from
# four threads at once (pthreadtest.txt), and the 200 lines four print at
# once through printf, every one whole
out=$(printf 'pthreadtest\nexit\n' | c4ix 2000000000)
if echo "$out" | grep -a '^pthreadtest:' | cmp -s - src/c4ix/libc/tests/pthreadtest.txt &&
   [ "$(echo "$out" | grep -ac -E '^pstorm [0-3] [0-9]+ xyz$')" = 200 ]; then
    ok "pthreadtest: pthread.h, errno per thread, FILEs from four threads"
else bad "pthreadtest: pthread.h, errno per thread, FILEs from four threads"
     echo "$out" | grep -a '^pthreadtest:' | diff - src/c4ix/libc/tests/pthreadtest.txt | head -10
     echo "  pstorm lines whole: $(echo "$out" | grep -ac -E '^pstorm [0-3] [0-9]+ xyz$') of 200"; fi

# Busybox's network applets over loopback (src/tests/bbport/bbnet.sh):
# httpd's re-exec for each connection, and the transfers, with the tasks
# on every CPU
if out=$(IMAGES=$IMAGES LIBJS="node libjs/cli.js $ENGINE" bash src/tests/bbport/bbnet.sh --mmu); then
    ok "busybox: httpd to wget, nc both ways, telnet, ping, nslookup over loopback"
else bad "busybox: httpd to wget, nc both ways, telnet, ping, nslookup over loopback"
     echo "$out" | grep FAILED; fi
# ... and its hush and the rest (bbapps.sh), forking, with the tasks on
# every CPU
if out=$(IMAGES=$IMAGES LIBJS="node libjs/cli.js $ENGINE" CPUS=$N bash src/tests/bbport/bbapps.sh --fork); then
    ok "busybox-mmu: hush forking for pipelines and subshells, and the fourteen applets"
else bad "busybox-mmu: hush forking for pipelines and subshells, and the fourteen applets"
     echo "$out" | head -12; fi
# ... and busybox-mmu, whose httpd forks for each connection
if out=$(IMAGES=$IMAGES LIBJS="node libjs/cli.js $ENGINE" bash src/tests/bbport/bbnet.sh --fork); then
    ok "busybox-mmu: httpd forks for wget, nc both ways, telnet, ping, nslookup"
else bad "busybox-mmu: httpd forks for wget, nc both ways, telnet, ping, nslookup"
     echo "$out" | grep FAILED; fi
# ... again at other quanta (-q), each another interleaving of the four
# CPUs, as deterministic as the first. An IPI that landed outside the
# handler while a lock changed hands there ran the handler's own take and
# drop of the kernel lock on top of it (sched.c, cpu_self->lkop), and every
# CPU parked: on c4pc's images of 2026-12-09 at these four, of 31 quanta
# from 940 to 1060. Other kernels interleave otherwise; these are a few
# more looks.
if [ "$N" = 4 ] && [ -z "${2:-}" ]; then
    qs=""
    for q in 1036 1040 1044 1048; do
        IMAGES=$IMAGES LIBJS="node libjs/cli.js $ENGINE -q $q" bash src/tests/bbport/bbnet.sh --fork > /dev/null 2>&1 || qs="$qs $q"
    done
    if [ -z "$qs" ]; then ok "busybox-mmu: httpd forks, at quanta 1036 1040 1044 1048 (the kernel lock taken under IPIs)"
    else bad "busybox-mmu: httpd forks, at quanta 1036 1040 1044 1048 (the kernel lock taken under IPIs)"
         echo "  failed at -q$qs"; fi
fi

if [ $fail = 0 ]; then echo "$TAG: OK"; else echo "$TAG: FAILURES"; exit 1; fi
