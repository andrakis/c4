#!/bin/bash
# disk64.sh -- the 64-bit C4IX's disk (make .c4pc/disk64.tar; docs/c4pc-64.md).
#
# The counterpart of the C4IX part of src/c4bb/tests/build-images.sh, which
# makes the 32-bit disk with lc32: the same kernel, libraries, programs and
# desktop, compiled by lc64 (c4sc-host, c4lc compiled for the host, whose
# images are 64-bit) and linked by the 64-bit c4rlink, for the 64-bit
# machine (c4pc-host64w, c4pcw64.elf). Stage one: no games (they stay on
# the 32-bit system; the ports, ports/README.md, are here), no MMU, no accelerators; and no /build in the root
# archive, so b4ke inside makes everything the first time.
#
# The libraries twice (plan-lp64 L5, Q9): as every program here is built
# (ILP64, an int the word), in /lib and /usr/lib, and compiled -mlp64 for
# LP64 programs (a 4-byte int; c4lc -mlp64, cc -mlp64), in lp64/ beside
# each: /lib/lp64/libc.c4s, libc4ix.c4s and libarc.c4s, which the loader
# maps for an LP64 program, and /usr/lib/lp64/libc4ix.c4l and libarc.c4l,
# cc -mlp64's -l; /lib/lp64/libgui.c4s (L8b: its words long, now that
# c4cc, which builds its sources too, takes long). A port's LP64 library
# (ncurses's, plan-lp64 L8a: its c4-images.sh) is
# $OUT/c4ix-lp64-libNAME.c4s, and /lib/lp64/libNAME.c4s on the disk; a port's
# static one (zlib's, PCRE2's, glib's: L8c) is kept in $T/lib/lp64 for what
# links with it here, as its ILP64 one is in $T/lib, with libiconv's LP64 copy.
#
#   OUT=dir   where the disk is made (default .c4pc/disk64), as a folder;
#             the Makefile tars it into .c4pc/disk64.tar
#   JOBS=n    compiles at once (default 3)
set -eu
OUT=${OUT:-.c4pc/disk64}
T=.c4pc/d64                       # objects
JOBS=${JOBS:-3}
G=${IMG_G--g}
# lc64 as the Makefile has it (LC64_BIN = c4sc-host): IN OUT, flags before
LC="./c4sc-host compile -O $G"
# q CMD...: a compile or a link whose output is chatter unless it fails; then the
# lines that say why (c4sc-host writes its errors on stdout) and the script stops
q () { "$@" > $T/q.log || { echo "disk64: $1 ${@: -1} failed:"; grep -v '^;;' $T/q.log | tail -8; exit 1; }; rm -f $T/q.log; }
LINK=./c4rlink
say () { echo "disk64: $*"; }
rm -rf "$OUT" "$T"
mkdir -p "$OUT" "$T"

# compile each NAME of a list: par "FLAGS" "OBJPREFIX" "SRCDIR" names...
# (SRCDIR/NAME.c -> $T/OBJPREFIXNAME.c4o, JOBS at once)
par () {
    local flags=$1 pre=$2 dir=$3; shift 3
    printf '%s\n' "$@" | xargs -P "$JOBS" -I{} sh -c \
        "$LC $flags $dir/{}.c $T/$pre{}.c4o > $T/$pre{}.log 2>&1 || { echo 'disk64: {}.c did not compile:'; tail -5 $T/$pre{}.log; exit 1; }"
}

# ---- the kernel: make's c4ix.c4r (-D C4IX_LFS, which on this word is free)
say "the kernel (make's c4ix.c4r)"
cp c4ix.c4r "$OUT/c4ix.c4r"

