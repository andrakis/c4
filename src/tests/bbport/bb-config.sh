#!/bin/bash
# Busybox 1.37.0's configuration for C4IX (docs/busybox-port.md 1 and
# 2.2), made in BUILD_DIR from the unpacked SRC_DIR:
#
#   bash src/tests/bbport/bb-config.sh [SRC_DIR [BUILD_DIR]]
#   make -C BUILD_DIR            # host gcc, for bb-measure.py and bb-vendor.sh
#
# NOMMU (vfork, and re-exec through /proc/self/exe). MMU=1 makes the same
# with CONFIG_NOMMU off (default BUILD_DIR ~/bb-mmu): busybox-mmu, which
# forks where the other re-executes itself (fork under C4IX's MMU,
# docs/c4ix-mmu.md).
#
# SUID=1 makes the third (default BUILD_DIR ~/bb-suid): busybox-suid, su and
# passwd and nothing else, with CONFIG_FEATURE_SUID: the one Busybox that is
# setuid root, so as little of it as there can be.
#
# The applets: the network's six (wget, nc, telnet, httpd, ping,
# nslookup), FTP's four (ftpd, which tcpsvd starts for each connection,
# and ftpget and ftpput), udpsvd, the passwords' two (passwd, and cryptpw,
# also mkpasswd: ftpd's logins check /etc/shadow's hash with libc's crypt)
# and the fourteen of section 1 -- hush, cat, cp, echo, false,
# head, ls, mkdir, mv, rm, tail, true, wc and grep. Then the basics plan's
# (plan-basics.md; docs/c4ix-files.md): F1's symbolic
# links, ln, readlink and realpath; F2's file times, touch (-d, -r, -t)
# and stat (-c's formats); F3's modes and owners, chmod, chown and chgrp;
# F6's FIFOs, mkfifo; F7's locks, flock; F8's /proc/N, ps, pidof, pgrep
# and pkill. Then plan-users' U4 (docs/c4ix-users.md): id, whoami, groups,
# login, adduser, deluser, addgroup, delgroup and chpasswd. Then plan-shell
# D11's (2026-12-27): timeout and seq, which scripts reach for; less, the
# pager (more is a script that runs it, src/c4bb/fs/c4ix.vfs.txt); uptime;
# reset and clear, for a terminal a program left in a mess -- reset runs
# stty sane, so stty is in too (it calls stty_main; /bin/stty stays
# C4IX's). hush has $(...),
# if, loops, case, echo, export, set, unset and test; no job control, no
# history, no functions.
set -eu
S=${1:-$HOME/bbfetch/src/busybox-1.37.0}
if [ "${SUID:-}" = 1 ]; then B=${2:-$HOME/bb-suid}; elif [ "${MMU:-}" = 1 ]; then B=${2:-$HOME/bb-mmu}; else B=${2:-$HOME/bb-nommu}; fi
mkdir -p $B
make -C $S O=$B allnoconfig > $B/config.log 2>&1
cd $B
on()  { for o in "$@"; do grep -q "^CONFIG_$o=" .config || sed -i "s/^# CONFIG_$o is not set$/CONFIG_$o=y/" .config; grep -q "^CONFIG_$o=y" .config || echo "on: no CONFIG_$o" >&2; done; }
off() { for o in "$@"; do sed -i "s/^CONFIG_$o=y$/# CONFIG_$o is not set/" .config; done; }
settle() { yes "" | make oldconfig >> config.log 2>&1 || true; }

# passwd's new hashes: SHA-256 ($5$), whose 32-bit arithmetic C4IX does at
# its word. SHA-512's 64-bit is done in software on 32-bit C4IX: a hash
# was about 2,400 M cycles against SHA-256's 400 M (cryptpw, measured
# 2026-12-06), some 20 s a login against 3 s at VirtualBox's c4pc pace
algo() { sed -i 's/^CONFIG_FEATURE_DEFAULT_PASSWD_ALGO=.*/CONFIG_FEATURE_DEFAULT_PASSWD_ALGO="sha256"/' .config; settle; }

