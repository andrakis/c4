#!/bin/bash
# Busybox 1.37.0's network-only NOMMU configuration (docs/busybox-port.md
# 2.2), made in BUILD_DIR from the unpacked SRC_DIR:
#
#   bash src/tests/bbport/bbnet-config.sh [SRC_DIR [BUILD_DIR]]
#   make -C BUILD_DIR            # host gcc, for bb-measure.py
#
# MMU=1 makes the same with CONFIG_NOMMU off (default BUILD_DIR ~/bbnet-mmu):
# busybox-mmu, which forks where the other re-executes itself (fork under
# C4IX's MMU, docs/c4ix-mmu.md)
set -eu
S=${1:-$HOME/bbfetch/src/busybox-1.37.0}
if [ "${MMU:-}" = 1 ]; then B=${2:-$HOME/bbnet-mmu}; else B=${2:-$HOME/bbnet}; fi
mkdir -p $B
make -C $S O=$B allnoconfig > $B/config.log 2>&1
cd $B
on()  { for o in "$@"; do grep -q "^CONFIG_$o=" .config || sed -i "s/^# CONFIG_$o is not set$/CONFIG_$o=y/" .config; grep -q "^CONFIG_$o=y" .config || echo "on: no CONFIG_$o" >&2; done; }
off() { for o in "$@"; do sed -i "s/^CONFIG_$o=y$/# CONFIG_$o is not set/" .config; done; }
settle() { yes "" | make oldconfig >> config.log 2>&1 || true; }

# allnoconfig picks hush for sh's name, which links all of hush: none
off SH_IS_ASH SH_IS_HUSH SHELL_HUSH SHELL_ASH
on SH_IS_NONE BUSYBOX FEATURE_INSTALLER NOMMU NO_DEBUG_LIB FEATURE_BUFFERS_USE_MALLOC \
   LONG_OPTS SHOW_USAGE \
   WGET NC TELNET HTTPD PING NSLOOKUP
settle
# allnoconfig leaves every feature off: the ones worth having
on FEATURE_FANCY_PING NC_SERVER NC_EXTRA \
   FEATURE_TELNET_TTYPE FEATURE_TELNET_WIDTH \
   FEATURE_WGET_LONG_OPTIONS FEATURE_WGET_STATUSBAR FEATURE_WGET_TIMEOUT FEATURE_WGET_AUTHENTICATION \
   FEATURE_HTTPD_RANGES FEATURE_HTTPD_ETAG FEATURE_HTTPD_LAST_MODIFIED FEATURE_HTTPD_DATE
settle
# what the next steps leave out: https, auth, CGI, proxy, gzip, IPv6, the
# big nslookup, nc's 1.10 clone
off SH_IS_HUSH SHELL_HUSH FEATURE_WGET_HTTPS FEATURE_WGET_OPENSSL \
    FEATURE_HTTPD_BASIC_AUTH FEATURE_HTTPD_AUTH_MD5 FEATURE_HTTPD_CGI \
    FEATURE_HTTPD_CONFIG_WITH_SCRIPT_INTERPR FEATURE_HTTPD_SET_REMOTE_PORT_TO_ENV \
    FEATURE_HTTPD_PROXY FEATURE_HTTPD_GZIP FEATURE_HTTPD_SETUID FEATURE_HTTPD_ACL_IP \
    FEATURE_NSLOOKUP_BIG FEATURE_NSLOOKUP_LONG_OPTIONS \
    PING6 FEATURE_IPV6 FEATURE_UNIX_LOCAL NC_110_COMPAT FEATURE_VERBOSE_USAGE \
    FEATURE_COMPRESS_USAGE FEATURE_SUID FEATURE_SYSLOG FEATURE_PIDFILE
settle
if [ "${MMU:-}" = 1 ]; then off NOMMU; settle; fi
grep "=y" .config > config.on
echo "config: $(wc -l < config.on) options on"