# ---- the libraries -------------------------------------------------
# static, for what runs before /lib is there (splash, vfsload)
say "libraries: libc4ix and libarc, static and shared; libgui; libc"
q $LC -c -I src/c4ix/include src/c4ix/lib/libc4ix.c $T/libc4ix.c4o
q $LINK -r $T/libc4ix.c4o -o $T/libc4ix.c4l
# libarc -mfuse, as src/c4ix/lib/BUILD.B4K and build-images.sh have it:
# unpacking the root archive is a boot's one long job, and c4pc runs fused code
q $LC -mfuse -c -I src/c4ix/include src/c4ix/lib/archive.c $T/libarc.c4o
q $LINK -r $T/libarc.c4o -o $T/libarc.c4l
# shared: -fpic, loaded once for every task (c4rlink -l), as on the 32-bit disk
PIC="-fpic -c -D C4IX_SHARED -I src/c4ix/include"
q $LC $PIC src/c4ix/lib/libc4ix.c $T/s_libc4ix.c4o
q $LC $PIC src/c4ix/include/window.c $T/s_window.c4o
q $LC $PIC src/c4ix/include/wkapp.c $T/s_wkapp.c4o
q $LC $PIC src/c4ix/include/cpustat.c $T/s_cpustat.c4o
mkdir -p $T/lib
q $LINK -r $T/s_libc4ix.c4o $T/s_window.c4o $T/s_wkapp.c4o $T/s_cpustat.c4o -o $T/lib/libc4ix.c4s
q $LC $PIC -mfuse src/c4ix/lib/archive.c $T/s_arc.c4o
q $LINK -r $T/s_arc.c4o -o $T/lib/libarc.c4s
q $LC $PIC -I libjs/guest libjs/guest/gui.c $T/s_gui.c4o
q $LC $PIC -I libjs/guest libjs/guest/snd.c $T/s_snd.c4o
q $LINK -r $T/s_gui.c4o $T/s_snd.c4o -o $T/lib/libgui.c4s
par "-fno-builtin -fpic -c -I src/c4ix/libc/include -I src/c4ix/libc" libc_ src/c4ix/libc string stdlib stdio unix fp math net netdb posix wchar regcomp regexec tremem fnmatch users musl
# musl's crypt, whose escapes (\x, octal) want -conforming
q $LC -conforming -fno-builtin -fpic -c -I src/c4ix/libc/include -I src/c4ix/libc src/c4ix/libc/crypt.c $T/libc_crypt.c4o
q $LC -fpic -c src/c4ix/libc/opcodes.c $T/libc_opcodes.c4o
q $LC -fpic -c -I src/c4ix/include src/c4ix/lib/libc4ix.c $T/libc_u.c4o
$LINK -r $T/libc_string.c4o $T/libc_stdlib.c4o $T/libc_stdio.c4o $T/libc_unix.c4o \
    $T/libc_fp.c4o $T/libc_math.c4o $T/libc_net.c4o $T/libc_netdb.c4o $T/libc_posix.c4o \
    $T/libc_wchar.c4o $T/libc_regcomp.c4o $T/libc_regexec.c4o $T/libc_tremem.c4o $T/libc_fnmatch.c4o $T/libc_crypt.c4o $T/libc_users.c4o $T/libc_musl.c4o $T/libc_opcodes.c4o $T/libc_u.c4o -o $T/lib/libc.c4s > /dev/null
# libiconv, static, for what converts text (as build-images.sh's)
q $LC -conforming -fno-builtin -c -I src/c4ix/libc/include -I src/c4ix/libc src/c4ix/libc/iconv.c $T/iconv.c4o
q $LINK -r $T/iconv.c4o -o $T/lib/libiconv.c4l
for m in libc4ix libarc libgui libc; do cp $T/lib/$m.c4s "$OUT/c4ix-$m.c4s"; done

# ---- the LP64 copies (plan-lp64 L5): the same compiles with -mlp64, in
# $T/lp64 and $T/lib/lp64; the disk's c4ix-lp64-NAME.c4s are /lib/lp64's ----
say "the libraries' LP64 copies: libc4ix and libarc, static and shared; libc"
LP=-mlp64
mkdir -p $T/lp64 $T/lib/lp64
q $LC $LP -c -I src/c4ix/include src/c4ix/lib/libc4ix.c $T/lp64/libc4ix.c4o
q $LINK -r $T/lp64/libc4ix.c4o -o $T/lp64/libc4ix.c4l
q $LC $LP -mfuse -c -I src/c4ix/include src/c4ix/lib/archive.c $T/lp64/libarc.c4o
q $LINK -r $T/lp64/libarc.c4o -o $T/lp64/libarc.c4l
q $LC $LP $PIC src/c4ix/lib/libc4ix.c $T/lp64/s_libc4ix.c4o
q $LC $LP $PIC src/c4ix/include/window.c $T/lp64/s_window.c4o
q $LC $LP $PIC src/c4ix/include/wkapp.c $T/lp64/s_wkapp.c4o
q $LC $LP $PIC src/c4ix/include/cpustat.c $T/lp64/s_cpustat.c4o
q $LINK -r $T/lp64/s_libc4ix.c4o $T/lp64/s_window.c4o $T/lp64/s_wkapp.c4o $T/lp64/s_cpustat.c4o -o $T/lib/lp64/libc4ix.c4s
q $LC $LP $PIC -mfuse src/c4ix/lib/archive.c $T/lp64/s_arc.c4o
q $LINK -r $T/lp64/s_arc.c4o -o $T/lib/lp64/libarc.c4s
q $LC $LP $PIC -I libjs/guest libjs/guest/gui.c $T/lp64/s_gui.c4o
q $LC $LP $PIC -I libjs/guest libjs/guest/snd.c $T/lp64/s_snd.c4o
q $LINK -r $T/lp64/s_gui.c4o $T/lp64/s_snd.c4o -o $T/lib/lp64/libgui.c4s
par "$LP -fno-builtin -fpic -c -I src/c4ix/libc/include -I src/c4ix/libc" lp64/libc_ src/c4ix/libc string stdlib stdio unix fp math net netdb posix wchar regcomp regexec tremem fnmatch users musl
q $LC $LP -conforming -fno-builtin -fpic -c -I src/c4ix/libc/include -I src/c4ix/libc src/c4ix/libc/crypt.c $T/lp64/libc_crypt.c4o
q $LC $LP -fpic -c src/c4ix/libc/opcodes.c $T/lp64/libc_opcodes.c4o
q $LC $LP -fpic -c -I src/c4ix/include src/c4ix/lib/libc4ix.c $T/lp64/libc_u.c4o
$LINK -r $(for m in string stdlib stdio unix fp math net netdb posix wchar regcomp regexec tremem fnmatch crypt users musl opcodes u; do echo $T/lp64/libc_$m.c4o; done) \
    -o $T/lib/lp64/libc.c4s > /dev/null