# allnoconfig picks hush for sh's name: none, so /bin/sh stays C4IX's,
# and hush is named hush
off SH_IS_ASH SH_IS_HUSH SHELL_ASH
if [ "${SUID:-}" = 1 ]; then
  # FEATURE_SUID_CONFIG (/etc/busybox.conf) off: what is setuid is not a
  # file's to say. su's log (syslog) off: there is no daemon to take it
  on SH_IS_NONE BUSYBOX NOMMU NO_DEBUG_LIB FEATURE_BUFFERS_USE_MALLOC LONG_OPTS SHOW_USAGE FEATURE_SUID SU PASSWD
  settle
  on FEATURE_SHADOWPASSWDS
  settle
  off USE_BB_CRYPT USE_BB_CRYPT_SHA USE_BB_PWD_GRP USE_BB_SHADOW FEATURE_PASSWD_WEAK_CHECK FEATURE_SUID_CONFIG \
      FEATURE_SU_SYSLOG FEATURE_SU_CHECKS_SHELLS FEATURE_SU_BLANK_PW_NEEDS_SECURE_TTY FEATURE_SYSLOG FEATURE_PIDFILE \
      FEATURE_VERBOSE_USAGE FEATURE_COMPRESS_USAGE FEATURE_IPV6 FEATURE_UNIX_LOCAL FEATURE_INSTALLER FEATURE_UTMP
  settle
  algo
  grep "=y" .config > config.on
  echo "config: $(wc -l < config.on) options on (suid)"
  exit 0
fi
on SH_IS_NONE BUSYBOX FEATURE_INSTALLER NOMMU NO_DEBUG_LIB FEATURE_BUFFERS_USE_MALLOC \
   LONG_OPTS SHOW_USAGE \
   WGET NC TELNET HTTPD PING NSLOOKUP FTPD TCPSVD UDPSVD FTPGET FTPPUT PASSWD CRYPTPW \
   HUSH CAT CP ECHO FALSE HEAD LS MKDIR MV RM TAIL TRUE WC GREP \
   LN READLINK REALPATH TOUCH STAT CHMOD CHOWN CHGRP MKFIFO FLOCK PS PIDOF PGREP PKILL \
   ID WHOAMI GROUPS LOGIN ADDUSER DELUSER ADDGROUP DELGROUP CHPASSWD UNAME \
   TIMEOUT SEQ LESS UPTIME RESET CLEAR STTY
settle
# plan-shtools (2026-12-31, the user's three groups): pwd, kill and test
# (with [ and [[) as programs, which c4ix-sh has only as builtins that a
# program cannot run (perl's `pwd`, find -exec test, xargs kill); the
# small text and file tools; and the archives and patch a build reaches
# for. Busybox has no join or pathchk. gunzip stays C4IX's /bin/gunzip:
# Busybox's is off PATH, zcat on it (src/c4bb/fs/c4ix.vfs.txt)
on PWD KILL KILLALL TEST TEST1 TEST2 \
   DD DU CKSUM SUM MD5SUM SHA1SUM SHA256SUM SHA512SUM BASE64 NOHUP TTY YES NPROC PRINTENV WHICH TIME \
   TRUNCATE LINK UNLINK TAC REV FOLD PASTE NL EXPAND UNEXPAND SPLIT STRINGS HEXDUMP XXD WATCH CAL \
   FACTOR TSORT USLEEP LOGNAME SHUF \
   GZIP GUNZIP ZCAT BZIP2 BUNZIP2 BZCAT UNXZ XZCAT UNZIP CPIO PATCH
settle
# allnoconfig leaves every feature off: the ones worth having
on FEATURE_FANCY_PING NC_SERVER NC_EXTRA FEATURE_PS_WIDE \
   FEATURE_TELNET_TTYPE FEATURE_TELNET_WIDTH \
   FEATURE_WGET_LONG_OPTIONS FEATURE_WGET_STATUSBAR FEATURE_WGET_TIMEOUT FEATURE_WGET_AUTHENTICATION \
   FEATURE_HTTPD_RANGES FEATURE_HTTPD_ETAG FEATURE_HTTPD_LAST_MODIFIED FEATURE_HTTPD_DATE \
   FEATURE_FTPD_WRITE FEATURE_FTPD_ACCEPT_BROKEN_LIST FEATURE_FTPD_AUTHENTICATION FEATURE_SHADOWPASSWDS \
   HUSH_TICK HUSH_IF HUSH_LOOPS HUSH_CASE HUSH_ECHO HUSH_EXPORT HUSH_SET HUSH_UNSET HUSH_TEST \
   FEATURE_FANCY_ECHO FEATURE_FANCY_HEAD FEATURE_FANCY_TAIL \
   FEATURE_LS_FILETYPES FEATURE_LS_FOLLOWLINKS FEATURE_LS_RECURSIVE FEATURE_LS_SORTFILES FEATURE_LS_TIMESTAMPS \
   FEATURE_LS_USERNAME FEATURE_READLINK_FOLLOW FEATURE_TOUCH_SUSV3 FEATURE_STAT_FORMAT \
   FEATURE_ADDUSER_TO_GROUP FEATURE_DEL_USER_FROM_GROUP FEATURE_CHECK_NAMES FEATURE_NOLOGIN \
   FEATURE_LESS_FLAGS FEATURE_LESS_WINCH FEATURE_LESS_REGEXP FEATURE_LESS_RAW FEATURE_LESS_TRUNCATE \
   FEATURE_LESS_LINENUMS FEATURE_LESS_ENV FEATURE_LESS_DASHCMD
