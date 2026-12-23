#!/bin/bash
# test-c4ix-apidispatch -- httpd's -A dispatch (docs/codeengine.md, plan-
# codeengine M1.5) in 64-bit C4IX on c4pc-host64w, asked from this host.
#
# A disk of static files and tools/ce/ce1-echo.lisp (a CE1 upstream in
# c4sp) goes to the machine at /srv. httpd passes /echo/ to ce1-echo.lisp
# run by /bin/c4sp as its pipe child, and /tcp/ to it listening on a TCP
# port, and tools/ce/apidispatch-test.py checks from here: files still
# served; pipe and TCP; one connection kept across both; types and a big
# answer; 502 when an upstream ends (a pipe's child started again); 503
# past the queue; 504 when an upstream is slow; two upstreams' fds.
# QEMU runs with no guest (-M none), as the NAT between this host's TCP
# and the machine's --net udp (check.txt: needs=qemu, not kvm).
#   CE_KEEP=1    keep the disk and the console (.c4pc/apidispatch)
set -u
cd "$(dirname "$0")/../.."
W=.c4pc/apidispatch
fail=0
for t in python3 qemu-system-x86_64 mke2fs; do
  command -v $t > /dev/null || { echo "test-c4ix-apidispatch: no $t (QEMU, whose user network carries this host's TCP to the machine: . ~/opt/pctools/env.sh)"; exit 1; }
done
rm -rf $W; mkdir -p $W/srv/www
printf '<html><body><h1>c4ix httpd</h1></body></html>\n' > $W/srv/www/index.html
cp tools/ce/ce1-echo.lisp $W/srv/
python3 tools/ce/apidispatch-test.py ./c4pc-host64w .c4pc/disk64/c4ix.c4r .c4pc/disk64 $W/m 7495 7494 $W/srv || fail=1
[ -z "${CE_KEEP:-}" ] && [ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-c4ix-apidispatch: OK" || { echo "test-c4ix-apidispatch: FAILED (the machine's console: $W/m)"; exit 1; }