for m in libc4ix libarc libgui libc; do cp $T/lib/lp64/$m.c4s "$OUT/c4ix-lp64-$m.c4s"; done
# ... and libiconv's, static, for the LP64 programs that convert text (glib's
# users: plan-lp64 L8c)
q $LC $LP -conforming -fno-builtin -c -I src/c4ix/libc/include -I src/c4ix/libc src/c4ix/libc/iconv.c $T/lp64/iconv.c4o
q $LINK -r $T/lp64/iconv.c4o -o $T/lib/lp64/libiconv.c4l

# ---- the programs (build-images.sh's C4IX_USER and C4IX_ARC_USER) ----
# (and the 32-bit disk's C4PC_IX_NEW, the Makefile's). The hypervisor's vm,
# vmd (vm under another name) and detach too: c4pcw64.elf --hv makes the
# 64-bit system the control, its guests 64-bit (test-c4pc-ce)
C4IX_USER="hello uhello echo wc cat sh ps bench cycles ls mkdir top spin pin nice fmt gui b4ke cc dmesg free mount umount df cp mkfs chmod shutdown reboot c4si setup eject hostcp ping ifconfig nc netstat httpd hload nslookup hostname date stty ftpserver sshd c4exporter ln touch sntp mkfifo fstrim c4configure vm detach console sudo session packages"
C4IX_ARC_USER="tar gunzip crc32 splash persist pkg"
# PORTS_LP64=1 (plan-lp64 L8e): LP64 too (c4lc -mlp64, their words long),
# against /lib/lp64's libc4ix, libarc and libgui; splash and vfsload, which
# carry their libraries, with the LP64 libc4ix.c4l and libarc.c4l ($T/lp64);
# their objects in $T/lp64. Not ceimport, whose fields are the machine's
# words as ints (64-bit C4IX only), nor c4sp (plan-lp64 Q5): ILP64 in either
UL=; UO=u_; ULIB=$T/lib; UST=$T
[ "${PORTS_LP64:-}" = 1 ] && { UL="-mlp64 "; UO=lp64/u_; ULIB=$T/lib/lp64; UST=$T/lp64; }
say "programs${UL:+ (LP64)}: $C4IX_USER $C4IX_ARC_USER"
par "$UL-c -D C4IX_SHARED -I src/c4ix/include" $UO src/c4ix/user $C4IX_USER $(echo $C4IX_ARC_USER | sed 's/splash//')
q $LC $UL-c -I src/c4ix/include src/c4ix/user/splash.c $T/${UO}splash.c4o
for u in $C4IX_USER; do
    if [ $u = gui ]; then libs="-l $ULIB/libgui.c4s -l $ULIB/libc4ix.c4s"; else libs="-l $ULIB/libc4ix.c4s"; fi
    $LINK $T/$UO$u.c4o $libs -o "$OUT/c4ix-$u.c4r" > /dev/null
done
for u in $C4IX_ARC_USER; do
    # splash runs while the boot unpacks the root archive, before anything
    # else may have been: it carries its libraries itself
    if [ $u = splash ]; then $LINK $T/$UO$u.c4o $UST/libarc.c4l $UST/libc4ix.c4l -o "$OUT/c4ix-$u.c4r" > /dev/null
    else $LINK $T/$UO$u.c4o -l $ULIB/libarc.c4s -l $ULIB/libc4ix.c4s -o "$OUT/c4ix-$u.c4r" > /dev/null; fi