settle
# ... and plan-shtools' tools' (dd's bs= and status=, sums' -c, test's 64
# bits, du -k by default, split's sizes, gzip's -d, cpio's -o and -p,
# unzip's methods)
on FEATURE_TEST_64 FEATURE_DD_SIGNAL_HANDLING FEATURE_DD_IBS_OBS FEATURE_DD_STATUS \
   FEATURE_DU_DEFAULT_BLOCKSIZE_1K FEATURE_MD5_SHA1_SUM_CHECK FEATURE_SPLIT_FANCY \
   FEATURE_GZIP_LONG_OPTIONS FEATURE_GZIP_DECOMPRESS FEATURE_GUNZIP_LONG_OPTIONS \
   FEATURE_CPIO_O FEATURE_CPIO_P FEATURE_UNZIP_CDF FEATURE_UNZIP_BZIP2 FEATURE_UNZIP_LZMA FEATURE_UNZIP_XZ \
   FEATURE_SHOW_SCRIPT
settle
# what is left out: https, httpd's auth, Busybox's own crypt and its own
# passwd and group files (libc's are used), CGI, proxy, gzip, IPv6, the big
# nslookup, nc's 1.10 clone; hush's job control, history, functions and
# the rest; ls's colours. (ls's owner and group, FEATURE_LS_USERNAME, are
# on: without them ls -l has no such columns, and ftpd's LIST, ls -lA,
# is not the Unix listing FTP clients parse -- WinSCP showed no files)
off FEATURE_WGET_HTTPS FEATURE_WGET_OPENSSL \
    FEATURE_HTTPD_BASIC_AUTH FEATURE_HTTPD_AUTH_MD5 FEATURE_HTTPD_CGI \
    FEATURE_HTTPD_CONFIG_WITH_SCRIPT_INTERPR FEATURE_HTTPD_SET_REMOTE_PORT_TO_ENV \
    FEATURE_HTTPD_PROXY FEATURE_HTTPD_GZIP FEATURE_HTTPD_SETUID FEATURE_HTTPD_ACL_IP \
    USE_BB_CRYPT USE_BB_CRYPT_SHA USE_BB_PWD_GRP USE_BB_SHADOW FEATURE_FTPGETPUT_LONG_OPTIONS \
    FEATURE_PASSWD_WEAK_CHECK LOGIN_SCRIPTS LOGIN_SESSION_AS_CHILD FEATURE_SECURETTY FEATURE_UTMP \
    FEATURE_NSLOOKUP_BIG FEATURE_NSLOOKUP_LONG_OPTIONS \
    PING6 FEATURE_IPV6 FEATURE_UNIX_LOCAL NC_110_COMPAT FEATURE_VERBOSE_USAGE \
    FEATURE_COMPRESS_USAGE FEATURE_SUID FEATURE_SYSLOG FEATURE_PIDFILE \
    HUSH_BASH_COMPAT HUSH_BRACE_EXPANSION HUSH_LINENO_VAR HUSH_BASH_SOURCE_CURDIR \
    HUSH_INTERACTIVE HUSH_SAVEHISTORY HUSH_JOB HUSH_FUNCTIONS HUSH_LOCAL HUSH_RANDOM_SUPPORT \
    HUSH_MODE_X HUSH_PRINTF HUSH_HELP HUSH_EXPORT_N HUSH_READONLY HUSH_KILL HUSH_WAIT \
    HUSH_COMMAND HUSH_TRAP HUSH_TYPE HUSH_TIMES HUSH_READ HUSH_ULIMIT HUSH_UMASK HUSH_GETOPTS HUSH_MEMLEAK \
    FEATURE_EDITING FEATURE_TAB_COMPLETION FEATURE_SH_HISTFILESIZE \
    FEATURE_LS_COLOR FEATURE_LS_COLOR_IS_DEFAULT FEATURE_LS_WIDTH \
    FEATURE_CP_LONG_OPTIONS FEATURE_CP_REFLINK FEATURE_MKDIR_LONG_OPTIONS FEATURE_WC_LARGE \
    FEATURE_GREP_CONTEXT FEATURE_SKIP_ROOTFS FEATURE_PRESERVE_HARDLINKS
