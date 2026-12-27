#!/bin/bash
# test-c4exporter.sh -- c4exporter, C4IX's metrics for Prometheus
# (docs/c4ix-metrics.md); make test-c4exporter.
#
# src/c4pc/tests/exporter-test.py boots C4IX on c4pc-host (32-bit) and
# c4pc-host64w (64-bit), at 200 MHz with the MMU, from the images as they
# are, each with an ext2 disk mke2fs made (hd0) and drive 1 a folder persist
# keeps its changes on. It types at the console, and scrapes /metrics from
# this host through a QEMU with no machine whose user network forwards
# 127.0.0.1:TCP to the machine's 10.4.0.2:9110 (test-sshd.sh's way in). The
# checks are exporter-test.py's: off on a fresh image; /proc/stat,
# /proc/loadavg, /proc/diskstats and /proc/version; c4exporter -1 and on;
# the text format line by line (and promtool check metrics, if this host
# has it); the values beside the machine's own and this host's clock; the
# CPUs' time idle and with spin running, and the load; served again from
# /etc/rc at the next boot; c4exporter off, and still off at the third.
#   EXPORTER_BITS="32 64"   which word sizes (default both)
#   EXPORTER_KEEP=1         keep the machines' drives in .c4pc/exporter
set -u
IMAGES=${IMAGES:-src/c4bb/images}
W=.c4pc/exporter
HERE=$(dirname "$0")
fail=0
for t in python3 qemu-system-x86_64 mke2fs; do
  command -v $t > /dev/null || { echo "test-c4exporter: no $t (QEMU: . ~/opt/pctools/env.sh)"; exit 1; }
done
rm -rf $W; mkdir -p $W
for b in ${EXPORTER_BITS:-32 64}; do
  case $b in
  32) python3 $HERE/exporter-test.py 32 ./c4pc-host $IMAGES/c4ix32.c4r $IMAGES/disk $W/m32 7471 7470 || fail=1 ;;
  64) python3 $HERE/exporter-test.py 64 ./c4pc-host64w .c4pc/disk64/c4ix.c4r .c4pc/disk64 $W/m64 7481 7480 || fail=1 ;;
  esac
done
[ -z "${EXPORTER_KEEP:-}" ] && [ $fail = 0 ] && rm -rf $W/m*/keep $W/m*/disk.img
[ $fail = 0 ] && echo "test-c4exporter: OK" || { echo "test-c4exporter: FAILED (the machines' consoles: $W)"; exit 1; }