done
# cedb, the code engine's database server (docs/codeengine.md): src/c4ix/ce's
# three modules, linked together (src/c4ix/user/BUILD.B4K)
say "cedb${UL:+ (LP64; ceimport ILP64)}"
CO=ce_; [ "${PORTS_LP64:-}" = 1 ] && CO=lp64/ce_
par "$UL-c -D C4IX_SHARED -I src/c4ix/include" $CO src/c4ix/ce ce_ces1 c4rx pgwire cepg cedb ce
par "-c -D C4IX_SHARED -I src/c4ix/include" ce_ src/c4ix/ce ceimport
q $LINK $T/${CO}ce_ces1.c4o $T/${CO}c4rx.c4o $T/${CO}pgwire.c4o $T/${CO}cepg.c4o $T/${CO}cedb.c4o -l $ULIB/libc4ix.c4s -o "$OUT/c4ix-cedb.c4r"
# ... and ce, which runs it and httpd for the page (M1.6), and the page and
# ceapi themselves, for the manifest's /var/ce (#@ce, below)
q $LINK $T/${CO}ce.c4o -l $ULIB/libc4ix.c4s -o "$OUT/c4ix-ce.c4r"
cp "$OUT/c4ix-vm.c4r" "$OUT/c4ix-vmd.c4r"
# ... and ceimport, a build's images into the store here (M2.1; libarc's CRC)
q $LINK $T/ce_ceimport.c4o -l $T/lib/libarc.c4s -l $T/lib/libc4ix.c4s -o "$OUT/c4ix-ceimport.c4r"
for f in index.html ce.js ce-lib.js ce.css; do cp src/c4ix/ce/www/$f "$OUT/c4ix-ce-$f"; done
cp src/c4ix/ce/api.lisp "$OUT/c4ix-ce-api.lisp"
# /bin/c4sp, the Lisp for C4IX itself (docs/codeengine.md M1.3): c4sp.c with
# C4IX's own files and its io:, net: and json: over libc4ix. (The 32-bit
# disk's /bin/c4sp is still the C4KE image, c4sp.c4r, in TOOLS.)
say "c4sp"
q $LC -c -D C4SP_C4IX=1 -D C4IX_SHARED -D __c4cc__=1 -D C4CC=1 -I include -I . -I src/c4ix/include src/c4sp/c4sp.c $T/u_c4sp.c4o
q $LINK $T/u_c4sp.c4o -l $T/lib/libc4ix.c4s -o "$OUT/c4ix-c4sp.c4r"
# libc's tests of who may do what: files, root's calls, descriptors
# and what a program hands the kernel (test-c4ix-perm, -priv, -fd and
# -bound run them at both sizes), and of libc itself (test-c4ix-libc64)
LIBC_TESTS="permtest privtest fdtest mmaptest pipetest sptest libctest pictest unixtest forktest regextest nettest pthreadtest randtest bttest ptytest credtest getpasstest strops"
say "libc's tests: boundtest iconvtest $LIBC_TESTS"
par "-fno-builtin -c -I src/c4ix/libc/include" t_ src/c4ix/libc/tests boundtest $LIBC_TESTS
par "-conforming -fno-builtin -c -I src/c4ix/libc/include" t_ src/c4ix/libc/tests iconvtest
q $LINK $T/t_iconvtest.c4o $T/lib/libiconv.c4l -l $T/lib/libc.c4s -o "$OUT/c4ix-iconvtest.c4r"
q $LC -c src/c4ix/libc/tests/boundops.c $T/t_boundops.c4o
q $LINK $T/t_boundtest.c4o $T/t_boundops.c4o -l $T/lib/libc.c4s -o "$OUT/c4ix-boundtest.c4r"
for u in $LIBC_TESTS; do $LINK $T/t_$u.c4o -l $T/lib/libc.c4s -o "$OUT/c4ix-$u.c4r" > /dev/null; done
# ... and three of them LP64, against /lib/lp64/libc.c4s (plan-lp64 L5):
# /bin/lp64-libctest, lp64-unixtest and lp64-nettest (test-c4ix-libc64)
LP64_TESTS="libctest unixtest nettest"
par "-mlp64 -fno-builtin -c -I src/c4ix/libc/include" lp64/t_ src/c4ix/libc/tests $LP64_TESTS
for u in $LP64_TESTS; do $LINK $T/lp64/t_$u.c4o -l $T/lib/lp64/libc.c4s -o "$OUT/c4ix-lp64-$u.c4r" > /dev/null; done
# hvweb, the hypervisor on the web (plan-hvweb W1), against libc too
say "hvweb${UL:+ (LP64)}"
python3 -I tools/hvweb-www.py $T/hvweb-www.h $(ls src/c4ix/user/hvweb/* | sort)
q $LC $UL-fno-builtin -c -I src/c4ix/libc/include -I $T src/c4ix/user/hvweb.c $T/${UO}hvweb.c4o
q $LINK $T/${UO}hvweb.c4o -l $ULIB/libc.c4s -o "$OUT/c4ix-hvweb.c4r"
# the VFS loader, static (it lays out /lib)
q $LC $UL-c -I src/c4ix/include src/c4ix/user/vfsload.c $T/${UO}vfsload.c4o
q $LINK $T/${UO}vfsload.c4o $UST/libc4ix.c4l -o "$OUT/c4ix-vfsload.c4r"

# ---- the desktop: its modules and the window kit's, linked together ----
# PORTS_LP64=1 (plan-lp64 L8d): LP64 too (c4lc -mlp64, its words long),
# against the LP64 copies of libgui, libarc and libc4ix (/lib/lp64), its
# objects in $T/lp64
DESKTOP="shell tools host term files taskmgr apps edit hl explore wall machines netmgr installer pkgq pkggui appwin"
WINKIT="draw ui wmcore dialog look95 look31 textgrid savers calc notepad clock"
DL=; DO=d_; DLIB=$T/lib
[ "${PORTS_LP64:-}" = 1 ] && { DL="-mlp64 "; DO=lp64/d_; DLIB=$T/lib/lp64; }
say "the desktop${DL:+ (LP64)}"
DFLAGS="$DL-c -D C4IX_SHARED -I src/c4ix/include -I src/c4ix/user/desktop -I src/winkit"
par "$DFLAGS" $DO src/c4ix/user/desktop $DESKTOP
par "$DFLAGS" $DO src/winkit $WINKIT
q $LC $DL-c src/c4ix/libc/fp.c $T/${DO}fp.c4o
$LINK $(for m in $DESKTOP $WINKIT fp; do echo $T/$DO$m.c4o; done) \
    -l $DLIB/libgui.c4s -l $DLIB/libarc.c4s -l $DLIB/libc4ix.c4s -o "$OUT/c4ix-desktop.c4r" > /dev/null

# ---- Busybox's network applets (docs/busybox-port.md), at 64 bits:
# compiled again only when they changed (tools/bb-build.sh), so their
# objects are kept outside $T ----
# PORTS_LP64=1 (plan-lp64 L6): Busybox, Dropbear and fetch LP64 (c4lc
# -mlp64, against /lib/lp64/libc.c4s), their objects in directories of their
# own (lp in the name), so the default's are kept; and (L8a) ncurses's
# tests, vim and btop, by their c4-images.sh, their objects in $T/lp64
PL=; PLIBC=$T/lib/libc.c4s
[ "${PORTS_LP64:-}" = 1 ] && { PL=lp; PLIBC=$T/lib/lp64/libc.c4s; }
say "Busybox's network applets${PL:+ (LP64)}"
JOBS=$JOBS G=$G tools/bb-build.sh 64 $PLIBC "$OUT/c4ix-busybox.c4r" .c4pc/bb64$PL
JOBS=$JOBS G=$G tools/bb-build.sh 64 $PLIBC "$OUT/c4ix-busybox-mmu.c4r" .c4pc/bb64$PL-mmu mmu
JOBS=$JOBS G=$G tools/bb-build.sh 64 $PLIBC "$OUT/c4ix-busybox-suid.c4r" .c4pc/bb64$PL-suid suid
# ... and /bin/doas, the setuid OpenDoas (plan-users.md U5)
JOBS=$JOBS G=$G tools/doas-build.sh 64 $T/lib/libc.c4s "$OUT" .c4pc/doas/obj64
# ... and Dropbear's dropbearmulti (docs/c4ix-ssh.md), its objects shared
# with test-dropbear's 64-bit build
say "Dropbear${PL:+ (LP64)}"
DB_LINK=dropbearmulti JOBS=$JOBS G=$G tools/db-build.sh 64 $PLIBC "$OUT" .c4pc/dropbear/obj64$PL
# ... and OpenSSH's sftp-server, Dropbear's sftp subsystem (S7)
say "sftp-server"
JOBS=$JOBS G=$G tools/sftp-build.sh 64 $T/lib/libc.c4s "$OUT/c4ix-sftp-server.c4r" .c4pc/sftp/obj64
# ... and fetch (docs/c4ix-tls.md), over libtls and BearSSL, its objects
# shared with test-tls's
say "fetch${PL:+ (LP64)}"
BR_LINK=fetch JOBS=$JOBS G=$G tools/br-build.sh 64 $PLIBC "$OUT" .c4pc/bearssl/obj64$PL

# ---- the ports (ports/README.md): each one checked out compiles and links
# its programs here, at 64 bits (ports/NAME/c4-images.sh c4ix64) ----
PORTS=$(sh tools/ports.sh)
for p in $PORTS; do . $p/c4-images.sh c4ix64; done

# ---- the toolchain: cc and b4ke (above) run c4sc and c4rlink ----
# c4sc and cpp as make builds them (cpp: src/c4cc/BUILD.B4K runs it, so
# b4ke -C /usr needs it on PATH); c4cc, c4rdump and c4rlink by the native
# c4cc as build-images.sh and src/c4cc/BUILD.B4K build them, with c4dos.h
say "the toolchain: c4sc, cpp, c4cc, c4rdump, c4rlink (64-bit images)"
for t in c4sc cpp; do
    [ "$(od -An -tu1 -j4 -N1 $t.c4r | tr -d ' ')" = 64 ] || { echo "disk64: $t.c4r is not a 64-bit image" >&2; exit 1; }
    cp $t.c4r "$OUT/$t.c4r"
done
CCSRC="include/u0.h include/c4dos.h load-c4r.c src/c4cc/c4cc.c src/c4cc/asm-c4r.c"
./c4cc -o "$OUT/c4cc.c4r" $CCSRC > /dev/null
./c4cc -o "$OUT/c4rdump.c4r" $CCSRC src/c4ke/bin/c4rdump.c > /dev/null
./c4cc -o "$OUT/c4rlink.c4r" $CCSRC src/c4ke/bin/c4rlink.c > /dev/null

# c4m as a C4IX program, as the 32-bit disk has it, and C4KE for it to boot
q $LC -P -I src/c4ix/include -I include -I . -D C4CC=1 -D __c4cc__=1 c4m.c "$OUT/c4ix-c4m.c4r"
cp c4ke.c4r "$OUT/c4ke.c4r"

# ---- the manifest: the 32-bit disk's, less what this disk has not ----
say "the manifest (c4ix.vfs.txt)"
# the ports' LP64 libraries (above): /lib/lp64/libNAME.c4s each
LP64_PORTLIBS=$(cd "$OUT" && ls c4ix-lp64-lib*.c4s | sed 's/^c4ix-lp64-//; s/\.c4s$//' | grep -vx 'libc\|libc4ix\|libarc\|libgui' |
    sed 's|.*|\\n\\t\\t\\t&.c4s: c4ix-lp64-&.c4s|' | tr -d '\n')
sed -e 's/^BIN_ALL = .*/BIN_ALL = '"$(echo $C4IX_USER $C4IX_ARC_USER vmd cedb ce ceimport c4sp desktop c4m busybox busybox-mmu dropbearmulti sftp-server fetch hvweb | tr -s ' ')"'/' \
    -e 's/^TOOLS = .*/TOOLS = c4cc c4rlink c4rdump cpp c4sc/' \
    -e 's|^\t\tlibgui.c4s: c4ix-libgui.c4s$|&\n\t\t# the LP64 copies (plan-lp64 L5): what an LP64 program loads\n\t\tlp64/:\n\t\t\tlibc4ix.c4s: c4ix-lp64-libc4ix.c4s\n\t\t\tlibc.c4s: c4ix-lp64-libc.c4s\n\t\t\tlibarc.c4s: c4ix-lp64-libarc.c4s\n\t\t\tlibgui.c4s: c4ix-lp64-libgui.c4s'"$LP64_PORTLIBS"'|' \
    -e 's|^\t\tgetpasstest: c4ix-getpasstest.c4r$|&\n\t\tlp64-libctest: c4ix-lp64-libctest.c4r\n\t\tlp64-unixtest: c4ix-lp64-unixtest.c4r\n\t\tlp64-nettest: c4ix-lp64-nettest.c4r|' \
    -e 's|^\t#@ce$|\tvar/:\n\t\tce/:\n\t\t\twww/:\n\t\t\t\tindex.html: c4ix-ce-index.html\n\t\t\t\tce.js: c4ix-ce-ce.js\n\t\t\t\tce-lib.js: c4ix-ce-ce-lib.js\n\t\t\t\tce.css: c4ix-ce-ce.css\n\t\t\tlib/:\n\t\t\t\tapi.lisp: c4ix-ce-api.lisp|' \
    src/c4bb/fs/c4ix.vfs.txt > $T/c4ix.vfs.in
# ... and, ILP64 (the default), without the Busybox applets that are wrong
# where int is a word (src/c4pc/busybox-ilp64-off.txt): their names out of
# USR_BIN and BUSYBOX
if [ "${PORTS_LP64:-}" != 1 ]; then
    for w in $(grep -v '^#' src/c4pc/busybox-ilp64-off.txt); do
        sed -i -e "/^\(USR_BIN\|BUSYBOX\) = /s/ $w\( \|\$\)/\1/" $T/c4ix.vfs.in
    done
fi
C4IX_WORD=64 python3 -I src/c4bb/tests/vfs-games.py $T/c4ix.vfs.in "$OUT/c4ix.vfs.txt" \
    $(for p in $PORTS; do if ls "$OUT"/c4ix-$(basename $p)*.c4r > /dev/null 2>&1; then echo $p; fi; done)
# ... and far enough from vfsload's MAX_ENTRIES (tools/vfs-count.py)
python3 -I tools/vfs-count.py "$OUT/c4ix.vfs.txt" src/c4ix/user/vfsload.c
# the installer's GRUB entries (/usr/share/install/versions.txt: plan-installer.md)
cp src/c4pc/pc/versions.txt "$OUT/c4ix-versions.txt"
# the boot logo and the desktop's picture, 4:3 and 16:9, and the hypervisor's
# control C4IX's own (wall.c wall_pick; c4ix.vfs.txt's /usr/share/splash),
# all four as build-images.sh puts them on the 32-bit disk: with the first
# alone the control showed C4IX's picture (Cyron, 2026-12-27)
cp src/c4ix/art/c4ix.c4p.gz "$OUT/c4ix-splash.c4p.gz"
cp src/c4ix/art/c4ix-wide.c4p.gz "$OUT/c4ix-splash-wide.c4p.gz"
cp src/c4ix/art/hv.c4p.gz "$OUT/c4ix-splash-hv.c4p.gz"
cp src/c4ix/art/hv-wide.c4p.gz "$OUT/c4ix-splash-hv-wide.c4p.gz"
cp src/c4ix/include/window.h "$OUT/c4ix-window.h"
cp src/c4ix/include/wkapp.h "$OUT/c4ix-wkapp.h"
cp src/c4ix/misc/config.guess "$OUT/c4ix-config.guess"
cp src/c4ix/misc/config.sub "$OUT/c4ix-config.sub"
cp src/c4ix/misc/config.site "$OUT/c4ix-config.site"
cp src/c4ix/misc/more "$OUT/c4ix-more"
cp src/c4ix/include/c4ix_user.h "$OUT/c4ix_user.h"
cp src/c4ix/c4ix.h "$OUT/c4ix.h"
cp src/c4ix/include/c4ix_accel.h "$OUT/c4ix_accel.h"
for n in $C4IX_USER $C4IX_ARC_USER; do cp src/c4ix/user/$n.c "$OUT/c4ix-$n.c"; done
cat src/winkit/winkit.h src/winkit/wkwin.h src/winkit/textgrid.h src/c4ix/user/desktop/desktop.h \
    src/c4ix/user/desktop/*.c src/winkit/*.c > "$OUT/c4ix-desktop.c"
for f in README.txt hello.c bounce.c mouselock.c appdemo.c; do cp src/c4ix/examples/$f "$OUT/c4ix-examples-$f"; done

# ---- the root archive: /usr, the repo as git has it, and the 64-bit
# libraries in /usr/lib (build-images.sh's, without /build) ----
say "the root archive, c4ix-root.tgz"
ROOT=$T/root
mkdir -p $ROOT/usr/lib $ROOT/usr/include
if git rev-parse --git-dir > /dev/null 2>&1; then
    git ls-files -- src docs include libjs README.md LICENSE Makefile BUILD.B4K INSTALL.B4K c4.c c4m.c c4m_float.c c4l.c load-c4r.c |
        grep -v '^src/c4bb/images/\|^src/c4or1k/images/\|^libjs/vendor/' |
        while read -r f; do
            [ -f "$f" ] && grep -Iq . "$f" 2>/dev/null || continue
            mkdir -p "$ROOT/usr/$(dirname "$f")"
            cp "$f" "$ROOT/usr/$f"
        done
fi
cp $T/libc4ix.c4l $ROOT/usr/lib/libc4ix.c4l
cp $T/libarc.c4l $ROOT/usr/lib/libarc.c4l
# ... and their LP64 copies, cc -mlp64's (plan-lp64 L5)
mkdir -p $ROOT/usr/lib/lp64
cp $T/lp64/libc4ix.c4l $ROOT/usr/lib/lp64/libc4ix.c4l
cp $T/lp64/libarc.c4l $ROOT/usr/lib/lp64/libarc.c4l
cp src/c4ix/include/*.h src/c4ix/include/*.c libjs/guest/gui.h libjs/guest/gui.c libjs/guest/snd.h libjs/guest/snd.c $ROOT/usr/include/
mkdir -p $ROOT/usr/include/libc
cp -r src/c4ix/libc/include/. $ROOT/usr/include/libc/
# ... and the ports' (PORT/c4/headers.txt), as build-images.sh's
sh tools/port-headers.sh $ROOT/usr/include/libc $PORTS
# The image's date (image-date.sh): when what this archive holds last
# changed. Its files carry it (tar's mtimes, which persist's unpack sets),
# and vfsload gives c4ix-root.tgz.date to the kernel (SYS_CLOCK 3), which
# dates the system's lazy files by it: they have no time of their own.
IMAGE_DATE=$(bash src/c4bb/tests/image-date.sh)
# c4ix-root.tgz the minimal part of the tree: what cc needs, README,
# LICENSE and the examples; and c4ix-dev.tar, for init --dev, the rest a
# boot of this disk has not: all of /usr, as a plain tar whose files are
# read from their spans of it, not unpacked (build-images.sh's two;
# plan-devarch). This disk has no lazy usr/ and no /build.
tar --format=ustar --sort=name --mtime=@$IMAGE_DATE --owner=0 --group=0 --numeric-owner -C $ROOT -cf "$OUT/c4ix-dev.tar" usr
rm -f "$OUT/c4ix-dev.tgz" "$OUT/c4ix-dev.tgz.id" "$OUT/c4ix-dev.tgz.date"
MINDIRS=usr
MINALL="usr/include usr/lib"
for m in usr/README.md usr/LICENSE; do [ -f $ROOT/$m ] && MINALL="$MINALL $m"; done
[ -d $ROOT/usr/src/c4ix/examples ] && { MINDIRS="$MINDIRS usr/src usr/src/c4ix"; MINALL="$MINALL usr/src/c4ix/examples"; }
tar --format=ustar --sort=name --mtime=@$IMAGE_DATE --owner=0 --group=0 --numeric-owner \
    -C $ROOT -cf - --no-recursion $MINDIRS --recursion $MINALL | gzip -9n > "$OUT/c4ix-root.tgz"
for a in c4ix-root; do
    echo $IMAGE_DATE > "$OUT/$a.tgz.date"
    # "DIGEST CRC TARSIZE", as build-images.sh writes it
    echo "$(sha256sum "$OUT/$a.tgz" | cut -c1-16) $(python3 -I -c 'import sys, gzip, zlib; print("%08x" % zlib.crc32(gzip.open(sys.argv[1]).read()))' "$OUT/$a.tgz") $(gzip -dc "$OUT/$a.tgz" | wc -c)" > "$OUT/$a.tgz.id"
done
# what a boot of this disk is made of, as packages (pkg.c, provided;
# build-images.sh's): not src, whose files this disk has not as lazy ones
{ echo "# c4ix-provides.txt: the packages a boot of this disk is made of (pkg.c, provided)"
  awk '/^name: /{print $2}' "$OUT/c4ix-components.txt" | grep -vx 'build\|src'; } > "$OUT/c4ix-provides.txt"
rm -rf $ROOT

# ---- the host directories' listings, and the sizes (build-images.sh's):
# c4ix.sizes makes each file a lazy RAM file vfsload need not copy, and
# says the root archive is here
HOSTDIRS=$(grep -o 'hostdir([^)]*)' "$OUT/c4ix.vfs.txt" | sed 's/^hostdir(//; s/)$//' | sort -u)
python3 -I src/c4bb/tests/host-dirs.py "$OUT" $HOSTDIRS > /dev/null
(cd "$OUT" && find . -type f -not -name c4ix.sizes -printf '%s %P\n' | sort -k2) > $T/sizes
awk -v pfx="$HOSTDIRS" 'BEGIN { n = split(pfx, p, " ") }
    { name = substr($0, index($0, " ") + 1)
      for (i = 1; i <= n; i++) if (name == p[i] ".c4ix-dir") { print; next }   # one PREFIX in another too: ports/nano/syntax/
      for (i = 1; i <= n; i++) if (index(name, p[i]) == 1) next; print }' $T/sizes > "$OUT/c4ix.sizes"
say "done: $(ls "$OUT" | wc -l) files, $(du -sk "$OUT" | cut -f1) KB in $OUT"