settle
algo
# adduser's numbers, Linux's: the system's own from 100, people from 1000
# (allnoconfig has 0 for each, and the first user was 1)
sed -i 's/^CONFIG_LAST_ID=.*/CONFIG_LAST_ID=60000/; s/^CONFIG_FIRST_SYSTEM_ID=.*/CONFIG_FIRST_SYSTEM_ID=100/
  s/^CONFIG_LAST_SYSTEM_ID=.*/CONFIG_LAST_SYSTEM_ID=999/' .config
# uname: in both builds (/bin/uname; configure step 4), -o saying C4IX, not
# the default GNU/Linux
sed -i 's/^CONFIG_UNAME_OSNAME=.*/CONFIG_UNAME_OSNAME="C4IX"/' .config
settle
# less's lines kept (its default): allnoconfig leaves 0, and less kept
# its first line alone, a screen of ~ under it
sed -i 's/^CONFIG_FEATURE_LESS_MAXLINES=.*/CONFIG_FEATURE_LESS_MAXLINES=9999999/' .config
settle
# large files (plan-2gb A4): libc's off_t is 64 bits at either word, and
# Busybox without LFS takes it for 32 at 32 bits (libbb.h's check)
on LFS
settle
if [ "${MMU:-}" = 1 ]; then
  off NOMMU
  settle
  # ... and, in the MMU build alone, what a ./configure script runs
  # (configure-investigation.md): ash, which forks and
  # so cannot be in the NOMMU one, and the tools autoconf's scripts call.
  # /bin/sh stays C4IX's; ash is /bin/ash, and these names are first on
  # PATH only for configure (PATH=/usr/busybox/mmu/bin:$PATH). ar makes the
  # archives (.a) a package's Makefile builds, which c99 links (cc.c)
  on ASH SED AWK TR SORT UNIQ EXPR CMP DIFF CUT BASENAME DIRNAME UNAME MKTEMP PRINTF ENV SLEEP TEE \
     FIND XARGS INSTALL OD RMDIR COMM EGREP FGREP AR
  settle
  # ash's builtins that configure leans on (printf, test, echo, command,
  # getopts, $((...)) at 64 bits), and none of its interactive side: no job
  # control, history, line editing, mail or prompt expansion; the tools'
  # options POSIX scripts use (sort -k, tr's [:classes:], find's tests)
  on FEATURE_SH_MATH FEATURE_SH_MATH_64 FEATURE_SH_EXTRA_QUIET \
     ASH_OPTIMIZE_FOR_SIZE ASH_INTERNAL_GLOB ASH_BASH_COMPAT ASH_ALIAS ASH_ECHO ASH_PRINTF ASH_TEST ASH_GETOPTS ASH_CMDCMD \
     FEATURE_AWK_LIBM FEATURE_AWK_GNU_EXTENSIONS FEATURE_TR_CLASSES FEATURE_TR_EQUIV FEATURE_SORT_BIG \
     EXPR_MATH_SUPPORT_64 FEATURE_DIFF_LONG_OPTIONS FEATURE_DIFF_DIR \
     FEATURE_FIND_PRINT0 FEATURE_FIND_MTIME FEATURE_FIND_PERM FEATURE_FIND_TYPE FEATURE_FIND_EXECUTABLE \
     FEATURE_FIND_MAXDEPTH FEATURE_FIND_NEWER FEATURE_FIND_EXEC FEATURE_FIND_EXEC_PLUS FEATURE_FIND_NOT \
     FEATURE_FIND_DEPTH FEATURE_FIND_PAREN FEATURE_FIND_SIZE FEATURE_FIND_PRUNE FEATURE_FIND_DELETE \
     FEATURE_FIND_EMPTY FEATURE_FIND_PATH FEATURE_FIND_LINKS \
     FEATURE_XARGS_SUPPORT_QUOTES FEATURE_XARGS_SUPPORT_TERMOPT FEATURE_XARGS_SUPPORT_ZERO_TERM \
     FEATURE_XARGS_SUPPORT_REPL_STR FEATURE_INSTALL_LONG_OPTIONS FEATURE_FANCY_SLEEP \
     FEATURE_AR_CREATE FEATURE_AR_LONG_FILENAMES
  settle
  off ASH_JOB_CONTROL ASH_MAIL ASH_IDLE_TIMEOUT ASH_EXPAND_PRMT ASH_HELP ASH_RANDOM_SUPPORT \
      ASH_BASH_SOURCE_CURDIR ASH_BASH_NOT_FOUND_HOOK FEATURE_SH_STANDALONE FEATURE_SH_NOFORK \
      FEATURE_SH_EMBEDDED_SCRIPTS FEATURE_EDITING FEATURE_TAB_COMPLETION FEATURE_SH_HISTFILESIZE
  settle
fi
grep "=y" .config > config.on
echo "config: $(wc -l < config.on) options on"
