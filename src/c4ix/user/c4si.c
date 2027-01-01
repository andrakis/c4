// C4IX userland: c4si, the C4 System Installer -- C4IX onto a PC's disk,
// to boot from it. (It was /bin/install until 2026-12-20; that name is
// Busybox's install now, which copies files and sets their modes, as on
// Linux: c4ix.vfs.txt.)
//
//   c4si [-y] [-h] [-n nat|bridged] [-m short|all] [-s 0|256|512] [hdN]
//                         hd0 by default; -y does not ask first; -h boots
//                         the C4PC hypervisor first (it does when c4si
//                         runs in the hypervisor's control C4IX); -n its
//                         network: NAT (the control and the machines
//                         behind its router) or bridged (the control on
//                         the LAN), as the control runs now if not said; -m the
//                         GRUB menu: short (the default) is the entry it
//                         starts and the recovery entry, all is every
//                         entry offered (as the menus before 2026-12-20)
//   c4si ... --all-words  (with -h, or in the hypervisor) the hypervisor's
//                         systems of every word it runs onto the disk's
//                         /vm/images (vm images --all-words: c4pcw64.elf's
//                         32-bit ones too, grin and the games), not its own
//                         word's alone: for a disk that will have no CD
//   c4si -u [-y] [-h] [-m short|all] [hdN]
//                         upgrade: a disk c4si made before brought up
//                         to this system, nothing erased (below); its
//                         menu's entries kept (-m: made anew)
//   c4si -a ANSWERS [--progress] [--dry-run]
//                         as ANSWERS says, asking nothing: the installers'
//                         way (the text one and the desktop's run this),
//                         and the tests'
//   c4si --probe          what is here to install onto and from: the disks,
//                         the system, the components and versions, a line
//                         each ("@disk ...": below)
//   c4si --probe-source net|both [--repo URL] [--ca FILE]
//                         the network check before packages come from the
//                         internet repository (below, "Sources"): @net lines,
//                         then the components' sizes from there
//
// The engine of both installers (plan-installer.md): they
// ask, write an answers file, and run c4si -a FILE --progress, drawing
// what it says. Everything it does to a disk is here, and only here.
//
// ANSWERS: key=value lines, # a comment:
//   mode=install|upgrade|reinstall   install and reinstall erase the disk
//   disk=hdN                          the disk; disk_sectors= and disk_model=
//                                     (as --probe said them) must still be so
//   swap=0|256|512                    the swap partition's MB (install)
//   components=NAME...                what to install (or "all"): base and
//                                     what they depend on come too
//   services=NAME...                  servers on at boot: sshd c4exporter
//                                     ftpserver httpd ce
//   versions=ID...                    the GRUB menu's entries, in order;
//                                     one of the other word's puts that
//                                     system beside this one (partition 3)
//   menu=short|all                   without versions=: short, the one it
//                                     starts and the recovery entry (the
//                                     default); all, every one offered
//   default=ID                        the one it starts
//   net=nat|bridged                   without default=: the hypervisor's
//                                     entry it starts, NAT or bridged (-n)
//   screen=WxH  timeout=S  hostname=NAME  eject=0|1
//   source=cd|net|both|copy           where the components come from (below)
//   repo=URL                          the internet repository (source=net,
//                                     both): https://pkgs.jaithe.dev/ unless said;
//                                     http://pkgs.jaithe.dev/ makes the disk's
//                                     public line plain http (any source)
//   ca=FILE                           its certificate leads to a root in FILE
//                                     (a LAN repository with a CA of its own)
// Components and versions are the system's own lists, in /usr/share/install
// (components.txt, versions.txt: docs/c4ix-install.md).
//
// --progress: lines for a front end, each starting with @:
//   @step NAME TEXT           a stage begins (prepare, copy, configure, finish)
//   @comp NAME KB             the copy reaches a component
//   @progress KB_DONE KB_ALL FILES PATH
//   @warn TEXT                something left out, the install going on
//   @done KB FILES DISK       finished
//   @error TEXT               stopped: the disk is as TEXT says
// --probe prints @pkgs (1: the components come from the CD's packages), @word, @lm, @hv, @bridged (the control on the LAN), @guest, @cd, then a line a disk:
//   @disk NAME SECTORS FLAGS SYSTEM MODEL...
// FLAGS a comma list of rw/ro, busy (mounted), store (persist's, given up
// when installed onto), parts=N; SYSTEM none, c4ix32, c4ix64 or other (a
// partition table c4si did not make); MODEL the rest of the line. Then
// @comp NAME KB FILES and @version ID OK (0: needs long mode, not here);
// then, where the other word's system can go beside (two systems), @other
// WORD KB (its base's KB) and its @version lines. --dry-run's @plan line
// ends "p3 MB kb3 KB word3 WORD" with two. After a C4IX disk's @disk line, its /etc/install.conf, where it has one:
// "@had NAME KEY=VALUE" a line (setup offers an upgrade with them).
//
// c4si -u (docs/c4ix-install.md, "Upgrading"): no partitioning, no
// mkfs. Every file of the running system is written over the disk's of
// the same path, but what is the person's: /home's, /root's, /etc/rc,
// /etc/hostname, /etc/passwd, /etc/shadow, /etc/pkg.conf (its public line
// as pkg repo left it) and the SSH host key are kept as
// they are, only those the disk has not are added. Nothing on the disk is
// deleted, so what the system does not ship stays as it was -- the games'
// settings and saved games, the desktop's /etc/desktop.cfg, the Machines'
// machines in /vm. GRUB's two images and /boot are the new ones; the
// partition table, its swap partition and the disk's signature are as they
// were. The menu keeps the disk's default.
//
// The components are the CD's packages (/pkgs, its INDEX signed:
// docs/c4ix-packages.md) where the boot disc has one for each: pkg -R puts
// them on the disk, and then what the running system has and no package
// does, the person's files among it, is copied over them. Without them (a
// hypervisor's guest has no CD; --copy, or source=copy in the answers)
// every file is copied from the running system, as before there were
// packages. remove=LIST in an upgrade's answers takes components off the
// disk, with the packages only.
//
// Sources (plan-installer.md 2.9). source=cd, the default, is
// the CD's packages. source=net is the internet repository's (repo=, its
// INDEX signed and checked: pkg's https by /bin/fetch, docs/c4ix-tls.md),
// and source=both the CD's and the repository's, the newer of each
// package (pkg picks it: the CD's where they are the same). A package
// fetched comes into /var/cache/pkg on the disk and goes once it is
// installed. Where the newer kernel package comes from the repository, the
// /boot files it put there stay (c4pc and the kernel the CD has are older).
// The disk's /etc/pkg.conf then asks the repository first (@repo URL), the
// CD's line and the public repository's (where repo= is another) kept. --probe-source is the check a front end runs first: the
// network card and its address (DHCP's), the repository answering, its
// INDEX's signature good. It says, a line each:
//   @net card 0|1             a network card, up
//   @net addr IP GATEWAY      its address (0.0.0.0: none yet)
//   @net index N URL          the repository's INDEX: N packages for this word
//   @net newer M              source=both: M of them newer than the CD's (the
//                             ones that come from the repository)
//   @net ok                   all good; or @net error TEXT, why not (pkg's
//                             reason: no route, a refused certificate and
//                             why, a signature that is not good ...)
// and after @net ok the components' sizes from that source (@pkgs, @comp).
//
// Each file, and each directory, has the mode, owner, group and time it has
// in the running system (like): /etc/shadow 0600, /root 0700. A symbolic
// link is made again, holding the same path, and a FIFO too. On an upgrade
// what is kept or was there keeps its own mode too, but a default one
// (0644, 0755: a disk from before modes were kept) becomes the system's.
//
// On c4pc's hypervisor (docs/c4pc-hypervisor.md), from its control C4IX
// (VM 0): the disk's menu starts the hypervisor's entry by default, and
// the systems vm create makes machines of are copied onto it too
// (vm images, into its /vm/images). In a guest: no GRUB (the hypervisor
// starts a guest's kernel itself), no CD, no swap. Put on the machine's
// own disk (hd0), at its end c4si asks the hypervisor (BOOTDEV, 36: the
// asker's own, nothing else) that the machine boot from it with --root
// hd0p1 from its next start, which the control's vm.cfg then says too (an
// older c4pc: the control's Machines, its Options, Boots from: disk, by
// hand). --progress says which: @boots disk, ask (by hand) or other (not
// its own disk). And as a guest has no CD unless one is given it, the
// disk's /etc/pkg.conf asks the public repository first
// (https://pkgs.jaithe.dev/), the CD's line kept only where this machine
// has the CD.
//
// Every disk's /etc/pkg.conf (since 2026-12-26, the user: "default to the
// HTTPS source, and allow users to drop it back to HTTP if they need the
// performance") asks the public repository, https://pkgs.jaithe.dev/,
// after the CD (a guest's: first, above), so that pkg upgrade finds what
// is newer over the internet; repo=http://pkgs.jaithe.dev/ in the answers
// makes it plain http, and pkg repo --http, --https or --off changes it
// later. A pkg.conf that names an internet repository already, or whose
// public line pkg repo --off took out, is left as it is, but for the
// public repository's http:// line c4si wrote before 2026-12-23, which is
// made https:// unless pkg repo --http chose it (the user: "move it over
// to https"; Lodestar still answers http, with no redirect). --progress:
// @repo URL where that line is the first, @repo-after URL where the CD's
// comes before it.
//
// What is on the disk now is ERASED by an install: c4si says so, with
// the disk's size, and goes on only when "yes" is typed (or the answers
// say it). Then the disk holds the system that is running -- the 32-bit
// one or the 64-bit one -- laid out to boot without the disc:
//
//   sector 0        GRUB's boot.img and a partition table
//   1 to 2047       GRUB's core.img
//   hdNp1, 0x83     ext2, "C4IX": the system's /, the components chosen,
//                   and /boot: c4pc and the kernel, grub/grub.cfg. Booted
//                   with --root UUID=its uuid: nothing unpacked, every
//                   change kept, whichever number the disk has then
//   hdNp2, 0x82     swap, where there is room for it
//   hdNp4, 0xEF     an EFI system partition, 2 MB at the disk's end: the
//                   boot disc's /boot/efi.img (FAT: GRUB's x86_64-efi build,
//                   /EFI/BOOT/BOOTX64.EFI), which finds partition 1's
//                   /boot/grub/grub-efi.cfg (grub.cfg with multiboot2 and
//                   module2), so the disk boots by UEFI too (Hyper-V's
//                   Generation 2); where the disc has the image, and not
//                   for a hypervisor's guest (no GRUB at all)
//   hdNp3, 0x83     ext2, "C4IX64" (or "C4IX32"): the other word's system,
//                   where versions= names any of its versions (two
//                   systems, plan-installer.md I6): its packages for the
//                   components chosen (pkg -R /mnt/other --arch), its
//                   /boot, and partition 1's /etc/hostname, passwd,
//                   shadow, group, rc, pkg.conf and install.conf (whose
//                   other= says it is there). Its share of the room is as
//                   its packages are of both systems'. GRUB's one menu,
//                   partition 1's, has both systems' entries, the other's
//                   booting (hd0,msdos3)/boot/... with --root its uuid; an
//                   upgrade upgrades both. --probe says @other WORD KB and
//                   the other word's @version lines where it can go there
//                   (a PC's disk, the packages having its base, long mode
//                   for the 64-bit one)
//
// Only the disk chosen is written: every write goes through one function
// that refuses another (blkio), and mkfs and mount are its partitions 1
// and 3.
//
// c4pc and the kernel come from c4pc's boot disc (the CD with volume id
// C4PC), mounted at /mnt/c4pc if it is not already. GRUB's two images are
// its /boot/grub/c4pc-boot.img and c4pc-core.img (Makefile, c4pc.iso).

#include "c4ix_user.h"
#include "hvcall.h"

enum { C4I_MMU = 0x80000, C4I_HV = 0x400000, C4I_HVG = 0x800000, C4I_LM = 0x8000000, DISK_COUNT = 0x188, DISK_EJECT = 0x190 };
enum { SYS_MOUNT = 248, SYS_UMOUNT = 249, SYS_MKFS = 250, SYS_STATFS = 251, SYS_SYNC = 252, SYS_CHMOD = 253, SYS_BLKIO = 255 };
enum { RUN = 64, BUFSZ = 262144, CORE_MAX = 2047 * 512, PATHW = C4IX_PATH_MAX, START = 2048, NAMEW = UNAME_BUF };
enum { MAXC = 48, MAXV = 24, MAXAPP = 256, COMPTXT = 32768, VERTXT = 16384, CFGMAX = 24576, RECMAX = 2097152 };
enum { M_INSTALL = 0, M_UPGRADE = 1, M_REINSTALL = 2 };

static char buf[BUFSZ];
static char core[CORE_MAX];
static char text[16384];
static char line[PATHW];
static char src[PATHW];
static int n_files, n_dirs, n_bad, kb_done, kb_all, kb_said, files_all;
static int kb_pre, kb_post;            // pkg's progress: KB done before it, and to come after (two systems)
static int upgrade, n_kept;            // install -u; files the disk had already and kept
static char mbr[512];                  // -u: the disk's sector 0, its table kept
static char boot_done[2048];           // the /boot files copied: "NAME\n" each
static int progress, dry, answered;    // --progress, --dry-run, -a
static int target = 0 - 1;             // the one disk written (blkio)
static int word;                       // 32 or 64: the running system's
// two systems on one disk (I6, plan-installer.md): the other
// word's (OW) beside this one, on partition 3, where versions= names any
// of its versions. IWORD: the word whose packages the INDEX is read for
// (the other's while partition 3 is filled); KB_TWO its packages' KB
static int two, ow, iword, kb_two, p3len;
static char root3[64], dev3[8];        // partition 3's --root: UUID=..., or hdNp3
static int p3start;                    // its first sector
static char *iroot = "/mnt/install";   // where pkg, /boot's files and the records go (/mnt/other: partition 3)

static int ksys(int num, long a, long b, long c) { return __c4_opcode(c, b, a, num); }
// COUNT sectors (to 64) at LBA of device DEV, from (WRITE) or into BUF.
// A write to any disk but the one chosen (TARGET) is refused: the safety
// every other part of c4si leans on
// the EFI system partition (partition 4): where it starts, 0 none
enum { ESP_MIN = 4096 };
static int esp_at;
static char esp_path[PATHW];
// where the system's partitions must end on a disk of SECTORS: before the
// EFI system partition, where there is one (the disc's /boot/efi.img; a
// guest has none). Sets esp_at
static int parts_end(int sectors, int guest) {
    int size;
    esp_at = 0;
    ustrcpy(esp_path, src); ustrcat(esp_path, "/boot/efi.img");
    if (guest || !is_file(esp_path, &size) || size <= 0 || size > (ESP_MIN - 1) * 512) return sectors;
    esp_at = (sectors - ESP_MIN) / 2048 * 2048;
    return esp_at;
}
static int blkio(int dev, int lba, int count, char *b, int write) {
    if (write && dev != target) { ufprintf(STDERR, "c4si: refused: a write to disk %d, not the one chosen\n", dev); return 0 - 1; }
    if (write && dry) return 0;
    return ksys(SYS_BLKIO, dev + (write ? 256 : 0) + (count - 1) * 65536, lba, (long)b);
}
static void put32(char *p, int v) { p[0] = v & 255; p[1] = (v >> 8) & 255; p[2] = (v >> 16) & 255; p[3] = (v >> 24) & 255; }
static int get32(char *p) { return (p[0] & 255) + (p[1] & 255) * 256 + (p[2] & 255) * 65536 + (p[3] & 255) * 16777216; }
// DIR/NAME into TO (a path's room): TO
static char *join(char *to, char *dir, char *name) { upathjoin(to, PATHW, dir, name); return to; }
// S into TO, MAX bytes at most with its end: TO
static char *cpy_to(char *to, char *s, int max) { int k; k = 0; while (s[k] && k < max - 1) { to[k] = s[k]; ++k; } to[k] = 0; return to; }

// ---- what a front end reads (--progress) ----
static void step(char *name, char *what) {
    if (progress) uprintf("@step %s %s\n", name, what);
    else uprintf("c4si: %s\n", what);
}
static void warn(char *what) {
    if (progress) uprintf("@warn %s\n", what);
    ufprintf(STDERR, "c4si: %s\n", what);
    ++n_bad;
}
static int fail(char *what) {
    if (progress) uprintf("@error %s\n", what);
    ufprintf(STDERR, "c4si: %s\n", what);
    return 1;
}

// ---- the disks ----
// a disk's sectors and read-only flag, from /proc/disks ("hd0 SECTORS rw"):
// the sectors, or -1 if there is no such disk
static int disk_size(char *name, int *ro) {
    char *p, *w;
    int n;
    if (uslurp("/proc/disks", text, 16384) < 0) return 0 - 1;
    p = text;
    while (*p) {
        w = p; while (*p && *p != ' ') ++p; if (*p) { *p = 0; ++p; }
        n = uatoi(p);
        while (*p && *p != ' ') ++p; if (*p) ++p;
        *ro = *p == 'r' && p[1] == 'o';
        while (*p && *p != 10) ++p; if (*p) ++p;
        if (!ustrcmp(w, name)) return n;
    }
    return 0 - 1;
}
// what disk NAME is (/proc/diskinfo: "hd0 primary master, QEMU HARDDISK")
// into OUT (64 bytes): "" where it does not say
static void disk_model(char *name, char *out) {
    char t[2048], *p;
    int k, n;
    out[0] = 0;
    if ((n = uslurp("/proc/diskinfo", t, 2047)) < 0) return;
    t[n] = 0;
    p = t;
    while (*p) {
        k = 0;
        while (name[k] && p[k] == name[k]) ++k;
        if (!name[k] && p[k] == ' ') {
            p = p + k + 1; k = 0;
            while (*p && *p != 10 && k < 63) { out[k] = *p; ++k; ++p; }
            out[k] = 0;
            return;
        }
        while (*p && *p != 10) ++p; if (*p) ++p;
    }
}
// is anything of disk NAME mounted (/proc/mounts: "hd0p1 /home ext2 rw")
static int disk_busy(char *name) {
    char t[4096], *p, *w;
    int k, n;
    if ((n = uslurp("/proc/mounts", t, 4095)) < 0) return 0;
    t[n] = 0;
    p = t;
    while (*p) {
        w = p;
        k = 0;
        while (name[k] && w[k] == name[k]) ++k;
        if (!name[k] && (w[k] == ' ' || w[k] == 'p')) return 1;
        while (*p && *p != 10) ++p; if (*p) ++p;
    }
    return 0;
}
// disk NAME's partitions (/proc/disks' "hd0p1 SECTORS rw START TYPE"):
// how many, and partition 1's type in *T1 (0 if none)
static int disk_parts(char *name, int *t1) {
    char t[4096], *p, *w;
    int k, n, c;
    *t1 = 0; c = 0;
    if ((n = uslurp("/proc/disks", t, 4095)) < 0) return 0;
    t[n] = 0;
    p = t;
    while (*p) {
        w = p;
        k = 0;
        while (name[k] && w[k] == name[k]) ++k;
        if (!name[k] && w[k] == 'p') {
            ++c;
            if (w[k + 1] == '1') {
                // the fifth word, its type
                n = 0;
                while (*p && *p != 10 && n < 4) { if (*p == ' ') ++n; ++p; }
                *t1 = uatoi(p);
            }
        }
        while (*p && *p != 10) ++p; if (*p) ++p;
    }
    return c;
}
// drive 1 is persist's store, on a disk c4pc keeps for it (its
// N:.c4pc-drive says "kind store"): that disk's MB, or 0
static int store_mb() {
    char *p;
    if (uslurp("1:.c4pc-drive", text, 4096) < 0) return 0;
    p = text;
    while (*p) {
        if (!ustrncmp(p, "kind ", 5) && ustrncmp(p + 5, "store", 5)) return 0;
        if (!ustrncmp(p, "size ", 5)) return uatoi(p + 5) / 1024;
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return 0;
}
static int ndisks() {
    int n, k, ro;
    char nm[8];
    n = 0; k = 0;
    while (k < 8) { nm[0] = 'h'; nm[1] = 'd'; nm[2] = '0' + k; nm[3] = 0; if (disk_size(nm, &ro) >= 0) n = k + 1; ++k; }
    return n;
}

// is the line at P (to a newline or the end) WANT
static int line_is(char *p, char *want) {
    while (*want && *p == *want) { ++p; ++want; }
    return !*want && (*p == 10 || *p == 13 || !*p);
}
static int is_file(char *path, int *size) {
    long st[4];
    if (ustat(path, st) < 0 || st[0] != 2) return 0;
    *size = st[1];
    return 1;
}
static int is_dir(char *path) {
    long st[4];
    return ustat(path, st) >= 0 && st[0] == 1;
}
static int run(char *path, int argc, char **av) {
    int id;
    if ((id = spawn(path, argc, av)) < 0) return 0 - 1;
    return uwait(id);
}

// ---- the system's lists (/usr/share/install: docs/c4ix-install.md) ----
static char comptxt[COMPTXT], vertxt[VERTXT];
static int ncomp, cbase = 0 - 1;
static char *c_name[MAXC], *c_group[MAXC], *c_summary[MAXC], *c_required[MAXC], *c_default[MAXC];
static char *c_depends[MAXC], *c_service[MAXC], *c_paths[MAXC], *c_package[MAXC], *c_hidden[MAXC];
static int c_sel[MAXC], c_kb[MAXC], c_files[MAXC], c_svc[MAXC];
static int c_nopkg[MAXC];               // hidden by use_packages: the source has not its package
static int napp;
static char *app_line[MAXAPP];
static int app_comp[MAXAPP];
static int nver;
static char *v_id[MAXV], *v_title[MAXV], *v_word[MAXV], *v_machine[MAXV], *v_longmode[MAXV];
static char *v_screen[MAXV], *v_args[MAXV], *v_module[MAXV], *v_offer[MAXV], *v_hv[MAXV], *v_bridged[MAXV];
static char *v_recovery[MAXV];
static int v_order[MAXV], nchosen, vdef = 0 - 1;

static void assign(int kind, char *k, char *v) {
    int i;
    if (kind == 0) {
        i = ncomp - 1;
        if (!ustrcmp(k, "name")) c_name[i] = v;
        else if (!ustrcmp(k, "group")) c_group[i] = v;
        else if (!ustrcmp(k, "summary")) c_summary[i] = v;
        else if (!ustrcmp(k, "required")) c_required[i] = v;
        else if (!ustrcmp(k, "default")) c_default[i] = v;
        else if (!ustrcmp(k, "depends")) c_depends[i] = v;
        else if (!ustrcmp(k, "service")) c_service[i] = v;
        else if (!ustrcmp(k, "paths")) c_paths[i] = v;
        else if (!ustrcmp(k, "package")) c_package[i] = v;
        else if (!ustrcmp(k, "hidden")) c_hidden[i] = v;
        else if (!ustrcmp(k, "app") && napp < MAXAPP) { app_line[napp] = v; app_comp[napp] = i; ++napp; }
    } else {
        i = nver - 1;
        if (!ustrcmp(k, "id")) v_id[i] = v;
        else if (!ustrcmp(k, "title")) v_title[i] = v;
        else if (!ustrcmp(k, "word")) v_word[i] = v;
        else if (!ustrcmp(k, "machine")) v_machine[i] = v;
        else if (!ustrcmp(k, "longmode")) v_longmode[i] = v;
        else if (!ustrcmp(k, "screen")) v_screen[i] = v;
        else if (!ustrcmp(k, "args")) v_args[i] = v;
        else if (!ustrcmp(k, "module")) v_module[i] = v;
        else if (!ustrcmp(k, "offer")) v_offer[i] = v;
        else if (!ustrcmp(k, "hv")) v_hv[i] = v;
        else if (!ustrcmp(k, "bridged")) v_bridged[i] = v;
        else if (!ustrcmp(k, "recovery")) v_recovery[i] = v;
    }
}
// the stanzas of T, in place: a stanza a component (KIND 0) or version (1),
// "key: value" lines, a line starting with a space joined to the one before
static void stanzas(char *t, int kind) {
    char *p, *ln, *v, *e;
    int open;
    p = t;
    while (*p) { if (*p == 10 && p[1] == ' ') *p = ' '; ++p; }
    p = t; open = 0;
    while (*p) {
        ln = p;
        while (*p && *p != 10) ++p;
        if (*p) { *p = 0; ++p; }
        e = ln + ustrlen(ln);
        while (e > ln && (e[0 - 1] == 13 || e[0 - 1] == ' ')) { --e; *e = 0; }
        if (ln[0] == '#') continue;
        if (!ln[0]) { open = 0; continue; }
        v = ln; while (*v && *v != ':') ++v;
        if (!*v) continue;
        *v = 0; ++v; while (*v == ' ') ++v;
        if (!open) {
            if (kind == 0) {
                if (ncomp >= MAXC) return;
                c_name[ncomp] = ""; c_group[ncomp] = ""; c_summary[ncomp] = ""; c_required[ncomp] = "";
                c_default[ncomp] = ""; c_depends[ncomp] = ""; c_service[ncomp] = ""; c_paths[ncomp] = ""; c_package[ncomp] = ""; c_hidden[ncomp] = "";
                ++ncomp;
            } else {
                if (nver >= MAXV) return;
                v_id[nver] = ""; v_title[nver] = ""; v_word[nver] = ""; v_machine[nver] = ""; v_longmode[nver] = "";
                v_screen[nver] = ""; v_args[nver] = ""; v_module[nver] = ""; v_offer[nver] = ""; v_hv[nver] = ""; v_bridged[nver] = ""; v_recovery[nver] = "";
                ++nver;
            }
            open = 1;
        }
        assign(kind, ln, v);
    }
}
static int load_lists() {
    int n, i;
    if ((n = uslurp("/usr/share/install/components.txt", comptxt, COMPTXT - 1)) < 0) return 0;
    comptxt[n] = 0;
    stanzas(comptxt, 0);
    if ((n = uslurp("/usr/share/install/versions.txt", vertxt, VERTXT - 1)) < 0) return 0;
    vertxt[n] = 0;
    stanzas(vertxt, 1);
    i = 0;
    while (i < ncomp) { if (!ustrcmp(c_name[i], "base")) cbase = i; ++i; }
    return ncomp > 0 && nver > 0;
}
static int comp_of(char *name) {
    int i;
    i = 0;
    while (i < ncomp) { if (!ustrcmp(c_name[i], name)) return i; ++i; }
    return 0 - 1;
}
static int ver_of(char *id) {
    int i;
    i = 0;
    while (i < nver) { if (!ustrcmp(v_id[i], id)) return i; ++i; }
    return 0 - 1;
}
static int is_yes(char *s) { return s[0] == 'y'; }
// does LIST (words split by spaces) have the N bytes at W
static int has_word(char *list, char *w, int n) {
    char *p;
    int k;
    p = list;
    while (*p) {
        while (*p == ' ') ++p;
        k = 0; while (p[k] && p[k] != ' ') ++k;
        if (k == n && k && !ustrncmp(p, w, n)) return 1;
        p = p + k;
    }
    return 0;
}

// ---- whose a path is ----
// S matched by the N bytes of P, a * there anything but /
static int glob(char *p, int n, char *s) {
    while (n > 0) {
        if (*p == '*') {
            for (;;) {
                if (glob(p + 1, n - 1, s)) return 1;
                if (!*s || *s == '/') return 0;
                ++s;
            }
        }
        if (*p != *s) return 0;
        ++p; ++s; --n;
    }
    return !*s;
}
// is PATH (absolute) the pattern's at P, N bytes: a directory (ending in /:
// PATH it, or under it), a name with *s, or PATH itself
static int pat_is(char *p, int n, char *path) {
    if (n <= 0) return 0;
    if (p[n - 1] == '/') {
        if (!ustrncmp(path, p, n)) return 1;
        return !ustrncmp(path, p, n - 1) && !path[n - 1];
    }
    return glob(p, n, path);
}
// the component PATH is a part of: the first whose paths have it, else base
static int owner(char *path) {
    char *p;
    int c, k;
    c = 0;
    while (c < ncomp) {
        if (c != cbase) {
            p = c_paths[c];
            while (*p) {
                while (*p == ' ') ++p;
                k = 0; while (p[k] && p[k] != ' ') ++k;
                if (k && pat_is(p, k, path)) return c;
                p = p + k;
            }
        }
        ++c;
    }
    return cbase;
}
// is PATH left out: a component's that is not chosen
// the person's own: not an upgrade's to replace, and over the packages'
// on an install
static int mine(char *path) {
    return pat_is("/home/", 6, path) || pat_is("/root/", 6, path) || !ustrcmp(path, "/etc/rc") ||
        !ustrcmp(path, "/etc/hostname") || !ustrcmp(path, "/etc/passwd") || !ustrcmp(path, "/etc/shadow") || !ustrcmp(path, "/etc/pkg.conf") ||
        !ustrcmp(path, "/etc/group") || !ustrcmp(path, "/etc/doas.conf") || !ustrcmp(path, "/etc/c4ix.conf") ||
        pat_is("/etc/dropbear/", 14, path);
}
static int left_out(char *path) {
    int c;
    c = owner(path);
    return c >= 0 && !c_sel[c];
}
// an upgrade's: is PATH the person's, kept where the disk has it already
static int kept(char *path) {
    return upgrade && mine(path);
}

// ---- the answers ----
static char a_remove[1024];
static int a_words;                     // --all-words: vm images --all-words
static int a_copy, c_rm[MAXC];           // source=copy, --copy; the components an upgrade takes off
enum { SRC_CD = 0, SRC_NET = 1, SRC_BOTH = 2 };
static int a_src;                        // source=: the CD's packages, the repository's, or both
static char a_repo[PATHW], a_ca[PATHW];  // repo= (main: the public one), ca=
static int a_mode, a_swap = 0 - 1, a_sectors = 0 - 1, a_timeout = 5, a_eject;
static int a_menu = 0 - 1;              // menu=, -m: 0 short, 1 all; -1 not said
static int a_net = 0 - 1;               // net=, -n: 0 NAT, 1 bridged; -1 not said (as the control runs)
static char a_disk[8], a_model[64], a_screen[16], a_hostname[64], a_default[32];
static char a_comps[1024], a_svcs[256], a_vers[512];
// the person (plan-nonroot.md NR6): user=, fullname=, pwhash= (a crypt
// hash, $5$ or $6$: the password itself is never in the answers),
// autologin=yes|no, admin=password|nopass. No user=: the disk is root's
// alone, as before
static char a_user[33], a_full[64], a_hash[160];
static int a_autologin, a_nopass;
static char ansbuf[4096];
// VALUE of line KEY=VALUE at P (to its end) into OUT, MAX bytes
static void val(char *p, char *out, int max) {
    int k;
    k = 0;
    while (*p && *p != 10 && *p != 13 && k < max - 1) { out[k] = *p; ++k; ++p; }
    while (k > 0 && out[k - 1] == ' ') --k;
    out[k] = 0;
}
static int read_answers(char *path) {
    char *p, v[32];
    int n;
    if ((n = uslurp(path, ansbuf, 4095)) < 0) return fail("the answers file cannot be read");
    ansbuf[n] = 0;
    a_screen[0] = 0; a_hostname[0] = 0; a_default[0] = 0; a_comps[0] = 0; a_svcs[0] = 0; a_vers[0] = 0; a_model[0] = 0;
    a_user[0] = 0; a_full[0] = 0; a_hash[0] = 0; a_autologin = 0; a_nopass = 0;
    ustrcpy(a_disk, "hd0");
    p = ansbuf;
    while (*p) {
        while (*p == ' ') ++p;
        if (*p != '#') {
            if (!ustrncmp(p, "mode=", 5)) {
                val(p + 5, v, 32);
                if (!ustrcmp(v, "install")) a_mode = M_INSTALL;
                else if (!ustrcmp(v, "upgrade")) a_mode = M_UPGRADE;
                else if (!ustrcmp(v, "reinstall")) a_mode = M_REINSTALL;
                else return fail("mode= is install, upgrade or reinstall");
            }
            else if (!ustrncmp(p, "disk=", 5)) val(p + 5, a_disk, 8);
            else if (!ustrncmp(p, "disk_sectors=", 13)) a_sectors = uatoi(p + 13);
            else if (!ustrncmp(p, "disk_model=", 11)) val(p + 11, a_model, 64);
            else if (!ustrncmp(p, "swap=", 5)) a_swap = uatoi(p + 5);
            else if (!ustrncmp(p, "components=", 11)) val(p + 11, a_comps, 1024);
            else if (!ustrncmp(p, "services=", 9)) val(p + 9, a_svcs, 256);
            else if (!ustrncmp(p, "versions=", 9)) val(p + 9, a_vers, 512);
            else if (!ustrncmp(p, "default=", 8)) val(p + 8, a_default, 32);
            else if (!ustrncmp(p, "menu=", 5)) {
                val(p + 5, v, 32);
                if (!ustrcmp(v, "short")) a_menu = 0;
                else if (!ustrcmp(v, "all")) a_menu = 1;
                else return fail("menu= is short or all");
            }
            else if (!ustrncmp(p, "net=", 4)) {
                val(p + 4, v, 32);
                if (!ustrcmp(v, "nat")) a_net = 0;
                else if (!ustrcmp(v, "bridged")) a_net = 1;
                else return fail("net= is nat or bridged");
            }
            else if (!ustrncmp(p, "screen=", 7)) val(p + 7, a_screen, 16);
            else if (!ustrncmp(p, "timeout=", 8)) a_timeout = uatoi(p + 8);
            else if (!ustrncmp(p, "hostname=", 9)) val(p + 9, a_hostname, 64);
            else if (!ustrncmp(p, "user=", 5)) val(p + 5, a_user, 33);
            else if (!ustrncmp(p, "fullname=", 9)) val(p + 9, a_full, 64);
            else if (!ustrncmp(p, "pwhash=", 7)) val(p + 7, a_hash, 160);
            else if (!ustrncmp(p, "autologin=", 10)) { val(p + 10, v, 32); a_autologin = !ustrcmp(v, "yes"); }
            else if (!ustrncmp(p, "admin=", 6)) { val(p + 6, v, 32); a_nopass = !ustrcmp(v, "nopass"); }
            else if (!ustrncmp(p, "eject=", 6)) a_eject = uatoi(p + 6);
            else if (!ustrncmp(p, "remove=", 7)) val(p + 7, a_remove, 1024);
            else if (!ustrncmp(p, "source=", 7)) {
                val(p + 7, v, 32);
                a_copy = !ustrcmp(v, "copy");
                if (!ustrcmp(v, "net")) a_src = SRC_NET;
                else if (!ustrcmp(v, "both")) a_src = SRC_BOTH;
                else if (!ustrcmp(v, "cd") || a_copy) a_src = SRC_CD;
                else return fail("source= is cd, net, both or copy");
            }
            else if (!ustrncmp(p, "repo=", 5)) val(p + 5, a_repo, PATHW);
            else if (!ustrncmp(p, "ca=", 3)) val(p + 3, a_ca, PATHW);
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return 0;
}
// C, asked for, is left out: the source has not its package (use_packages).
// A line to say so -- @warn for a front end; on stderr where none reads it,
// but not in a dry run, whose "c4si: " lines setup and the desktop's
// installer take for its refusal
static void no_package(int c) {
    if (progress) uprintf("@warn %s: %s is not among the packages here, so it is left out\n", c_name[c], c_package[c]);
    else if (!dry) ufprintf(STDERR, "c4si: %s: %s is not among the packages here, so it is left out\n", c_name[c], c_package[c]);
}
// the components chosen: LIST's ("all": every one), base's and those
// required, and what each depends on. 0, or 1 with a name not known. One
// the source has no package for (c_nopkg) is left out, not refused: an
// upgrade's install.conf may name it from a source that had it
static int choose(char *list) {
    char *p, nm[NAMEW];
    int c, k, more;
    // a hidden component (sbk: the live disk's alone) is never chosen, not even by "all"
    c = 0; while (c < ncomp) { c_sel[c] = !is_yes(c_hidden[c]) && (is_yes(c_required[c]) || !ustrcmp(list, "all")); ++c; }
    if (cbase >= 0) c_sel[cbase] = 1;
    p = list;
    while (*p && ustrcmp(list, "all")) {
        while (*p == ' ') ++p;
        k = 0; while (p[k] && p[k] != ' ' && k < NAMEW - 1) { nm[k] = p[k]; ++k; }
        nm[k] = 0;
        p = p + k;
        if (!k) continue;
        if ((c = comp_of(nm)) >= 0 && c_nopkg[c]) { no_package(c); continue; }
        if (c < 0 || is_yes(c_hidden[c])) { ustrcpy(line, "no such component: "); ustrcat(line, nm); return fail(line); }
        c_sel[c] = 1;
    }
    // what they depend on, until nothing more is added
    more = 1;
    while (more) {
        more = 0;
        c = 0;
        while (c < ncomp) {
            if (c_sel[c]) {
                p = c_depends[c];
                while (*p) {
                    while (*p == ' ') ++p;
                    k = 0; while (p[k] && p[k] != ' ' && k < NAMEW - 1) { nm[k] = p[k]; ++k; }
                    nm[k] = 0; p = p + k;
                    if (k && (k = comp_of(nm)) >= 0 && !c_sel[k] && !c_nopkg[k]) { c_sel[k] = 1; more = 1; }
                }
            }
            ++c;
        }
    }
    return 0;
}
// the menu's versions: LIST's, in its order, and DEF the one it starts (the
// first if none). One of the other word's: two systems (two). 0, or 1
static int choose_versions(char *list, char *def) {
    char *p, nm[32];
    int k, v;
    nchosen = 0;
    p = list;
    while (*p) {
        while (*p == ' ') ++p;
        k = 0; while (p[k] && p[k] != ' ' && k < 31) { nm[k] = p[k]; ++k; }
        nm[k] = 0; p = p + k;
        if (!k) continue;
        if ((v = ver_of(nm)) < 0) { ustrcpy(line, "no such version: "); ustrcat(line, nm); return fail(line); }
        if (uatoi(v_word[v]) != word) two = 1;
        if (nchosen < MAXV) v_order[nchosen++] = v;
    }
    vdef = nchosen ? v_order[0] : 0 - 1;
    if (def && def[0]) {
        if ((v = ver_of(def)) < 0) return fail("default= is no version");
        k = 0; while (k < nchosen && v_order[k] != v) ++k;
        if (k == nchosen) return fail("default= is not among versions=");
        vdef = v;
    }
    return 0;
}

// c4pc's boot disc at /mnt/c4pc: there already, or mounted now (its drive
// is the CD whose label is C4PC: N:.c4pc-drive). 1 if it is there
static int cd_mounted;
static int boot_disc() {
    char name[16], *av[4], *p;
    int n, k, size;
    if (is_file("/mnt/c4pc/boot/grub/c4pc-core.img", &size)) return 1;
    if (is_file("/mnt/cdrom/boot/grub/c4pc-core.img", &size)) { ustrcpy(src, "/mnt/cdrom"); return 1; }
    n = *(long *)DISK_COUNT;
    k = 2;
    while (k < n && k < 10) {
        name[0] = '0' + k; name[1] = ':'; ustrcpy(name + 2, ".c4pc-drive");
        if (uslurp(name, text, 4096) >= 0) {
            p = text;
            while (*p) {
                if (line_is(p, "label C4PC")) {
                    name[0] = '0' + k; name[1] = 0;
                    av[0] = "mount"; av[1] = name; av[2] = "/mnt/c4pc"; av[3] = 0;
                    if (run("/bin/mount", 3, av) != 0) return 0;
                    cd_mounted = 1;
                    return is_file("/mnt/c4pc/boot/grub/c4pc-core.img", &size);
                }
                while (*p && *p != 10) ++p; if (*p) ++p;
            }
        }
        ++k;
    }
    return 0;
}
// a file of the boot disc's /boot into TO: its size, or -1
static int read_all(char *name, char *to, int max) {
    int fd, got, r;
    ustrcpy(line, src);
    ustrcat(line, "/boot/");
    ustrcat(line, name);
    if ((fd = uopen(line, O_RD)) < 0) { ufprintf(STDERR, "c4si: %s is not on the boot disc\n", line); return 0 - 1; }
    got = 0;
    while (got < max && (r = uread(fd, to + got, max - got)) > 0) got = got + r;
    uclose(fd);
    return got;
}
// the control's network: 1 when it is on the LAN (bridged: GRUB's bridged
// entry, --control-bridge, or `vm net control bridge`), from the
// hypervisor's INFO for machine 0 ("netmode bridge ..."), as vm.c asks it
enum { C_INFO = 10, C_BOOTDEV = 36 };
static char info_buf[1024];
static int ctl_bridged() {
    char *q;
    if (!(__c4_info() & C4I_HV)) return 0;
    if (hv_call(C_INFO, 0, (long)info_buf, sizeof info_buf - 1, 0) < 0) return 0;
    info_buf[sizeof info_buf - 1] = 0;
    q = info_buf;
    while (*q) {
        if (!ustrncmp(q, "netmode bridge", 14)) return 1;
        while (*q && *q != 10) ++q;
        if (*q) ++q;
    }
    return 0;
}
// the versions an install without answers puts in the menu (as the disk's
// menus before the installer had them: every one of this word offered),
// and its first: the hypervisor's (the bridged one where net= or -n says
// bridged, or, not said, where the control is on the LAN) when HVDEF, else KEEP's (an upgrade's: the disk's default, by
// its title) where it is among them
static char kept_default[128];
static void legacy_versions(int hvdef) {
    int v, b;
    nchosen = 0;
    v = 0;
    while (v < nver) { if (uatoi(v_word[v]) == word && !ustrcmp(v_offer[v], "install")) v_order[nchosen++] = v; ++v; }
    vdef = nchosen ? v_order[0] : 0 - 1;
    if (hvdef) {
        b = a_net >= 0 ? a_net : ctl_bridged();
        v = 0;
        // (at 32 bits the one any PC starts, not the x86-64 host's; every
        // 64-bit one needs long mode)
        while (v < nchosen && !(is_yes(v_hv[v_order[v]]) && is_yes(v_bridged[v_order[v]]) == b && (word == 64 || !is_yes(v_longmode[v_order[v]])))) ++v;
        if (v < nchosen) vdef = v_order[v];
    }
    if (kept_default[0]) {
        v = 0;
        while (v < nchosen && ustrcmp(v_title[v_order[v]], kept_default)) ++v;
        if (v < nchosen) vdef = v_order[v];
    }
}
// the menu where no versions= says it (-m, menu=): ALL, every one offered
// (legacy_versions), else short: the one it starts and this word's recovery
// entry. The one it starts is default='s where the answers name one, else
// legacy_versions' -- but the text console's where that is a desktop entry
// and the desktop is not chosen. 0, or 1
static int menu_versions(int all, int hvdef) {
    int v, k, c, first, rec;
    legacy_versions(hvdef);
    if (a_default[0]) {
        if ((v = ver_of(a_default)) < 0) return fail("default= is no version");
        k = 0; while (k < nchosen && v_order[k] != v) ++k;
        if (k == nchosen) return fail("default= is not one of this system's versions");
        vdef = v;
    }
    if (all || vdef < 0) return 0;
    c = comp_of("desktop");
    if (!a_default[0] && is_yes(v_screen[vdef]) && !is_yes(v_hv[vdef]) && c >= 0 && !c_sel[c] && (v = ver_of(word == 64 ? "text64" : "text")) >= 0) vdef = v;
    first = vdef;
    rec = 0 - 1;
    k = 0; while (k < nchosen && rec < 0) { if (is_yes(v_recovery[v_order[k]]) && v_order[k] != first) rec = v_order[k]; ++k; }
    nchosen = 0;
    v_order[nchosen++] = first;
    if (rec >= 0) v_order[nchosen++] = rec;
    return 0;
}
// an upgrade's menu: the versions the disk's /etc/install.conf names
// (LIST), those this system still has, and its default kept by its title.
// 0 where none of them is here (the caller makes the menu anew)
static int had_versions(char *list) {
    char *p, nm[32];
    int k, v;
    nchosen = 0;
    p = list;
    while (*p) {
        while (*p == ' ') ++p;
        k = 0; while (p[k] && p[k] != ' ' && k < 31) { nm[k] = p[k]; ++k; }
        nm[k] = 0; p = p + k;
        if (k && (v = ver_of(nm)) >= 0 && (uatoi(v_word[v]) == word || (two && uatoi(v_word[v]) == ow)) && nchosen < MAXV) v_order[nchosen++] = v;
    }
    if (!nchosen) return 0;
    vdef = v_order[0];
    if (kept_default[0]) {
        k = 0;
        while (k < nchosen && ustrcmp(v_title[v_order[k]], kept_default)) ++k;
        if (k < nchosen) vdef = v_order[k];
    }
    return nchosen;
}

// FROM to TO, a file, its bytes as they are. 0, or -1. (A big one goes to
// the disk as it is written, past the first MB, not into RAM: vfs.c,
// e2_spill.)
static int copy_one(char *from, char *to) {
    int in, out, r, total;
    if ((in = uopen(from, O_RD)) < 0) { ufprintf(STDERR, "c4si: %s cannot be read\n", from); return 0 - 1; }
    if ((out = uopen(to, O_WR + O_CREATE + O_TRUNCATE)) < 0) { uclose(in); ufprintf(STDERR, "c4si: %s cannot be made\n", to); return 0 - 1; }
    total = 0;
    while ((r = uread(in, buf, BUFSZ)) > 0) {
        if (write(out, buf, r) != r) { uclose(in); uclose(out); ufprintf(STDERR, "c4si: %s: a write failed (the disk full?)\n", to); return 0 - 1; }
        total = total + r;
    }
    uclose(in);
    if (r < 0) { uclose(out); ufprintf(STDERR, "c4si: %s could not be read to its end\n", from); return 0 - 1; }
    if (uclose(out) < 0) { ufprintf(STDERR, "c4si: %s could not be written to the disk\n", to); return 0 - 1; }
    kb_done = kb_done + (total + 1023) / 1024;
    return 0;
}
// is NAME at the top one c4si leaves: the kernel's (/proc), the
// session's (/tmp), and where things are mounted (/mnt: this disk, the CD)
static int skip_top(char *name) {
    return !ustrcmp(name, "proc") || !ustrcmp(name, "tmp") || !ustrcmp(name, "mnt") || !ustrcmp(name, "dev");
}
// the KB under DIR, counted to each component, and its files
static void size_tree(char *dir, int top) {
    char name[NAMEW], sub[PATHW];
    int i, k, c;
    long st[4];
    i = 0;
    while ((k = udirent(dir, i, name)) >= 0) {
        ++i;
        if (top && skip_top(name)) continue;
        if (ustrlen(dir) + ustrlen(name) + 2 >= PATHW) continue;
        join(sub, dir, name);
        if (k == 1) size_tree(sub, 0);
        else if (ustat(sub, st) >= 0 && (c = owner(sub)) >= 0) { c_kb[c] = c_kb[c] + (st[1] + 1023) / 1024 + 1; ++c_files[c]; }
    }
}
// the KB and files the components chosen take: kb_all, files_all
static void size_chosen() {
    int c;
    kb_all = 8192; files_all = 0;                    // and c4pc, the kernel
    c = 0;
    while (c < ncomp) { if (c_sel[c]) { kb_all = kb_all + c_kb[c]; files_all = files_all + c_files[c]; } ++c; }
}
// -u: the KB more that the system's files under FROM take than the disk's
// of the same paths under TO do (one kept takes none)
static int size_need(char *from, char *to, int top) {
    char name[NAMEW], a[PATHW], b[PATHW];
    int i, k, kb;
    long st[4], ot[4];
    kb = 0;
    i = 0;
    while ((k = udirent(from, i, name)) >= 0) {
        ++i;
        if (top && skip_top(name)) continue;
        if (ustrlen(from) + ustrlen(name) + 2 >= PATHW || ustrlen(to) + ustrlen(name) + 2 >= PATHW) continue;
        join(a, from, name);
        join(b, to, name);
        if (left_out(a)) continue;
        if (k == 1) kb = kb + size_need(a, b, 0);
        else if (ustat(a, st) >= 0) {
            if (ustat(b, ot) < 0) kb = kb + (st[1] + 1023) / 1024 + 1;
            else if (!kept(a) && ot[0] == 2) kb = kb + (st[1] + 1023) / 1024 - (ot[1] + 1023) / 1024;
        }
    }
    return kb;
}
static int cur_comp = 0 - 1;
static void said(char *path) {
    if (progress) {
        if (kb_done - kb_said >= 512 || kb_done >= kb_all) { kb_said = kb_done; uprintf("@progress %d %d %d %s\n", kb_done, kb_all, n_files, path); }
    } else if (kb_all > 0 && kb_done - kb_said >= 16384) {
        kb_said = kb_done;
        uprintf("c4si:   %d of %d MB\n", kb_done / 1024, kb_all / 1024);
    }
}
// B has A's mode, owner, group and time, as ST (A's, ST_WORDS) says: all
// of them where c4si wrote B (OURS), else only the mode, and only where
// B's is the default, 0755 a directory's, 0644 a file's. The owner first:
// giving a file away takes its setuid bit off.
static void like(char *b, long *st, int ours) {
    long o[ST_WORDS], tv[4];
    int m, dir;
    if (ustat2(b, o, ST_WORDS) < 0) return;
    dir = st[ST_TYPE] == 1;
    m = st[ST_MODE] & 4095;
    if (!ours && (o[ST_MODE] & 4095) != (dir ? 493 : 420)) return;
    if (ours && (o[ST_UID] != st[ST_UID] || o[ST_GID] != st[ST_GID])) uchown(b, st[ST_UID], st[ST_GID], 0);
    if ((o[ST_MODE] & 4095) != m || (ours && (m & 3072))) uchmod(b, m);
    if (ours && st[ST_WTIME] > 0) {
        tv[0] = st[ST_WTIME]; tv[1] = UT_SET; tv[2] = st[ST_WTIME]; tv[3] = UT_SET;
        uutime(b, tv, 0);
    }
}
// the symbolic link A made again at B, holding the same path. 0, or -1
static int copy_link(char *a, char *b) {
    int n;
    long o[4];
    if ((n = ureadlink(a, line, PATHW - 1)) < 0) return 0 - 1;
    line[n] = 0;
    if (ulstat2(b, o, 1) == 0 && o[0] != 1) uunlink(b);
    return usymlink(line, b);
}
// everything under FROM made again under TO (made already), but the
// components not chosen; and on an upgrade, a file of the person's (kept)
// the disk has already left as it is
static int copy_tree(char *from, char *to, int top) {
    char name[NAMEW], a[PATHW], b[PATHW];
    int i, k, c, made;
    long st[ST_WORDS], ot[4];
    i = 0;
    while ((k = udirent(from, i | UREADDIR_KINDS, name)) >= 0) {     // 2 a symbolic link
        ++i;
        if (top && skip_top(name)) continue;
        if (ustrlen(from) + ustrlen(name) + 2 >= PATHW || ustrlen(to) + ustrlen(name) + 2 >= PATHW) {
            ustrcpy(line, from); ustrcat(line, "/"); ustrcat(line, name); ustrcat(line, ": the path is too long; left out");
            warn(line); continue;
        }
        join(a, from, name);
        join(b, to, name);
        // the running system's own: its packages' records, its log and what
        // persist keeps
        if (!ustrcmp(a, "/usr/lib/pkg/records") || !ustrcmp(a, "/var/lib/pkg") || !ustrcmp(a, "/var/log") || !ustrcmp(a, "/var/persist") || !ustrcmp(a, "/var/cache")) continue;
        c = owner(a);
        if (c >= 0 && !c_sel[c]) continue;
        if (overlay && c >= 0 && c != cbase) continue;         // the packages' altogether
        if (c >= 0 && c != cur_comp && c != cbase && progress) { cur_comp = c; uprintf("@comp %s %d\n", c_name[c], c_kb[c]); }
        if (k == 1) {
            made = umkdir(b) >= 0;
            if (!made && !is_dir(b)) {
                ustrcpy(line, b); ustrcat(line, upgrade ? " cannot be made (a file of that name is in the way): left out" : " cannot be made");
                warn(line);
                if (!upgrade) return 0 - 1;
                continue;
            }
            ++n_dirs;
            if (copy_tree(a, b, 0) < 0) return 0 - 1;
            if (ustat2(a, st, ST_WORDS) >= 0) like(b, st, made);
            if (top && !progress) uprintf("c4si:   /%s%s\n", name, upgrade && kept(a) ? " (yours left as they were)" : "");
        } else {
            ot[0] = 0;
            if (ulstat2(b, ot, 1) < 0) ot[0] = 0;              // what is there: 0 nothing, 4 a link
            if (kept(a) && ot[0]) {
                ++n_kept;
                if (k != 2 && ot[0] != 4 && ustat2(a, st, ST_WORDS) >= 0) like(b, st, 0);
                continue;
            }
            // the packages' is there: the running system's only where it is the
            // person's, and (a file with no mode of its own in them) its mode
            if (overlay && ot[0] && !mine(a)) {
                if (k != 2 && ot[0] != 4 && ustat2(a, st, ST_WORDS) >= 0) like(b, st, 0);
                continue;
            }
            if (k == 2) {
                if (copy_link(a, b) < 0) { ustrcpy(line, a); ustrcat(line, ": the link could not be made: left out"); warn(line); }
                else ++n_files;
                continue;
            }
            if (ustat2(a, st, ST_WORDS) < 0) { ++n_bad; continue; }
            if (ot[0] == 4) uunlink(b);                        // not what it points at
            if ((st[ST_MODE] & 61440) == 4096) {
                // a FIFO: reading it would wait for a writer
                if (ot[0]) uunlink(b);
                if (umkfifo(b, st[ST_MODE] & 4095) == 0) { like(b, st, 1); ++n_files; } else ++n_bad;
                continue;
            }
            if (copy_one(a, b) < 0) {
                if (kb_done + 1024 > kb_all && !upgrade) return 0 - 1;
                ustrcpy(line, a); ustrcat(line, " could not be copied: left out"); warn(line);
                continue;
            }
            like(b, st, 1);
            ++n_files;
            said(a);
        }
    }
    return 0;
}
// ---- the CD's packages (/pkgs on the boot disc) ----
enum { MAXI = 512, NPKGS = 120 };      // stanzas: the CD's and the repository's
static int bypkg;                      // the components come from them
static int overlay;                    // copy_tree: only what they have not, and the person's
static int ni, i_kb[MAXI], i_mark[MAXI], i_net[MAXI], i_size[MAXI];
static char *i_name[MAXI], *i_dep[MAXI], *i_rec[MAXI], *i_ver[MAXI], *i_file[MAXI];
static char pkg_in[1024], pkg_bad[256];        // pkg's lines as they come, and its first @error
static int write_file(char *path, char *s, int n);
static char *svc_line(char *s);
static int pkg_of(char *nm) {
    int k;
    k = 0; while (k < ni) { if (!ustrcmp(i_name[k], nm)) return k; ++k; }
    return 0 - 1;
}
// the component package NM is, or -1
static int comp_pkg(char *nm) {
    int c;
    c = 0; while (c < ncomp) { if (c_package[c][0] && !ustrcmp(c_package[c], nm)) return c; ++c; }
    return 0 - 1;
}
// pkg's version order: digits by their number, the rest byte by byte
static int vercmp(char *a, char *b) {
    int x, y;
    while (*a || *b) {
        if (*a >= '0' && *a <= '9' && *b >= '0' && *b <= '9') {
            x = 0; while (*a >= '0' && *a <= '9') x = x * 10 + *a++ - '0';
            y = 0; while (*b >= '0' && *b <= '9') y = y * 10 + *b++ - '0';
            if (x != y) return x - y;
        } else {
            if (*a != *b) return (*a & 255) - (*b & 255);
            ++a; ++b;
        }
    }
    return 0;
}
// the stanzas of the INDEX at PATH for this word (and every word's), added
// to those there are (NET: the repository's): how many there are then
static int index_file(char *path, int net) {
    char *p, *ln, *v, *ixt, arch[8];
    int size, n;
    if (!is_file(path, &size) || size <= 0 || !(ixt = malloc(size + 1))) return 0 - 1;
    if ((n = uslurp(path, ixt, size)) <= 0) return 0 - 1;
    ixt[n] = 0;
    ustrcpy(arch, iword == 64 ? "ix64" : "ix32");
    p = ixt;
    while (*p) {
        ln = p;
        while (*p && *p != 10) ++p;
        if (*p) { *p = 0; ++p; }
        v = ln; while (*v && *v != ':') ++v;
        if (ln[0] == ' ' || !*v) continue;
        *v = 0; ++v; while (*v == ' ') ++v;
        if (!ustrcmp(ln, "name")) {
            if (ni >= MAXI) return ni;
            i_name[ni] = v; i_dep[ni] = ""; i_rec[ni] = ""; i_kb[ni] = 0; i_ver[ni] = ""; i_file[ni] = ""; i_size[ni] = 0; i_net[ni] = net;
            ++ni;
        } else if (!ni) continue;
        else if (!ustrcmp(ln, "arch") && ustrcmp(v, arch) && ustrcmp(v, "all")) i_name[ni - 1] = "";   // the other word's
        else if (!ustrcmp(ln, "depends")) i_dep[ni - 1] = v;
        else if (!ustrcmp(ln, "recommends")) i_rec[ni - 1] = v;
        else if (!ustrcmp(ln, "kb")) i_kb[ni - 1] = uatoi(v);
        else if (!ustrcmp(ln, "version")) i_ver[ni - 1] = v;
        else if (!ustrcmp(ln, "file")) i_file[ni - 1] = v;
        else if (!ustrcmp(ln, "size")) i_size[ni - 1] = uatoi(v);
    }
    return ni;
}
// where pkg put the repository's INDEX, checked (net_index)
static char *NETROOT = "/tmp/c4si-net";
static char *NETINDEX = "/tmp/c4si-net/var/lib/pkg/index/INDEX.0";
static int net_all;                    // the repository's packages for this word
// the source's INDEX (the CD's, the repository's, or both: a package named
// in both is the newer one, the CD's where they are the same, as pkg takes
// it): how many stanzas
static int load_index() {
    char path[PATHW];
    int k, j;
    ni = 0;
    join(path, src, "pkgs/INDEX");
    if (a_src != SRC_NET && index_file(path, 0) < 0) return 0;
    if (a_src != SRC_CD && index_file(NETINDEX, 1) < 0) return 0;
    net_all = 0; k = 0; while (k < ni) { if (i_net[k] && i_name[k][0]) ++net_all; ++k; }
    k = 0;
    while (k < ni) {
        if (i_name[k][0]) {
            j = k + 1;
            while (j < ni) {
                if (!ustrcmp(i_name[j], i_name[k])) {
                    if (vercmp(i_ver[j], i_ver[k]) > 0) { i_name[k] = ""; break; }
                    i_name[j] = "";
                }
                ++j;
            }
        }
        ++k;
    }
    return ni;
}
// package K and what comes with it that is no component of its own (a
// game's data) marked
static void mark_pkg(int k) {
    char *p, nm[NAMEW];
    int pass, n, j;
    if (k < 0 || i_mark[k]) return;
    i_mark[k] = 1;
    pass = 0;
    while (pass < 2) {
        p = pass ? i_rec[k] : i_dep[k];
        while (*p) {
            while (*p == ' ' || *p == ',') ++p;
            n = 0; while (p[n] && p[n] != ' ' && p[n] != ',' && n < NAMEW - 1) { nm[n] = p[n]; ++n; }
            nm[n] = 0;
            if (!n) { if (*p) ++p; continue; }
            p = p + n;
            if ((j = pkg_of(nm)) >= 0 && comp_pkg(nm) < 0) mark_pkg(j);
        }
        ++pass;
    }
}
static void mark_comp(int c) { if (c_package[c][0]) mark_pkg(pkg_of(c_package[c])); }
static void mark_none() { int k; k = 0; while (k < ni) { i_mark[k] = 0; ++k; } }
// ---- the internet repository (source=net, both) ----
// the kernel's network words (NETCTL 0: c4ix_net.h's NI_*)
enum { SYS_NETCTL = 262, NI_UP = 0, NI_IP = 7, NI_GW = 21, NI_WORDS = 24 };
static char net_why[320];              // why the repository cannot be used
static int net_ip, net_gw, net_card;
static char *ipstr(char *o, int a) {
    char t[16];
    int s;
    s = 24;
    while (s >= 0) { o = ustpcpy(o, uitoa((a >> s) & 255, t)); if (s) { *o = '.'; ++o; } s = s - 8; }
    *o = 0;
    return o;
}
// the card and its address: 1 with one, else 0 and net_why. DHCP's lease
// may come a few seconds into the boot: waited for, up to 15 s
static int net_up() {
    long v[NI_WORDS];
    int t;
    net_card = 0; net_ip = 0; net_gw = 0;
    t = 0;
    while (1) {
        if (ksys(SYS_NETCTL, 0, (long)v, NI_WORDS) < NI_WORDS || !v[NI_UP]) {
            ustrcpy(net_why, "this PC has no network card C4IX knows (c4pc's: an Intel e1000 or a DEC 21140/21143, or the hypervisor's)");
            return 0;
        }
        net_card = 1;
        if (v[NI_UP] == 2) { ustrcpy(net_why, "the network card has no link: its cable, or the VM's network adapter, is not connected"); return 0; }
        net_ip = v[NI_IP]; net_gw = v[NI_GW];
        // an address is enough: a LAN's repository needs no gateway, and
        // where the internet's cannot be reached pkg says so (no route)
        if (net_ip) return 1;
        if (t >= 30) break;
        umsleep(500); ++t;
    }
    ustrcpy(net_why, "the network card has no address: no DHCP server answered (the VM's network: NAT or bridged)");
    return 0;
}
// the repository's INDEX, fetched and checked by pkg (its signature, the
// certificate): NETINDEX, and 1; else 0 and net_why (pkg's @error)
static int net_index() {
    char *av[12], out[PATHW], *p, *e;
    int n, id, fd, s1, st;
    uunlink(NETINDEX);
    umkdir(NETROOT);
    join(out, NETROOT, "update.out");
    uunlink(out);
    n = 0;
    av[n++] = "pkg"; av[n++] = "-R"; av[n++] = NETROOT; av[n++] = "--repo"; av[n++] = a_repo;
    if (a_ca[0]) { av[n++] = "--ca"; av[n++] = a_ca; }
    av[n++] = "-P"; av[n++] = "update"; av[n] = 0;
    if ((fd = uopen(out, O_WR + O_CREATE + O_TRUNCATE)) < 0) { ustrcpy(net_why, "/tmp cannot be written"); return 0; }
    s1 = udup(1); ucloexec(s1, 1);
    udup2(fd, 1); uclose(fd);
    id = spawn("/bin/pkg", n, av);
    udup2(s1, 1); uclose(s1);
    if (id < 0) { ustrcpy(net_why, "/bin/pkg could not be started"); return 0; }
    st = uwait(id);
    net_why[0] = 0;
    if ((n = uslurp(out, text, 16383)) > 0) {
        text[n] = 0;
        p = text;
        while (*p && !net_why[0]) {
            e = p; while (*e && *e != 10) ++e;
            // @error URL TEXT: TEXT, the URL said before it
            if (!ustrncmp(p, "@error ", 7)) {
                *e = 0;
                cpy_to(net_why, p + 7, 300);
                *e = 10;
            }
            p = *e ? e + 1 : e;
        }
    }
    if (st == 0 && is_file(NETINDEX, &n)) return 1;
    if (!net_why[0]) { ustrcpy(net_why, a_repo); ustrcat(net_why, " gave no INDEX"); }
    return 0;
}
// the network check, as --probe-source and an install from the repository
// do it: 1, or 0 and net_why
static int net_check() {
    if (!net_up()) return 0;
    if (!net_index()) return 0;
    return 1;
}

// do the source's packages (the boot disc's, the repository's) have every
// component? Then bypkg, and each one's size from them. 0, or (from the
// repository) 1 and net_why where it cannot be used. A component that is
// not required, whose package the source has not (make: pkgs/make.txt
// publish: no, so neither the CD nor the public repository has make-32),
// is left out -- not offered, not installed; where it was asked for,
// no_package says so -- and the rest still goes in from the packages. Before 2026-12-27 it made a
// CD install copy the whole system instead (records of base alone, at
// version 0, none of the kernel: pkg upgrade then had no kernel-32 to
// upgrade) and a repository unusable
static int use_packages() {
    int c, k;
    bypkg = 0;
    if (a_copy) return 0;
    if (a_src != SRC_CD && !net_check()) return 1;
    if (!load_index()) { if (a_src != SRC_CD) { ustrcpy(net_why, "the repository's INDEX could not be read"); return 1; } return 0; }
    c = 0;
    while (c < ncomp) {
        if (!is_yes(c_hidden[c]) && c_package[c][0] && pkg_of(c_package[c]) < 0 && c != cbase && !is_yes(c_required[c])) {
            if (c_sel[c]) no_package(c);
            c_hidden[c] = "yes"; c_sel[c] = 0; c_nopkg[c] = 1;
        }
        if (!is_yes(c_hidden[c]) && (!c_package[c][0] || pkg_of(c_package[c]) < 0)) {
            if (a_src == SRC_CD) return 0;
            ustrcpy(net_why, "the repository has no package for the component ");
            ustrcat(net_why, c_name[c]);
            if (c_package[c][0]) { ustrcat(net_why, " ("); ustrcat(net_why, c_package[c]); ustrcat(net_why, ")"); }
            return 1;
        }
        ++c;
    }
    c = 0;
    while (c < ncomp) {
        c_kb[c] = 0; c_files[c] = 0;
        if (!is_yes(c_hidden[c])) {
            mark_none(); mark_comp(c);
            k = 0; while (k < ni) { if (i_mark[k]) c_kb[c] = c_kb[c] + i_kb[k]; ++k; }
        }
        ++c;
    }
    bypkg = 1;
    return 0;
}
// NAME.EXT of the disk's package records, into O: their place, or where a
// disk of before 2026-12-16 has them
static char *rec_path(char *o, char *name, char *ext) {
    int size;
    join(o, iroot, "usr/lib/pkg/records"); join(o, o, name); ustrcat(o, ext);
    if (!is_file(o, &size)) { join(o, iroot, "var/lib/pkg"); join(o, o, name); ustrcat(o, ext); }
    return o;
}
// the KB of NAME's files by the disk's record of it, 0 if it has none
static int rec_kb(char *name) {
    char path[PATHW], *p;
    int n, kb;
    rec_path(path, name, ".files");
    if ((n = uslurp(path, buf, BUFSZ - 1)) <= 0) return 0;
    buf[n] = 0;
    kb = 0;
    p = buf;
    while (*p) {
        while (*p && *p != ' ' && *p != 10) ++p;
        if (*p == ' ') kb = kb + (uatoi(p + 1) + 1023) / 1024;
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return kb;
}
// was NAME put on the disk by copying (its record is c4si's own), by pkg
// (2), or not at all (0)
static int rec_kind(char *name) {
    char path[PATHW], *p;
    int n;
    rec_path(path, name, ".pkg");
    if ((n = uslurp(path, text, 16383)) <= 0) return 0;
    text[n] = 0;
    p = text;
    while (*p) { if (line_is(p, "installed-by: install")) return 1; while (*p && *p != 10) ++p; if (*p) ++p; }
    return 2;
}
// -u with the packages: the KB more the disk needs, what is there taken
// off, and the room the biggest takes while it is replaced
static int pkg_need() {
    int c, k, need, most;
    mark_none();
    c = 0; while (c < ncomp) { if (c_sel[c]) mark_comp(c); ++c; }
    need = 0; most = 0;
    k = 0;
    while (k < ni) {
        if (i_mark[k]) { need = need + i_kb[k] - rec_kb(i_name[k]); if (i_kb[k] > most) most = i_kb[k]; }
        ++k;
    }
    return (need > 0 ? need : 0) + most;
}
// the downloaded package NAME (the repository's) taken off the disk's
// /var/cache/pkg once it is installed: the disk needs room for one at a time
static void uncache(char *name) {
    char path[PATHW], *b;
    int k;
    if ((k = pkg_of(name)) < 0 || !i_net[k] || !i_file[k][0]) return;
    b = i_file[k] + ustrlen(i_file[k]);
    while (b > i_file[k] && b[0 - 1] != '/') --b;
    join(path, iroot, "var/cache/pkg"); join(path, path, b);
    uunlink(path);
}
// pkg CMD (install, remove) on the disk with the packages marked, its @
// lines read through a pipe and said as c4si's own. Each the repository
// fetches (@fetch NAME BYTES, pkg's, before it) counts in the progress as
// it comes. 0, or 1
static int pkg_run(char *cmd, char *repo) {
    char *in, *bad;
    char *av[NPKGS + 16], *p, t[PATHW];
    int n, k, c, id;
    long p2[2];
    int s1, got, len, i, total, off, dl_all, dl_done, dl_now, pk;
    in = pkg_in; bad = pkg_bad;
    n = 0;
    av[n++] = "pkg"; av[n++] = "-R"; av[n++] = iroot;
    if (iword != word) { av[n++] = "--arch"; av[n++] = iword == 64 ? "ix64" : "ix32"; }
    // the CD's first: where both have a package at the same version, pkg
    // takes the first's
    if (a_src != SRC_NET) { av[n++] = "--repo"; av[n++] = repo; }
    if (a_src != SRC_CD) { av[n++] = "--repo"; av[n++] = a_repo; if (a_ca[0]) { av[n++] = "--ca"; av[n++] = a_ca; } }
    av[n++] = "-P";
    off = !ustrcmp(cmd, "remove");
    av[n++] = cmd;
    i = n;
    // the components in their own order (base, what others need), then their
    // data; taken off the other way round, so that nothing left needs one
    if (off) {
        k = 0; while (k < ni) { if (i_mark[k] && comp_pkg(i_name[k]) < 0 && n < NPKGS + 9) av[n++] = i_name[k]; ++k; }
        c = ncomp - 1; while (c >= 0) { if (c_package[c][0] && (k = pkg_of(c_package[c])) >= 0 && i_mark[k] && n < NPKGS + 9) av[n++] = i_name[k]; --c; }
    } else {
        c = 0; while (c < ncomp) { if (c_package[c][0] && (k = pkg_of(c_package[c])) >= 0 && i_mark[k] && n < NPKGS + 9) av[n++] = i_name[k]; ++c; }
        k = 0; while (k < ni) { if (i_mark[k] && comp_pkg(i_name[k]) < 0 && n < NPKGS + 9) av[n++] = i_name[k]; ++k; }
    }
    if (n == i) return 0;
    av[n] = 0;
    if (upipe(p2) < 0) return fail("no pipe to read pkg's progress through");
    ucloexec(p2[0], 1);
    s1 = udup(1); ucloexec(s1, 1);
    udup2(p2[1], 1); uclose(p2[1]);
    id = spawn("/bin/pkg", n, av);
    udup2(s1, 1); uclose(s1);
    if (id < 0) { uclose(p2[0]); return fail("/bin/pkg could not be started"); }
    bad[0] = 0; total = 0;
    // what is fetched: the marked packages the repository has newer
    dl_all = 0; dl_done = 0; dl_now = 0; pk = 0;
    if (!off) { k = 0; while (k < ni) { if (i_mark[k] && i_net[k]) dl_all = dl_all + (i_size[k] + 1023) / 1024; ++k; } }
    len = 0;
    while ((got = uread(p2[0], in + len, 1023 - len)) > 0) {
        len = len + got;
        while (1) {
            i = 0; while (i < len && in[i] != 10) ++i;
            if (i == len && len < 1023) break;
            in[i] = 0;
            if (!ustrncmp(in, "@fetch ", 7)) {
                // @fetch NAME BYTES: the repository's package coming
                p = in + 7; k = 0; while (p[k] && p[k] != ' ' && k < PATHW - 1) { t[k] = p[k]; ++k; }
                t[k] = 0;
                dl_done = dl_done + dl_now;
                dl_now = (uatoi(p + k) + 1023) / 1024;
                if (!progress) uprintf("c4si:   fetching %s (%d KB)\n", t, dl_now);
                else uprintf("@fetch %s %d\n", t, dl_now);
            } else if (!ustrncmp(in, "@done ", 6)) {
                if (!off) uncache(in + 6);
            } else if (!ustrncmp(in, "@pkg ", 5)) {
                p = in + 5; k = 0; while (p[k] && p[k] != ' ' && k < PATHW - 1) { t[k] = p[k]; ++k; }
                t[k] = 0;
                // what was fetched is in: counted
                dl_done = dl_done + dl_now; dl_now = 0;
                kb_done = kb_pre + pk + dl_done;
                if (!progress) uprintf("c4si:   %s%s\n", ustrcmp(cmd, "remove") ? "" : "removing ", t);
                else if ((c = comp_pkg(t)) >= 0 && ustrcmp(cmd, "remove")) { cur_comp = c; uprintf("@comp %s %d\n", c_name[c], c_kb[c]); }
            } else if (!ustrncmp(in, "@progress ", 10)) {
                p = in + 10; pk = uatoi(p); kb_done = kb_pre + pk + dl_done;
                while (*p && *p != ' ') ++p; if (*p) ++p;
                if (!total) { total = uatoi(p); kb_all = kb_pre + total + dl_all + 8192 + kb_post; }
                while (*p && *p != ' ') ++p; if (*p) ++p;
                ++n_files;
                said(p);
            } else if (!ustrncmp(in, "@error ", 7) && !bad[0]) { k = 0; while (in[7 + k] && k < 200) { bad[k] = in[7 + k]; ++k; } bad[k] = 0; }
            if (i < len) ++i;
            k = 0; while (i + k < len) { in[k] = in[i + k]; ++k; }
            len = k;
        }
    }
    uclose(p2[0]);
    if (uwait(id) != 0 || bad[0]) {
        ustrcpy(buf, "pkg "); ustrcat(buf, cmd); ustrcat(buf, ": "); ustrcat(buf, bad[0] ? bad : "it stopped");
        // the system is whole without it: what could not be taken off is said
        if (off) { warn(buf); return 0; }
        return fail(buf);
    }
    return 0;
}
// /etc/rc's lines for the services of what is taken off
static void rc_removed() {
    char *o, *p, *q, *l;
    int n, c, drop;
    if ((n = uslurp("/mnt/install/etc/rc", text, 16383)) <= 0) return;
    text[n] = 0;
    o = buf; p = text;
    while (*p) {
        q = p; while (*q && *q != 10) ++q;
        drop = 0;
        c = 0; while (c < ncomp) { if (c_rm[c] && c_service[c][0] && (l = svc_line(c_service[c])) && line_is(p, l)) drop = 1; ++c; }
        if (!drop) { memcpy(o, p, q - p); o = o + (q - p); *o = 10; ++o; }
        p = *q ? q + 1 : q;
    }
    write_file("/mnt/install/etc/rc", buf, o - buf);
}
// is /boot/NAME on the disk the kernel package's, and that package the
// repository's (newer than the CD's): c4pc and the kernel stay as it put them
static int net_kernel(char *name) {
    char path[PATHW], want[PATHW], *p;
    int k, n, size;
    if (!bypkg || a_src == SRC_CD) return 0;
    k = pkg_of(iword == 64 ? "kernel-64" : "kernel-32");
    if (k < 0 || !i_net[k]) return 0;
    join(path, iroot, "boot"); join(path, path, name);
    if (!is_file(path, &size)) return 0;
    // the disk's kernel is the repository's version: its record says
    rec_path(path, i_name[k], ".pkg");
    if ((n = uslurp(path, text, 16383)) <= 0) return 0;
    text[n] = 0;
    p = text;
    while (*p && ustrncmp(p, "version: ", 9)) { while (*p && *p != 10) ++p; if (*p) ++p; }
    if (!*p || !line_is(p + 9, i_ver[k])) return 0;
    rec_path(path, i_name[k], ".files");
    if ((n = uslurp(path, text, 16383)) <= 0) return 0;
    text[n] = 0;
    join(want, "/boot", name);
    n = ustrlen(want);
    p = text;
    while (*p) {
        if (!ustrncmp(p, want, n) && (p[n] == ' ' || p[n] == 10 || !p[n])) return 1;
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return 0;
}
// the components onto the disk from the packages, and those an upgrade
// takes off: one that was copied there is installed first, so that its
// record is the package's and only the package's files go. 0, or 1
static int put_packages() {
    char repo[PATHW];
    int c, k, any;
    join(repo, src, "pkgs");
    any = 0;
    mark_none();
    c = 0; while (c < ncomp) { if (c_rm[c]) { any = 1; if (rec_kind(c_package[c]) == 1) mark_comp(c); } ++c; }
    c = 0; while (c < ncomp) { if (c_sel[c]) mark_comp(c); ++c; }
    kb_pre = 0; kb_post = two ? kb_two : 0;
    if (pkg_run("install", repo)) return 1;
    kb_post = 0;
    if (!any) return 0;
    mark_none();
    c = 0; while (c < ncomp) { if (c_rm[c]) mark_comp(c); ++c; }
    k = 0; while (k < ni) { if (i_mark[k] && !rec_kind(i_name[k])) i_mark[k] = 0; ++k; }
    if (pkg_run("remove", repo)) return 1;
    rc_removed();
    return 0;
}

// ---- the other word's system, on partition 3 (two) ----
static int boot_file(char *name);
static int fonts_ok, fonts_other;      // c4fonts.tar in this word's /boot, the other's: the menu's screen entries load it
static int net_kernel(char *name);
// the display's faces (plan-fonts) into IROOT's /boot: the repository's
// kernel package's, else the boot disc's. 1 if they are there. (Not
// boot_file: the two words' /boot have the same name for them)
static int fonts_file() {
    char from[PATHW], to[PATHW];
    if (net_kernel("c4fonts.tar")) return 1;
    join(to, iroot, "boot"); join(to, to, "c4fonts.tar");
    join(from, src, "boot"); join(from, from, "c4fonts.tar");
    return copy_one(from, to) >= 0;
}
// The components' packages carry the word (base-32, base-64): ON, the
// other word's names in c_package and its INDEX read, pkg and /boot's
// files at /mnt/other; off, this word's again
static char *c_pkg1[MAXC];             // the components' own (this word's) package names
static char c_pkg2[MAXC * 40];         // the other word's, 40 bytes each
static char two_none[256];             // the components it has no package of
static void other_word(int on) {
    char suf[8], t[16];
    int c, n;
    iword = on ? ow : word;
    iroot = on ? "/mnt/other" : "/mnt/install";
    ustrcpy(suf, "-"); ustrcat(suf, uitoa(word, t));
    c = 0;
    while (c < ncomp) {
        if (on) {
            c_pkg1[c] = c_package[c];
            n = ustrlen(c_package[c]);
            if (n > 3 && n < 38 && !ustrcmp(c_package[c] + n - 3, suf)) { cpy_to(c_pkg2 + c * 40, c_package[c], n - 1); ustrcat(c_pkg2 + c * 40, uitoa(ow, t)); }
            else cpy_to(c_pkg2 + c * 40, n < 40 ? c_package[c] : "", 40);       // a word's own data (doom-shareware), or none
            c_package[c] = c_pkg2 + c * 40;
        } else if (c_pkg1[c]) c_package[c] = c_pkg1[c];
        ++c;
    }
    load_index();
}
// the other system's packages marked: the components chosen, but those
// it has none of (TWO_NONE says them). 0, or 1 where it has no base
static int other_marks() {
    char t[16];
    int c;
    mark_none();
    two_none[0] = 0;
    if (cbase < 0 || !c_package[cbase][0] || pkg_of(c_package[cbase]) < 0) {
        ustrcpy(line, "the packages have no "); ustrcat(line, uitoa(ow, t)); ustrcat(line, "-bit system (no base for it)");
        return 1;
    }
    c = 0;
    while (c < ncomp) {
        if (c_sel[c] && !is_yes(c_hidden[c])) {
            if (c_package[c][0] && pkg_of(c_package[c]) >= 0) mark_comp(c);
            else if (ustrlen(two_none) + ustrlen(c_name[c]) + 2 < 256) { if (two_none[0]) ustrcat(two_none, " "); ustrcat(two_none, c_name[c]); }
        }
        ++c;
    }
    return 0;
}
// KB_TWO: what the other system takes, from its packages. 0, or 1
static int two_size() {
    int k, r;
    other_word(1);
    r = other_marks();
    kb_two = 8192;                                     // c4pc and the kernel
    k = 0; while (k < ni) { if (i_mark[k]) kb_two = kb_two + i_kb[k]; ++k; }
    other_word(0);
    if (r) return fail(line);
    return 0;
}
// the KB both systems need on their partitions, with an ext2's own blocks
// and room for the person's
static int need_kb(int kb) { return kb + kb / 8 + 16384; }
// two systems: partition 3's sectors of AVAIL (both systems' room): its
// share as its packages are of both systems', at least what they need
static int split(int avail) {
    int mb, p3;
    mb = avail / 2048;
    p3 = mb / 4 * ((kb_two + 1023) / 1024) / (((kb_all + kb_two) + 1023) / 1024 / 4 + 1);
    if (p3 < need_kb(kb_two) / 1024 + 1) p3 = need_kb(kb_two) / 1024 + 1;
    if (p3 > mb) p3 = mb;
    return p3 * 2048;
}
// the files of partition 1's /etc the other system takes too: the name,
// the users and their passwords, what it starts, pkg's repositories, the
// answers (install.conf says there are two)
static char *TWO_ETC = "hostname passwd shadow group doas.conf rc pkg.conf pkg/repo-ca.crt install.conf";
// The other word's system onto partition 3, mounted at /mnt/other: its
// packages for the components chosen (pkg -R --arch, from the source
// partition 1's came from), the /boot files its entries in the menu name,
// and partition 1's TWO_ETC and the users' homes (empty, theirs). On an
// upgrade its packages and /boot only, its own files kept. 0, or 1
static int put_other(char *disk, int d) {
    char repo[PATHW], a[PATHW], b[PATHW], name[NAMEW], t[16], *p;
    int k;
    long st[ST_WORDS];
    int i;
    umkdir("/mnt/other");
    if (ksys(SYS_MOUNT, 8 + d * 4 + 2, (long)"/mnt/other", 0) < 0) return fail("partition 3 could not be mounted at /mnt/other (dmesg says why)");
    ustrcpy(buf, "the "); ustrcat(buf, uitoa(ow, t)); ustrcat(buf, "-bit system beside it, ");
    ustrcat(buf, uitoa(kb_two / 1024, t)); ustrcat(buf, " MB in packages, onto "); ustrcat(buf, dev3);
    if (upgrade) ustrcat(buf, ", over what is there");
    step("copy", buf);
    other_word(1);
    if (other_marks()) { other_word(0); ksys(SYS_UMOUNT, (long)"/mnt/other", 0, 0); return fail(line); }
    if (two_none[0]) { ustrcpy(buf, "the other system has no package of: "); ustrcat(buf, two_none); ustrcat(buf, " (left out of it)"); warn(buf); }
    join(repo, src, "pkgs");
    kb_pre = kb_done; kb_post = 0;
    if (pkg_run("install", repo)) { other_word(0); ksys(SYS_UMOUNT, (long)"/mnt/other", 0, 0); return 1; }
    umkdir("/mnt/other/tmp"); uchmod("/mnt/other/tmp", 1023);
    umkdir("/mnt/other/mnt"); umkdir("/mnt/other/boot");
    // its c4pc and kernel, for the menu's entries of its word
    k = 0;
    while (k < nchosen) {
        if (uatoi(v_word[v_order[k]]) == ow && (boot_file(v_machine[v_order[k]]) < 0 || boot_file(v_module[v_order[k]]) < 0)) {
            other_word(0); ksys(SYS_UMOUNT, (long)"/mnt/other", 0, 0);
            return fail("the other system's c4pc or kernel could not be copied into its /boot");
        }
        ++k;
    }
    fonts_other = fonts_file();
    other_word(0);
    if (!upgrade) {
        p = TWO_ETC;
        umkdir("/mnt/other/etc"); umkdir("/mnt/other/etc/pkg");
        while (*p) {
            k = 0; while (p[k] && p[k] != ' ' && k < NAMEW - 1) { name[k] = p[k]; ++k; }
            name[k] = 0; p = p + k; while (*p == ' ') ++p;
            join(a, "/mnt/install/etc", name); join(b, "/mnt/other/etc", name);
            if (ustat2(a, st, ST_WORDS) < 0) continue;
            uunlink(b);
            if (copy_one(a, b) < 0) { warn("a file of /etc could not be copied to the other system"); continue; }
            like(b, st, 1);
        }
        umkdir("/mnt/other/home");
        i = 0;
        while ((k = udirent("/mnt/install/home", i, name)) >= 0) {
            ++i;
            if (k != 1) continue;
            join(a, "/mnt/install/home", name); join(b, "/mnt/other/home", name);
            if (ustat2(a, st, ST_WORDS) < 0) continue;
            umkdir(b);
            like(b, st, 1);
        }
    }
    ksys(SYS_SYNC, 0, 0, 0);
    if (ksys(SYS_UMOUNT, (long)"/mnt/other", 0, 0) < 0) warn("/mnt/other could not be unmounted: partition 3 is written, but shut down before you boot from it");
    return 0;
}

// is task ID a shell (c4ix-sh): persist -d, the desktop boot's daemon
// (init's "persist -d 60 &"), is; the boot's unpacking never is
static int shell_task(int id) {
    long info[TASKINFO_WORDS];
    int i;
    i = 0;
    while (utaskinfo(i, info)) { if (info[0] == id) return !ustrncmp((char *)(info + 8), "c4ix-sh", 7); ++i; }
    return 0;
}
// the root archive (c4ix-root.tgz: the sources, the libraries) is still
// being unpacked, in the background, when a console's boot is done:
// wait for it, or the disk would get half the tree (a persist the shell
// started is the daemon, which runs on: not waited for)
static void wait_unpack() {
    long info[TASKINFO_WORDS];
    int i, busy, s;
    s = 0;
    for (;;) {
        busy = 0;
        i = 0;
        while (utaskinfo(i, info)) {
            if (info[2] != TS_ZOMBIE && !ustrncmp((char *)(info + 8), "c4ix-persist", 12) && !shell_task(info[1])) busy = 1;
            ++i;
        }
        if (!busy) return;
        if (!s) { step("wait", "waiting for the system's files to finish unpacking"); s = 1; }
        umsleep(500);
    }
}
// is NAME a line of LIST ("NAME\n" each)
static int named(char *list, char *name) {
    char *p;
    int k;
    p = list;
    while (*p) {
        k = 0;
        while (name[k] && p[k] == name[k]) ++k;
        if (!name[k] && p[k] == 10) return 1;
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return 0;
}
// the boot disc's /boot file NAME to the new disk's /boot, once. 0, or -1
static int net_kernel(char *name);
static int boot_file(char *name) {
    char from[PATHW], to[PATHW];
    if (named(boot_done, name) || ustrlen(boot_done) + ustrlen(name) + 2 >= 2048) return 0;
    ustrcat(boot_done, name); ustrcat(boot_done, "\n");
    join(to, iroot, "boot"); join(to, to, name);
    // the repository's kernel package put it there, newer than the CD's
    if (net_kernel(name)) { if (!progress) uprintf("c4si:   /boot/%s (the repository's kernel package)\n", name); return 0; }
    join(from, src, "boot");
    join(from, from, name);
    if (copy_one(from, to) < 0) return 0 - 1;
    if (!progress) uprintf("c4si:   /boot/%s\n", name);
    return 0;
}

// the swap partition's MB that leaves the system room on a disk of
// SECTORS: WANT, or half of it, or none
static int swap_fit(int sectors, int want) {
    while (want > 0 && ((sectors - START - want * 2048) / 2048 * 2048) / 2 < need_kb(kb_all) + (two ? need_kb(kb_two) : 0))
        want = want == 512 ? 256 : 0;
    return want;
}

// ---- the menu (versions.txt's entries; docs/c4ix-install.md) ----
static char cfg[CFGMAX];
static char root_arg[64];              // UUID=..., or hdNp1
static char *sizes[] = { "800x600", "1024x768", "1280x720", "1280x800", "1280x1024", "1366x768", "1440x900",
                         "1600x900", "1600x1200", "1680x1050", "1920x1080", "1920x1200", 0 };
// P's text with @ROOT@ ROOT's, onto O: where it ends
static char *subst(char *o, char *p, char *root) {
    while (*p) {
        if (!ustrncmp(p, "@ROOT@", 6)) { o = ustpcpy(o, root); p = p + 6; }
        else { *o = *p; ++o; ++p; }
    }
    *o = 0;
    return o;
}
static char *size_name(char *o, char *wxh) {
    while (*wxh) { if (*wxh == 'x') o = ustpcpy(o, " x "); else { *o = *wxh; ++o; } ++wxh; }
    *o = 0;
    return o;
}
// the menu, from the versions chosen, into cfg: its bytes
static int make_menu() {
    char *o, t[16], *gui, *bp;
    int k, v, screens;
    gui = a_screen[0] ? a_screen : "1024x768";
    o = cfg;
    if (vdef >= 0) { o = ustpcpy(o, "set default=\""); o = ustpcpy(o, v_title[vdef]); o = ustpcpy(o, "\"\n"); }
    o = ustpcpy(o, "# This disk's menu, made by c4si (src/c4ix/user/c4si.c) from the\n");
    o = ustpcpy(o, "# versions chosen (/usr/share/install/versions.txt; /etc/install.conf has\n");
    o = ustpcpy(o, "# the choices). / is partition 1's, found by --root wherever the disk is.\n");
    if (two) {
        o = ustpcpy(o, "# The "); o = ustpcpy(o, uitoa(ow, t)); o = ustpcpy(o, "-bit system's entries are partition 3's: its /boot, its /.\n");
    }
    o = ustpcpy(o, "set timeout="); o = ustpcpy(o, uitoa(a_timeout, t)); o = ustpcpy(o, "\n");
    screens = 0;
    k = 0; while (k < nchosen) { if (is_yes(v_screen[v_order[k]])) screens = 1; ++k; }
    if (screens) {
        o = ustpcpy(o, "if [ -z \"$c4pc_gui\" ]; then set c4pc_gui="); o = ustpcpy(o, gui); o = ustpcpy(o, "; fi\n");
        o = ustpcpy(o, "export c4pc_gui\ninsmod all_video\n");
    }
    o = ustpcpy(o, "serial --unit=0 --speed=115200\nterminal_input console serial\nterminal_output console serial\n");
    k = 0;
    while (k < nchosen) {
        v = v_order[k];
        o = ustpcpy(o, "menuentry \""); o = ustpcpy(o, v_title[v]); o = ustpcpy(o, "\" {\n");
        if (is_yes(v_screen[v])) o = ustpcpy(o, "  set gfxpayload=${c4pc_gui}x32,${c4pc_gui},1024x768x32,1024x768\n");
        else o = ustpcpy(o, "  set gfxpayload=text\n");
        // the other word's: partition 3's files and / (GRUB's prefix, its
        // core.img's, is (hd0,msdos1): the disk GRUB booted from is hd0)
        bp = uatoi(v_word[v]) != word ? "(hd0,msdos3)/boot/" : "/boot/";
        o = ustpcpy(o, "  multiboot "); o = ustpcpy(o, bp); o = ustpcpy(o, v_machine[v]);
        if (is_yes(v_screen[v])) o = ustpcpy(o, " --gui $c4pc_gui");
        o = ustpcpy(o, " "); o = subst(o, v_args[v], uatoi(v_word[v]) != word ? root3 : root_arg); o = ustpcpy(o, "\n");
        o = ustpcpy(o, "  module "); o = ustpcpy(o, bp); o = ustpcpy(o, v_module[v]); o = ustpcpy(o, " "); o = ustpcpy(o, v_module[v]);
        if (is_yes(v_screen[v]) && (uatoi(v_word[v]) == word ? fonts_ok : fonts_other)) { o = ustpcpy(o, "\n  module "); o = ustpcpy(o, bp); o = ustpcpy(o, "c4fonts.tar c4fonts.tar fonts"); }
        o = ustpcpy(o, "\n}\n");
        ++k;
    }
    if (screens) {
        o = ustpcpy(o, "submenu \"Screen size: $c4pc_gui (for the desktop entries)\" {\n");
        k = 0;
        while (sizes[k]) {
            o = ustpcpy(o, "  menuentry \""); o = size_name(o, sizes[k]); o = ustpcpy(o, "\" { set c4pc_gui=");
            o = ustpcpy(o, sizes[k]); o = ustpcpy(o, "; export c4pc_gui; configfile /boot/grub/grub.cfg }\n");
            ++k;
        }
        o = ustpcpy(o, "}\n");
    }
    return o - cfg;
}
// is partition 1's system the 64-bit one, by its menu B: its entries boot
// c4pcw64.elf from its /boot, and partition 3's (the other system's,
// (hd0,msdos3)/boot/...) are not its own
static int menu_is64(char *b) {
    int i;
    i = 0;
    while (b[i]) {
        if (!ustrncmp(b + i, "c4pcw64", 7) && !(i >= 18 && !ustrncmp(b + i - 18, "(hd0,msdos3)/boot/", 18))) return 1;
        ++i;
    }
    return 0;
}
// a partition's ext2 uuid (its superblock, sector 2 of it, from LBA P1),
// "UUID=xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx" in OUT; else DEV1
static void find_root(int d, int p1, char *dev1, char *out) {
    char sb[512], *o;
    int i, c;
    ustrcpy(out, dev1);
    if (blkio(d, p1 + 2, 1, sb, 0) < 0) return;
    if ((sb[56] & 255) != 0x53 || (sb[57] & 255) != 0xEF) return;
    o = ustpcpy(out, "UUID=");
    i = 0;
    while (i < 16) {
        if (i == 4 || i == 6 || i == 8 || i == 10) { *o = '-'; ++o; }
        c = (sb[104 + i] >> 4) & 15; *o = c < 10 ? '0' + c : 'a' + c - 10; ++o;
        c = sb[104 + i] & 15; *o = c < 10 ? '0' + c : 'a' + c - 10; ++o;
        ++i;
    }
    *o = 0;
}

// ---- what the new system is told ----
static int write_file(char *path, char *s, int n) {
    int fd;
    if ((fd = uopen(path, O_WR + O_CREATE + O_TRUNCATE)) < 0) return 0 - 1;
    if (n && write(fd, s, n) != n) { uclose(fd); return 0 - 1; }
    return uclose(fd);
}

// ---- the person's account (plan-nonroot.md NR6) ----
// The system's own users come over (root, the servers', nobody: uids below
// 1000 and from 65534), the running system's people do not (the live CD's
// live), and the person is added: uid 1000, a group of their own, in wheel
// and users; root's password locked (decision 1: the person acts as root by
// doas); /etc/doas.conf the person's way to root, by their password with
// persist or with none; /etc/c4ix.conf the console's login, and the
// automatic one where asked; their home, theirs and 0700.
static char acct_buf[16384], acct_out[16384], acct_keep[2048];
static int line_uid(char *l, int field) {
    int k;
    k = 0;
    while (*l && *l != 10 && k < field) { if (*l == ':') ++k; ++l; }
    if (k < field || *l < '0' || *l > '9') return 0 - 1;
    return uatoi(l);
}
static int kept_name(char *l) {
    // is L's first field among acct_keep's " NAME " list
    char nm[40];
    int k;
    k = 0;
    while (l[k] && l[k] != ':' && l[k] != 10 && k < 38) { nm[k + 1] = l[k]; ++k; }
    nm[0] = ' '; nm[k + 1] = ' '; nm[k + 2] = 0;
    return has_word(acct_keep, nm + 1, k) != 0;
}
// FILE's system lines, then ADD: BYID 1, a uid below 1000 or from 65534 in
// field 2 (passwd); -1, a name acct_keep has (shadow)
static int acct_rewrite(char *file, int bygid, char *add) {
    char *p, *q, *o;
    int n, id, sys;
    if ((n = uslurp(file, acct_buf, 16383)) < 0) n = 0;
    acct_buf[n] = 0;
    o = acct_out;
    p = acct_buf;
    while (*p) {
        q = p; while (*q && *q != 10) ++q;
        id = line_uid(p, 2);
        sys = bygid >= 0 ? (id >= 0 && (id < 1000 || id >= 65534)) : kept_name(p);
        if (sys && o - acct_out + (q - p) + 2 < 16000) { memcpy(o, p, q - p); o = o + (q - p); *o++ = 10; }
        p = *q ? q + 1 : q;
    }
    o = ustpcpy(o, add);
    return write_file(file, acct_out, o - acct_out);
}
static void acct_names() {
    // acct_keep: " root www ... nobody " -- the system users kept
    char *p, *q;
    int n, id, k;
    acct_keep[0] = ' '; acct_keep[1] = 0;
    if ((n = uslurp("/mnt/install/etc/passwd", acct_buf, 16383)) < 0) n = 0;
    acct_buf[n] = 0;
    p = acct_buf;
    while (*p) {
        q = p; while (*q && *q != 10) ++q;
        id = line_uid(p, 2);
        if (id >= 0 && (id < 1000 || id >= 65534)) {
            k = ustrlen(acct_keep);
            while (*p != ':' && p < q && k < 2040) acct_keep[k++] = *p++;
            acct_keep[k++] = ' '; acct_keep[k] = 0;
        }
        p = *q ? q + 1 : q;
    }
}
// the group lines, the person added to wheel's and users' members (the
// running system's people taken out of every list)
static int acct_groups(char *user) {
    char *p, *q, *o, *m, nm[40];
    int n, id, k, any;
    if ((n = uslurp("/mnt/install/etc/group", acct_buf, 16383)) < 0) n = 0;
    acct_buf[n] = 0;
    o = acct_out;
    p = acct_buf;
    while (*p) {
        q = p; while (*q && *q != 10) ++q;
        id = line_uid(p, 2);
        if (id >= 0 && (id < 1000 || id >= 65534) && o - acct_out + (q - p) + 80 < 16000) {
            // NAME:x:GID: then the members, each kept if a system user's
            m = p; k = 0;
            while (m < q && k < 3) { if (*m == ':') ++k; ++m; }
            memcpy(o, p, m - p); o = o + (m - p);
            any = 0;
            while (m < q) {
                k = 0;
                while (m < q && *m != ',' && k < 38) nm[k++] = *m++;
                nm[k] = 0;
                if (m < q) ++m;
                if (k && has_word(acct_keep, nm, k)) { if (any) *o++ = ','; o = ustpcpy(o, nm); any = 1; }
            }
            if (ustarts(p, "wheel:") || ustarts(p, "users:")) { if (any) *o++ = ','; o = ustpcpy(o, user); }
            *o++ = 10;
        }
        p = *q ? q + 1 : q;
    }
    o = ustpcpy(o, user); o = ustpcpy(o, ":x:1000:\n");
    return write_file("/mnt/install/etc/group", acct_out, o - acct_out);
}
static int write_account() {
    char line[400], *o;
    int k, bad;
    if (!a_user[0]) return 0;
    bad = 0;
    k = 0;
    while (a_user[k]) { if (!((a_user[k] >= 'a' && a_user[k] <= 'z') || (a_user[k] >= '0' && a_user[k] <= '9') || a_user[k] == '_' || a_user[k] == '-')) bad = 1; ++k; }
    if (bad || a_user[0] == '-' || !ustrcmp(a_user, "root")) return fail("user= is a name of a-z, 0-9, _ and -, not root's");
    if (a_hash[0] != '$' || (a_hash[1] != '5' && a_hash[1] != '6') || a_hash[2] != '$') return fail("pwhash= is a crypt hash ($5$... or $6$...)");
    k = 0;
    while (a_full[k]) { if (a_full[k] == ':') a_full[k] = ' '; ++k; }
    step("account", "your account, and root's password locked");
    acct_names();
    if (has_word(acct_keep, a_user, ustrlen(a_user))) return fail("user= is one of the system's own users");
    o = line; o = ustpcpy(o, a_user); o = ustpcpy(o, ":x:1000:1000:"); o = ustpcpy(o, a_full); o = ustpcpy(o, ":/home/");
    o = ustpcpy(o, a_user); o = ustpcpy(o, ":/bin/sh\n"); *o = 0;
    if (acct_rewrite("/mnt/install/etc/passwd", 1, line) < 0) return fail("/etc/passwd could not be written");
    // shadow: the kept users' lines, root's locked, the person's hash
    o = line; o = ustpcpy(o, a_user); o = ustpcpy(o, ":"); o = ustpcpy(o, a_hash); o = ustpcpy(o, ":::::::\n"); *o = 0;
    if (acct_rewrite("/mnt/install/etc/shadow", 0 - 1, line) < 0) return fail("/etc/shadow could not be written");
    // root's password locked on an install; on an upgrade (decision 11) it
    // stays as it was: the disk's owner may log in as root by it
    if (!upgrade && (k = uslurp("/mnt/install/etc/shadow", acct_buf, 16383)) > 0) {
        acct_buf[k] = 0;
        if (ustarts(acct_buf, "root:")) {
            o = acct_out; o = ustpcpy(o, "root:*:::::::\n");
            k = 0; while (acct_buf[k] && acct_buf[k] != 10) ++k;
            if (acct_buf[k]) o = ustpcpy(o, acct_buf + k + 1);
            write_file("/mnt/install/etc/shadow", acct_out, o - acct_out);
        }
    }
    uchmod("/mnt/install/etc/shadow", 384);
    if (acct_groups(a_user) < 0) return fail("/etc/group could not be written");
    o = line; o = ustpcpy(o, "# /etc/doas.conf (man doas.conf): the wheel group may act as anyone, by\n");
    o = ustpcpy(o, a_nopass ? "# no password (the installer's choice).\npermit nopass :wheel\n"
                            : "# their own password, asked again after 5 minutes (persist).\npermit persist :wheel\n");
    *o = 0;
    if (write_file("/mnt/install/etc/doas.conf", line, o - line) < 0) return fail("/etc/doas.conf could not be written");
    uchmod("/mnt/install/etc/doas.conf", 384);
    o = line; o = ustpcpy(o, "login on\n");
    if (a_autologin) { o = ustpcpy(o, "autologin "); o = ustpcpy(o, a_user); o = ustpcpy(o, "\n"); }
    *o = 0;
    if (write_file("/mnt/install/etc/c4ix.conf", line, o - line) < 0) return fail("/etc/c4ix.conf could not be written");
    uchmod("/mnt/install/etc/c4ix.conf", 420);
    umkdir("/mnt/install/home");
    o = line; o = ustpcpy(o, "/mnt/install/home/"); o = ustpcpy(o, a_user); *o = 0;
    umkdir2(line, 448 | UMODE_GIVEN);
    uchown(line, 1000, 1000, 0);
    uchmod(line, 448);
    if (progress) uprintf("@account %s%s\n", a_user, a_autologin ? " autologin" : "");
    return 0;
}
// a service's boot script line, and whether it is the line's of service S
static char *svc_line(char *s) {
    if (!ustrcmp(s, "sshd")) return "dropbear -p 22";
    if (!ustrcmp(s, "c4exporter")) return "c4exporter -d";
    if (!ustrcmp(s, "ftpserver")) return "ftpserver";
    if (!ustrcmp(s, "httpd")) return "httpd -d -q /var/www";
    if (!ustrcmp(s, "ce")) return "ce start";
    if (!ustrcmp(s, "hvweb")) return "hvweb -d";      // its password made at its first start
    return 0;
}
static int svc_owns(char *ln) {
    return ustarts(ln, "dropbear ") || ustarts(ln, "c4exporter ") || line_is(ln, "ftpserver") || ustarts(ln, "ftpserver ") || ustarts(ln, "httpd ") ||
           ustarts(ln, "ce ") || ustarts(ln, "hvweb ");
}
// whether service S is chosen, and its component installed
static int svc_chosen(char *s) {
    int c;
    c = 0;
    while (c < ncomp) { if (c_sel[c] && !ustrcmp(c_service[c], s) && has_word(a_svcs, s, ustrlen(s))) return 1; ++c; }
    return 0;
}
// /etc/rc: the servers chosen on at boot, every other line as it was
static int write_rc() {
    char *o, *p, *q, *l;
    int n, c, k;
    o = buf;
    if ((n = uslurp("/mnt/install/etc/rc", text, 16383)) > 0) {
        text[n] = 0;
        p = text;
        while (*p) {
            q = p; while (*q && *q != 10) ++q;
            if (!svc_owns(p)) { memcpy(o, p, q - p); o = o + (q - p); *o = 10; ++o; }
            p = *q ? q + 1 : q;
        }
    } else o = ustpcpy(o, "# /etc/rc: the boot script. sh runs it at every boot, once the system's\n"
                         "# files are there (init.c). c4si wrote the servers chosen; sshd on and\n"
                         "# c4exporter on (and off) change their own lines.\n");
    k = 0;
    c = 0;
    while (c < ncomp) {
        if (c_sel[c] && c_service[c][0] && has_word(a_svcs, c_service[c], ustrlen(c_service[c])) && (l = svc_line(c_service[c]))) {
            // ce start runs an httpd of its own, which serves /var/www too
            if (!ustrcmp(c_service[c], "httpd") && svc_chosen("ce")) l = 0;
            if (l) { o = ustpcpy(o, l); *o = 10; ++o; ++k; }
            if (!ustrcmp(c_service[c], "sshd")) {
                char *av[6];
                umkdir("/mnt/install/etc/dropbear");
                av[0] = "dropbearkey"; av[1] = "-t"; av[2] = "ed25519"; av[3] = "-f"; av[4] = "/mnt/install/etc/dropbear/dropbear_ed25519_host_key"; av[5] = 0;
                if (!is_file(av[4], &n) && run("/bin/dropbearkey", 5, av) != 0) warn("dropbearkey could not make the SSH host key: sshd on makes it");
            }
            if (!ustrcmp(c_service[c], "httpd") || !ustrcmp(c_service[c], "ce")) {
                umkdir("/mnt/install/var"); umkdir("/mnt/install/var/www");
                if (!is_file("/mnt/install/var/www/index.html", &n))
                    write_file("/mnt/install/var/www/index.html", "<html><body><h1>C4IX</h1><p>httpd serves /var/www.</p></body></html>\n", 69);
            }
        }
        ++c;
    }
    *o = 0;
    return write_file("/mnt/install/etc/rc", buf, o - buf);
}
// /etc/desktop.apps: the Go menu's lines but those of components left out
static int write_apps() {
    char *o, *p, *q;
    int n, i, drop;
    if ((n = uslurp("/mnt/install/etc/desktop.apps", text, 16383)) <= 0) return 0;
    text[n] = 0;
    o = buf; p = text;
    while (*p) {
        q = p; while (*q && *q != 10) ++q;
        drop = 0;
        i = 0;
        while (i < napp) {
            if (!c_sel[app_comp[i]] && ustrlen(app_line[i]) == q - p && !ustrncmp(p, app_line[i], q - p)) drop = 1;
            ++i;
        }
        if (!drop) { memcpy(o, p, q - p); o = o + (q - p); *o = 10; ++o; }
        p = *q ? q + 1 : q;
    }
    return write_file("/mnt/install/etc/desktop.apps", buf, o - buf);
}
// the date, YYYY-MM-DD, into O (from the days since 1970: H. Hinnant's
// civil_from_days)
static char *date(char *o) {
    long t[2];
    int z, era, doe, yoe, y, doy, mp, d, m;
    char n[12];
    if (uclock(0, t) < 0) return ustpcpy(o, "unknown");
    z = t[0] / 86400 + 719468;
    era = z / 146097;
    doe = z - era * 146097;
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = yoe + era * 400;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) ++y;
    o = ustpcpy(o, uitoa(y, n)); *o = '-'; ++o;
    if (m < 10) { *o = '0'; ++o; } o = ustpcpy(o, uitoa(m, n)); *o = '-'; ++o;
    if (d < 10) { *o = '0'; ++o; } o = ustpcpy(o, uitoa(d, n));
    *o = 0;
    return o;
}
// /etc/install.conf: what was chosen (an answers file again), and when
static int write_conf(char *disk) {
    char *o, t[16], ver[128];
    int c, k, n;
    o = buf;
    o = ustpcpy(o, "# what c4si put on this disk (src/c4ix/user/c4si.c): its answers\n");
    o = ustpcpy(o, "mode="); o = ustpcpy(o, upgrade ? "upgrade" : "install");
    o = ustpcpy(o, "\ndisk="); o = ustpcpy(o, disk);
    o = ustpcpy(o, "\nword="); o = ustpcpy(o, uitoa(word, t));
    o = ustpcpy(o, "\ncomponents=");
    c = 0; k = 0;
    while (c < ncomp) { if (c_sel[c]) { if (k) { *o = ' '; ++o; } o = ustpcpy(o, c_name[c]); k = 1; } ++c; }
    o = ustpcpy(o, "\nservices="); o = ustpcpy(o, a_svcs);
    o = ustpcpy(o, "\nversions=");
    k = 0; while (k < nchosen) { if (k) { *o = ' '; ++o; } o = ustpcpy(o, v_id[v_order[k]]); ++k; }
    o = ustpcpy(o, "\ndefault="); if (vdef >= 0) o = ustpcpy(o, v_id[vdef]);
    o = ustpcpy(o, "\nscreen="); o = ustpcpy(o, a_screen[0] ? a_screen : "1024x768");
    o = ustpcpy(o, "\ntimeout="); o = ustpcpy(o, uitoa(a_timeout, t));
    o = ustpcpy(o, "\nroot="); o = ustpcpy(o, root_arg);
    // two systems: the other's word and partition 3's root
    if (two) { o = ustpcpy(o, "\nother="); o = ustpcpy(o, uitoa(ow, t)); o = ustpcpy(o, " "); o = ustpcpy(o, root3); }
    o = ustpcpy(o, "\ninstalled="); o = date(o);
    n = uslurp("/proc/version", ver, 127);
    if (n > 0) { ver[n] = 0; k = 0; while (ver[k] && ver[k] != 10) ++k; ver[k] = 0; o = ustpcpy(o, "\nfrom="); o = ustpcpy(o, ver); }
    *o = 10; ++o;
    return write_file("/mnt/install/etc/install.conf", buf, o - buf);
}
// ---- the package records (/usr/lib/pkg/records: the package system's,
// plan-packages.md): NAME.files a line a file, "PATH SIZE -", the path
// escaped as /etc/fstab's are; NAME.pkg the component's stanza ----
static char *rec;                      // "C PATH SIZE\n" a file, C its component's byte
static int recn;
static void rec_tree(char *dir, int top) {
    char name[NAMEW], sub[PATHW], *rel, t[16];
    int i, k, c;
    long st[4];
    int n;
    i = 0;
    while ((k = udirent(dir, i, name)) >= 0) {
        ++i;
        if (top && (skip_top(name) || !ustrcmp(name, "boot"))) continue;
        if (ustrlen(dir) + ustrlen(name) + 2 >= PATHW) continue;
        join(sub, dir, name);
        rel = sub + 12;                                    // past /mnt/install
        if (!ustrcmp(rel, "/var/lib/pkg") || !ustrcmp(rel, "/usr/lib/pkg/records")) continue;
        if (k == 1) { rec_tree(sub, 0); continue; }
        if (ustat(sub, st) < 0 || (c = owner(rel)) < 0) continue;
        if (recn + ustrlen(rel) * 4 + 32 >= RECMAX) continue;
        rec[recn++] = 'A' + c;
        while (*rel) {
            if (*rel == '\\') { rec[recn++] = '\\'; rec[recn++] = '\\'; }
            else if (*rel == ' ') { ustrcpy(rec + recn, "\\040"); recn = recn + 4; }
            else if (*rel == 9) { ustrcpy(rec + recn, "\\011"); recn = recn + 4; }
            else if (*rel == 10) { ustrcpy(rec + recn, "\\012"); recn = recn + 4; }
            else rec[recn++] = *rel;
            ++rel;
        }
        rec[recn++] = ' ';
        n = ustrlen(uitoa(st[1], t)); memcpy(rec + recn, t, n); recn = recn + n;
        rec[recn++] = ' '; rec[recn++] = '-'; rec[recn++] = 10;
    }
}
static int write_records() {
    char path[PATHW], *o, *p, *q;
    int c, fd;
    if (!(rec = malloc(RECMAX))) { warn("no memory for the package records"); return 0; }
    recn = 0;
    rec_tree("/mnt/install", 1);
    rec[recn] = 0;
    umkdir("/mnt/install/usr"); umkdir("/mnt/install/usr/lib"); umkdir("/mnt/install/usr/lib/pkg"); umkdir("/mnt/install/usr/lib/pkg/records");
    write_file("/mnt/install/usr/lib/pkg/records/.moved", "1\n", 2);      // pkg looks nowhere else
    c = 0;
    while (c < ncomp) {
        if (c_sel[c] && c_package[c][0]) {
            join(path, "/mnt/install/usr/lib/pkg/records", c_package[c]);
            ustrcat(path, ".files");
            if ((fd = uopen(path, O_WR + O_CREATE + O_TRUNCATE)) >= 0) {
                p = rec;
                while (*p) {
                    q = p; while (*q && *q != 10) ++q;
                    if (*p == 'A' + c) write(fd, p + 1, q - p);    // the line and its newline
                    p = *q ? q + 1 : q;
                }
                uclose(fd);
            }
            join(path, "/mnt/install/usr/lib/pkg/records", c_package[c]);
            ustrcat(path, ".pkg");
            o = buf;
            o = ustpcpy(o, "name: "); o = ustpcpy(o, c_package[c]);
            o = ustpcpy(o, "\nversion: 0\narch: "); o = ustpcpy(o, word == 64 ? "ix64" : "ix32");
            o = ustpcpy(o, "\ngroup: "); o = ustpcpy(o, c_group[c]);
            o = ustpcpy(o, "\nsummary: "); o = ustpcpy(o, c_summary[c]);
            // "install", c4si's name when pkg learnt to distrust such records:
            // every pkg, old and new, knows it by that word (pkg.c)
            o = ustpcpy(o, "\ninstalled-by: install\n");
            write_file(path, buf, o - buf);
        }
        ++c;
    }
    free(rec);
    return 0;
}

// the disk's /etc/pkg.conf, on every install and upgrade (since
// 2026-12-26; the user: "default to the HTTPS source, and allow users to
// drop it back to HTTP if they need the performance"): the public
// repository's line, so that pkg upgrade finds what is newer over the
// internet. It goes after the other repo lines (the CD's: faster, where
// the CD is in); a guest's goes first, as since 2026-12-21, its CD's line
// kept only where the machine has the CD (CD). repo=http://pkgs.jaithe.dev/
// makes it plain http. A pkg.conf that names an internet repository
// already, or whose public line pkg repo --off took out, is left as it is
// -- but for the http:// line c4si wrote before 2026-12-23, made https://
// unless pkg repo --http chose it -- and a repo= of the public
// repository's puts its line in all the same. base's own pkg.conf has the
// public line after the CD's (since 2026-12-26), so a PC's is left as base
// wrote it, and pkg verify finds it so; a guest's, nothing in it but the
// CD's line, the public one and comments (PLAIN: base's, or c4si's), is
// put in a guest's order all the same. pkg repo (pkg.c) writes these lines
// and comments in the same words
static char *PUBREPO = "repo https://pkgs.jaithe.dev/";
static char *OLDPUB = "repo http://pkgs.jaithe.dev/";
static char *MARK_PUB = "# the public repository, https (pkg repo --http: plain http, faster; --off: none)";
static char *MARK_HTTP = "# the public repository, plain http: chosen for speed (pkg repo --https: back to https)";
// a URL of the public repository's, either way
static int pub_url(char *u) {
    char *h;
    if (!ustrncmp(u, "https://pkgs.jaithe.dev", 23)) h = u + 23;
    else if (!ustrncmp(u, "http://pkgs.jaithe.dev", 22)) h = u + 22;
    else return 0;
    return *h == '/' || *h == ':' || *h == 10 || *h == 13 || !*h;
}
static int pub_line(char *p) { return !ustrncmp(p, "repo ", 5) && pub_url(p + 5); }
// its comment: MARK_PUB, MARK_HTTP, pkg repo --off's, or c4si's of before
static int pub_mark(char *p) { return !ustrncmp(p, "# the public repository", 23); }
static int net_line(char *p) { return !ustrncmp(p, "repo http://", 12) || !ustrncmp(p, "repo https://", 13); }
static char *next_ln(char *p) { while (*p && *p != 10) ++p; return *p ? p + 1 : p; }
static void pub_pkgconf(int guest, int cd) {
    char *p, *q, *o, *s, *mark, want[PATHW + 8];
    int n, k, len, has_net, has_off, has_old, chosen, at, first, last, plain;
    // the public line: repo='s, where it names the public repository
    ustrcpy(want, PUBREPO);
    if (pub_url(a_repo)) { ustrcpy(want, "repo "); cpy_to(want + 5, a_repo, PATHW); }
    mark = !ustrncmp(want, "repo http://", 12) ? MARK_HTTP : MARK_PUB;
    if ((n = uslurp("/mnt/install/etc/pkg.conf", text, sizeof text - 1)) < 0) n = 0;
    text[n] = 0;
    has_net = 0; has_off = 0; has_old = 0; chosen = 0; plain = 1;
    p = text;
    while (*p) {
        if (*p != 10 && *p != 13 && *p != '#' && !pub_line(p) && !line_is(p, "repo /mnt/c4pc/pkgs") && !line_is(p, "repo /usr/share/pkgs")) plain = 0;
        if (net_line(p)) has_net = 1;
        if (line_is(p, OLDPUB)) has_old = 1;
        if (line_is(p, MARK_HTTP)) chosen = 1;
        if (pub_mark(p) && !ustrncmp(p + 23, ": off", 5)) has_off = 1;
        p = next_ln(p);
    }
    // the person's choice (or a repository of their own) kept, but where
    // repo= asks for the public one otherwise
    if (!ustrcmp(want, PUBREPO) && (has_off || (has_net && !(has_old && !chosen) && !(guest && plain)))) return;
    // (a guest's plain file whose http line pkg repo --http chose: kept http)
    if (!ustrcmp(want, PUBREPO) && chosen && has_old) { ustrcpy(want, OLDPUB); mark = MARK_HTTP; }
    o = buf; at = 0 - 1; first = 0 - 1; last = 0 - 1; p = text;
    while (*p) {
        q = next_ln(p);
        // the public lines and their comments out: the one wanted goes where the first was
        if (pub_line(p) || pub_mark(p)) { if (at < 0) at = o - buf; p = q; continue; }
        if (guest && !cd && line_is(p, "repo /mnt/c4pc/pkgs")) { p = q; continue; }
        s = o;
        while (p < q) { *o = *p; ++o; ++p; }
        if (o[0 - 1] != 10) { *o = 10; ++o; }
        if (!ustrncmp(s, "repo ", 5)) { if (first < 0) first = s - buf; last = o - buf; }
    }
    len = o - buf;
    // (a guest's goes before its first repository, or where it was if earlier)
    k = guest && first >= 0 ? (at >= 0 && at < first ? at : first) : at >= 0 ? at : last >= 0 ? last : len;
    // the lines after K aside (into text), the public line, then them
    n = 0; while (k + n < len) { text[n] = buf[k + n]; ++n; }
    o = ustpcpy(buf + k, mark); *o = 10; ++o;
    o = ustpcpy(o, want); *o = 10; ++o;
    k = 0; while (k < n) { *o = text[k]; ++o; ++k; }
    if (write_file("/mnt/install/etc/pkg.conf", buf, o - buf) < 0) warn("/etc/pkg.conf could not be written: pkg upgrade may not find the public repository");
}
// what the disk's /etc/pkg.conf asks over the internet (@repo): its first
// such line's URL into repo_at; 1 the first repo line, 3 after others
// (the CD's), 0 none
static char repo_at[PATHW];
static int pkgconf_says() {
    char *p, *q;
    int n, k, nth;
    if ((n = uslurp("/mnt/install/etc/pkg.conf", text, sizeof text - 1)) <= 0) return 0;
    text[n] = 0;
    p = text; nth = 0;
    while (*p) {
        if (!ustrncmp(p, "repo ", 5)) {
            ++nth;
            if (net_line(p)) {
                q = p + 5; k = 0;
                while (*q && *q != 10 && *q != 13 && *q != ' ' && k < PATHW - 1) { repo_at[k] = *q; ++k; ++q; }
                repo_at[k] = 0;
                return nth == 1 ? 1 : 3;
            }
        }
        p = next_ln(p);
    }
    return 0;
}

// installed from the repository (source=net, both): the disk's
// /etc/pkg.conf asks it first, the CD's line and the rest kept, so that
// pkg upgrade finds it; with ca=, that CA (copied to /etc/pkg/repo-ca.crt)
// is the one its certificate must lead to. 1 when it is the first now
static int src_pkgconf() {
    char *p, *q, *o, *why, want[PATHW + 8], cal[64];
    int n, put, pub;
    if (a_src == SRC_CD) return 0;
    ustrcpy(want, "repo "); ustrcat(want, a_repo);
    // the public repository's: its own comment (pkg repo knows it), the
    // one above where pub_pkgconf put its line taken out
    pub = pub_url(a_repo);
    why = pub ? (!ustrncmp(a_repo, "http://", 7) ? MARK_HTTP : MARK_PUB) : "# the repository C4IX was installed from (c4si)";
    if ((n = uslurp("/mnt/install/etc/pkg.conf", text, sizeof text - 1)) < 0) n = 0;
    text[n] = 0;
    cal[0] = 0;
    if (a_ca[0]) {
        umkdir("/mnt/install/etc/pkg");
        if (copy_one(a_ca, "/mnt/install/etc/pkg/repo-ca.crt") < 0) warn("ca= could not be copied to /etc/pkg/repo-ca.crt: pkg on the disk does not trust the repository's certificate");
        else ustrcpy(cal, "ca /etc/pkg/repo-ca.crt");
    }
    o = buf; put = 0; p = text;
    while (*p) {
        q = p; while (*q && *q != 10) ++q;
        // the repository's line, and a ca line, go where the first repo line was
        if (!put && (!ustrncmp(p, "repo ", 5) || !ustrncmp(p, "ca ", 3))) {
            o = ustpcpy(o, why); *o = 10; ++o;
            o = ustpcpy(o, want); *o = 10; ++o;
            if (cal[0]) { o = ustpcpy(o, cal); *o = 10; ++o; }
            put = 1;
        }
        // ... and not again where it had them (nor their comment)
        if (line_is(p, want) || line_is(p, why) || (pub && pub_mark(p)) || (cal[0] && !ustrncmp(p, "ca ", 3))) { p = *q ? q + 1 : q; continue; }
        while (p < q) { *o = *p; ++o; ++p; }
        if (*p) { *o = 10; ++o; ++p; }
    }
    if (!put) {
        o = ustpcpy(o, why); *o = 10; ++o;
        o = ustpcpy(o, want); *o = 10; ++o;
        if (cal[0]) { o = ustpcpy(o, cal); *o = 10; ++o; }
    }
    *o = 0;
    return write_file("/mnt/install/etc/pkg.conf", buf, o - buf) >= 0;
}
// the system onto DEV1, mounted at /mnt/install: / as it is, but /proc,
// /tmp and /mnt, and the components left out; /boot, the menu, and the
// hypervisor's systems where its versions are chosen. 0, or 1
static int put_system1(char *disk, int d, int p1, char *dev1, int guest);
// ... and where it stops, the partition let go of, so that c4si can run
// again without a reboot ("the disk ... is mounted" before 2026-12-23)
static int put_system(char *disk, int d, int p1, char *dev1, int guest) {
    int r;
    if ((r = put_system1(disk, d, p1, dev1, guest)) != 0) ksys(SYS_UMOUNT, (long)"/mnt/install", 0, 0);
    return r;
}
static int put_system1(char *disk, int d, int p1, char *dev1, int guest) {
    char *av[5], t[16];
    int k, hv, asked, repo;
    ustrcpy(buf, "the system, "); ustrcat(buf, uitoa(kb_all / 1024, t)); ustrcat(buf, " MB ");
    if (bypkg) ustrcat(buf, "in packages");
    else { ustrcat(buf, "in "); ustrcat(buf, uitoa(files_all, t)); ustrcat(buf, " files"); }
    ustrcat(buf, ", onto "); ustrcat(buf, dev1);
    if (upgrade) ustrcat(buf, ", over what is there");
    step("copy", buf);
    if (bypkg) {
        if (put_packages()) return 1;
        // the root archive's files may be unpacking still
        wait_unpack();
        overlay = 1;
    }
    if (copy_tree("/", "/mnt/install", 1) < 0) return fail("stopped while copying: the disk is not a system that boots; install again");
    umkdir("/mnt/install/tmp");
    uchmod("/mnt/install/tmp", 1023);                    // 01777: everyone's, sticky
    umkdir("/mnt/install/mnt");
    umkdir("/mnt/install/boot");
    umkdir("/mnt/install/boot/grub");
    step("configure", "the boot menu, the boot script and what was installed");
    find_root(d, p1, dev1, root_arg);
    if (two) { ustrcpy(dev3, disk); ustrcpy(dev3 + 3, "p3"); find_root(d, p3start, dev3, root3); }
    if (!guest) {
        // c4pc and the kernels the chosen entries name (the other word's
        // go into partition 3's /boot: put_other)
        k = 0;
        while (k < nchosen) {
            if (uatoi(v_word[v_order[k]]) == word && (boot_file(v_machine[v_order[k]]) < 0 || boot_file(v_module[v_order[k]]) < 0)) return fail("c4pc or the kernel could not be copied into /boot");
            ++k;
        }
        // the display's faces (plan-fonts), when the boot disc or the
        // repository has them: without, c4pc draws in its own
        fonts_ok = fonts_file();
        k = make_menu();
        if (write_file("/mnt/install/boot/grub/grub.cfg", cfg, k) < 0) return fail("/boot/grub/grub.cfg cannot be made");
        // ... and UEFI's GRUB's (partition 4 finds it), multiboot2's
        if ((k = efi_menu(cfg, k, cfg2, CFGMAX + 4096)) < 0 || write_file("/mnt/install/boot/grub/grub-efi.cfg", cfg2, k) < 0)
            return fail("/boot/grub/grub-efi.cfg cannot be made");
        if (!progress) {
            if (vdef >= 0) uprintf("c4si:   /boot/grub/grub.cfg (first: %s)\n", v_title[vdef]);
            else uprintf("c4si:   /boot/grub/grub.cfg\n");
        }
        // the hypervisor's systems, for Machines (vm images)
        hv = 0;
        k = 0; while (k < nchosen) { if (is_yes(v_hv[v_order[k]])) hv = 1; ++k; }
        if (hv && ((k = comp_of("hypervisor")) < 0 || c_sel[k])) {
            step("images", "the hypervisor's systems into /vm/images");
            av[0] = "vm"; av[1] = "images"; av[2] = "/mnt/install/vm/images"; av[3] = 0;
            if (a_words) { av[2] = "--all-words"; av[3] = "/mnt/install/vm/images"; av[4] = 0; }
            if (run("/bin/vm", a_words ? 4 : 3, av) != 0)
                warn("the hypervisor's systems were not all copied: vm images, once booted from the disk with the CD in, copies them");
        }
    }
    if (answered && !upgrade && write_rc() < 0) warn("/etc/rc could not be written");
    if (write_apps() < 0) warn("/etc/desktop.apps could not be written");
    if (a_hostname[0]) { k = ustrlen(a_hostname); a_hostname[k] = 10; write_file("/mnt/install/etc/hostname", a_hostname, k + 1); a_hostname[k] = 0; }
    // decision 11: an upgrade adds the person only to a disk with nobody but
    // root and the system's users
    if (answered && upgrade && a_user[0]) {
        int pn, pk;
        pk = 0;
        if ((pn = uslurp("/mnt/install/etc/passwd", acct_buf, 16383)) > 0) { acct_buf[pn] = 0; pk = count_people(acct_buf); }
        if (pk > 0) warn("the disk has its people already: user= is not added on an upgrade");
        else if (write_account() < 0) return 1;
    } else if (answered && !upgrade && write_account() < 0) return 1;
    if (write_conf(disk) < 0) warn("/etc/install.conf could not be written");
    pub_pkgconf(guest, boot_disc());
    if (bypkg) src_pkgconf();
    repo = pkgconf_says();
    if (!bypkg) write_records();
    if (two && put_other(disk, d)) return 1;
    // the other word's faces were put in its /boot just now (put_other): the
    // menus again, its screen entries loading them
    if (two && fonts_other && !guest) {
        k = make_menu();
        if (write_file("/mnt/install/boot/grub/grub.cfg", cfg, k) < 0) return fail("/boot/grub/grub.cfg cannot be made");
        if ((k = efi_menu(cfg, k, cfg2, CFGMAX + 4096)) < 0 || write_file("/mnt/install/boot/grub/grub-efi.cfg", cfg2, k) < 0)
            return fail("/boot/grub/grub-efi.cfg cannot be made");
    }
    step("finish", "writing everything out");
    ksys(SYS_SYNC, 0, 0, 0);
    if (ksys(SYS_UMOUNT, (long)"/mnt/install", 0, 0) < 0) warn("/mnt/install could not be unmounted: it is written, but shut down before you boot from it");
    if (a_eject && !guest) {
        if (cd_mounted) { av[0] = "umount"; av[1] = "/mnt/c4pc"; av[2] = 0; run("/bin/umount", 2, av); }
        av[0] = "eject"; av[1] = 0;
        k = run("/bin/eject", 1, av);
        if (progress) uprintf("@eject %s\n", k == 0 ? "ok" : "failed");
    }
    // a guest, put on its own disk (hd0): from its next start, that disk,
    // / on DEV1 (the hypervisor asked: its answer says)
    asked = 0;
    if (guest && !ustrcmp(disk, "hd0")) {
        asked = hv_call(C_BOOTDEV, 1, (long)dev1, ustrlen(dev1), 0) >= 0;
        if (progress) uprintf("@boots %s\n", asked ? "disk" : "ask");
    } else if (guest && progress) uprintf("@boots other\n");
    if (repo && progress) uprintf("@repo%s %s\n", repo == 3 ? "-after" : "", repo_at);
    if (progress) { uprintf("@done %d %d %s\n", kb_done, n_files, disk); return 0; }
    uprintf("\n");
    if (upgrade) uprintf("  c4si: upgraded: %d files written, %d directories, %d MB; your own files as they were", n_files, n_dirs, kb_done / 1024);
    else uprintf("  c4si: done: %d files, %d directories, %d MB", n_files, n_dirs, kb_done / 1024);
    if (n_bad) uprintf(" (%d left out: above)", n_bad);
    if (guest && asked) {
        uprintf(".\n  It boots from %s from its next start (the hypervisor was asked):\n", disk);
        uprintf("  reboot. / is %s's, every change kept. If the hypervisor restarts\n", dev1);
        uprintf("  before this machine does, set Boots from: disk in Machines.\n");
    } else if (guest && ustrcmp(disk, "hd0")) {
        uprintf(".\n  %s is not this machine's own disk: the hypervisor boots its hd0. Give\n", disk);
        uprintf("  it to a machine as its disk (Machines' Hardware) to boot it.\n");
    } else if (guest) {
        uprintf(".\n  Shut this machine down. In the control's Machines, its Options: Boots\n");
        uprintf("  from, disk. It starts from %s then: / is %s's, every change kept.\n", disk, dev1);
    } else {
        uprintf(".\n  C4IX boots from %s now: take the CD out (or boot from the disk first,\n", disk);
        uprintf("  the VM's BIOS settings) and reboot. / is %s's: every change is kept.\n", dev1);
    }
    if (repo == 1) uprintf("  Packages: pkg asks %s first (/etc/pkg.conf).\n", repo_at);
    if (repo == 3) uprintf("  Packages: pkg asks this disk's and the CD's packages first, then %s\n  (/etc/pkg.conf; pkg repo --http makes that plain http, faster).\n", repo_at);
    uprintf("\n");
    return 0;
}

// GRUB: core.img (CORESZ bytes in core) into the N sectors from 1, then
// sector 0 from SEC0 (boot.img's code with a table). 0, or 1
static int put_grub(int d, int coresz, char *sec0) {
    int n, i, lba, k;
    n = (coresz + 511) / 512;
    i = coresz;
    while (i < n * 512) { core[i] = 0; ++i; }
    lba = 0;
    while (lba < n) {
        k = n - lba;
        if (k > RUN) k = RUN;
        if (blkio(d, 1 + lba, k, core + lba * 512, 1) < 0) return fail("the disk could not be written");
        lba = lba + k;
    }
    if (blkio(d, 0, 1, sec0, 1) < 0) return fail("the disk's first sector could not be written");
    return 0;
}
// the boot disc's /boot/efi.img into partition 4 (esp_at), a run at a time
static int put_esp(int d) {
    int fd, got, r, lba, n, i;
    ustrcpy(line, src); ustrcat(line, "/boot/efi.img");
    if ((fd = uopen(line, O_RD)) < 0) return fail("the boot disc's /boot/efi.img cannot be read");
    lba = esp_at;
    while (1) {
        got = 0;
        while (got < RUN * 512 && (r = uread(fd, buf + got, RUN * 512 - got)) > 0) got = got + r;
        if (got <= 0) break;
        n = (got + 511) / 512;
        i = got; while (i < n * 512) { buf[i] = 0; ++i; }
        if (blkio(d, lba, n, buf, 1) < 0) { uclose(fd); return fail("the EFI system partition could not be written"); }
        lba = lba + n;
        if (got < RUN * 512) break;
    }
    uclose(fd);
    return 0;
}
static char cfg2[CFGMAX + 4096];
// grub.cfg's text (N bytes at CFG) as UEFI's GRUB boots it: multiboot2 and
// module2 for multiboot and module (the boot disc's grub-efi.cfg is made so
// too: Makefile, c4pc.iso), into TO (MAX): its length, or -1
static int efi_menu(char *from, int n, char *to, int max) {
    int i, k, s;
    i = 0; k = 0;
    while (i < n) {
        s = i;
        while (i < n && (from[i] == ' ' || from[i] == 9)) ++i;
        while (s < i) { if (k >= max) return 0 - 1; to[k] = from[s]; ++k; ++s; }
        if (!ustrncmp(from + i, "multiboot ", 10) || !ustrncmp(from + i, "module ", 7)) {
            while (from[i] != ' ') { if (k >= max) return 0 - 1; to[k] = from[i]; ++k; ++i; }
            if (k >= max) return 0 - 1;
            to[k] = '2'; ++k;
        }
        while (i < n && from[i] != 10) { if (k >= max) return 0 - 1; to[k] = from[i]; ++k; ++i; }
        if (i < n) { if (k >= max) return 0 - 1; to[k] = 10; ++k; ++i; }
    }
    return k;
}
static int ask_yes(char *what) {
    char *p;
    int n;
    uprintf("  Type yes to %s, anything else to stop: ", what);
    n = uread(0, line, PATHW - 1);
    if (n < 0) n = 0;
    line[n] = 0;
    p = line;
    while (*p == ' ') ++p;
    return p[0] == 'y' && p[1] == 'e' && p[2] == 's' && (p[3] == 10 || p[3] == 13 || p[3] == ' ' || !p[3]);
}

// c4si -u: the disk's partition 1 checked (ext2, an installed C4IX's
// /bin and /etc), the room counted, asked, then GRUB's images written
// with the disk's table kept, and the system put over what is there
static int up_main(char *disk, int d, int yes, int guest, int hvdef) {
    char dev1[8], *p, comps[1024], hadv[512];
    int k, n, i, coresz, p1start, need, freekb;      // statfs writes 7 words
    long fs[8];
    int has3, had3;
    ustrcpy(dev1, disk); ustrcpy(dev1 + 3, "p1");
    if (blkio(d, 0, 1, mbr, 0) < 0) return fail("the disk's first sector cannot be read");
    p = mbr + 446;
    p1start = get32(p + 8);
    if ((mbr[510] & 255) != 0x55 || (mbr[511] & 255) != 0xAA || (p[4] & 255) != 0x83 || p1start < 2)
        return fail("the disk has no ext2 partition 1 that c4si made: an install (not an upgrade) erases it and installs");
    // partition 3, the other word's system where install.conf says so (two)
    has3 = (mbr[478 + 4] & 255) == 0x83 && get32(mbr + 478 + 8) > p1start;
    if (has3) p3start = get32(mbr + 478 + 8);
    had3 = 0;
    umkdir("/mnt");
    umkdir("/mnt/install");
    if (ksys(SYS_MOUNT, 8 + d * 4, (long)"/mnt/install", 0) < 0) return fail("partition 1 could not be mounted (not ext2? dmesg says why): the disk is as it was");
    if (!is_dir("/mnt/install/bin") || !is_dir("/mnt/install/etc")) {
        ksys(SYS_UMOUNT, (long)"/mnt/install", 0, 0);
        return fail("partition 1 has no installed C4IX on it (no /bin, /etc): nothing to upgrade");
    }
    // the disk's default, and its system's word (the 64-bit menu boots c4pcw64.elf)
    if (!guest && (n = uslurp("/mnt/install/boot/grub/grub.cfg", buf, BUFSZ - 1)) > 0) {
        buf[n] = 0;
        if (!ustrncmp(buf, "set default=\"", 13)) {
            i = 13; k = 0;
            while (buf[i] && buf[i] != '"' && buf[i] != 10 && k < 127) { kept_default[k] = buf[i]; ++k; ++i; }
            kept_default[k] = 0;
            // the hypervisor's, by the version of that title (hv: yes in
            // versions.txt: any PC's, the x86-64 host's, the 64-bit
            // system's, NAT or bridged), not by how the title starts --
            // "C4IX 64-bit: C4PC hypervisor..." was missed so
            k = 0; while (k < nver && ustrcmp(v_title[k], kept_default)) ++k;
            if (k < nver && is_yes(v_hv[k])) hvdef = 1;
            else if (!ustrncmp(kept_default, "C4PC hypervisor", 15)) hvdef = 1;    // a title from before versions.txt
        }
        k = menu_is64(buf);
        if (k != (word == 64)) {
            ksys(SYS_UMOUNT, (long)"/mnt/install", 0, 0);
            ustrcpy(line, "the disk has the other system (its word): upgrade it from the CD's entry of that word; the disk is as it was");
            return fail(line);
        }
    }
    // what it had: its install.conf's components (every one, from before the
    // installer), and those chosen now too; its versions, where not chosen
    comps[0] = 0; hadv[0] = 0;
    if ((n = uslurp("/mnt/install/etc/install.conf", text, 16383)) > 0) {
        text[n] = 0;
        p = text;
        while (*p) {
            if (!ustrncmp(p, "components=", 11)) val(p + 11, comps, 1024);
            if (!ustrncmp(p, "versions=", 9)) val(p + 9, hadv, 512);
            if (!ustrncmp(p, "other=", 6)) had3 = uatoi(p + 6) == ow;
            while (*p && *p != 10) ++p;
            if (*p) ++p;
        }
    }
    if (!comps[0]) ustrcpy(comps, "all");
    // two systems: both upgraded, the other's on partition 3 as it was
    if (had3 && has3 && !guest) two = 1;
    else if (two) {
        ksys(SYS_UMOUNT, (long)"/mnt/install", 0, 0);
        return fail("versions= names the other system's, and the disk has it not beside this one (partition 3): an install puts it there; the disk is as it was");
    }
    if (answered && a_comps[0] && ustrcmp(comps, "all") && ustrlen(comps) + ustrlen(a_comps) + 2 < 1024) { ustrcat(comps, " "); ustrcat(comps, a_comps); }
    if (choose(comps)) { ksys(SYS_UMOUNT, (long)"/mnt/install", 0, 0); return 1; }
    if (two && (!bypkg || two_size())) {
        ksys(SYS_UMOUNT, (long)"/mnt/install", 0, 0);
        return bypkg ? 1 : fail("the other system is upgraded from the packages, and these have not every component: the disk is as it was");
    }
    // less what the answers take off, unless something left needs it
    if (a_remove[0] && !bypkg) warn("components are taken off a disk only with the CD's packages: none were");
    if (a_remove[0] && bypkg) {
        comps[0] = 0;
        k = 0;
        while (k < ncomp) {
            if (c_sel[k] && !is_yes(c_required[k]) && has_word(a_remove, c_name[k], ustrlen(c_name[k]))) c_rm[k] = 1;
            else if (c_sel[k]) { if (comps[0]) ustrcat(comps, " "); ustrcat(comps, c_name[k]); }
            ++k;
        }
        choose(comps);
        k = 0; while (k < ncomp) { if (c_sel[k]) c_rm[k] = 0; ++k; }
    }
    // the menu: versions= (main, already), else -m or menu= made anew, else
    // the entries the disk's menu had (install.conf), else every one (a disk
    // from before the installer, whose menu had them all)
    if (!answered || !a_vers[0]) {
        if (a_menu >= 0) { if (menu_versions(a_menu == 1, hvdef)) { ksys(SYS_UMOUNT, (long)"/mnt/install", 0, 0); return 1; } }
        else if (!hadv[0] || !had_versions(hadv)) legacy_versions(hvdef);
    }
    size_chosen();
    need = (bypkg ? pkg_need() : size_need("/", "/mnt/install", 1)) + 8192;
    freekb = 0 - 1;
    if (ksys(SYS_STATFS, (long)"/mnt/install", (long)fs, 0) >= 0 && fs[0] > 0)
        freekb = fs[0] >= 1024 ? fs[2] * (fs[0] / 1024) : fs[2] / (1024 / fs[0]);
    if (freekb >= 0 && need + 4096 > freekb) {
        ksys(SYS_UMOUNT, (long)"/mnt/install", 0, 0);
        return fail("partition 1 has not room for the upgrade (it needs more than it has free): the disk is as it was");
    }
    if (dry) { ksys(SYS_UMOUNT, (long)"/mnt/install", 0, 0); uprintf("@plan upgrade %s need %d free %d\n", disk, need, freekb); return 0; }
    if (!progress) {
        uprintf("\n");
        uprintf("  c4si -u: C4IX (%d-bit) on %s brought up to this system.\n", word, dev1);
        uprintf("\n");
        uprintf("  Nothing is erased. Its system files (%d MB) are replaced by this\n", kb_all / 1024);
        uprintf("  system's; your files are kept as they are (/home, /root, /etc/rc, the\n");
        uprintf("  passwords), and so is everything the system does not ship: the games'\n");
        uprintf("  settings and saved games, the desktop's settings, your machines in /vm.\n");
        uprintf("  %s, its partitions and swap are as they were.\n", disk);
        if (!guest) uprintf("  GRUB and /boot (c4pc, the kernel, the menu) are the new ones.\n");
        if (hvdef) uprintf("  It boots the C4PC hypervisor first, and Machines' systems are updated.\n");
        uprintf("\n");
    }
    if (!yes && !ask_yes("upgrade the disk")) { ksys(SYS_UMOUNT, (long)"/mnt/install", 0, 0); uprintf("c4si: stopped; %s is as it was\n", disk); return 1; }
    ksys(SYS_UMOUNT, (long)"/mnt/install", 0, 0);
    // GRUB: core.img into the sectors before partition 1, boot.img's code
    // into sector 0 with the disk's signature and table as they are
    if (!guest) {
        step("prepare", "GRUB into the disk's first sectors (its partitions as they are)");
        if ((coresz = read_all("grub/c4pc-core.img", core, CORE_MAX)) <= 512) return fail("GRUB's core.img is not on the boot disc");
        n = (coresz + 511) / 512;
        if (1 + n > p1start) return fail("GRUB's core.img does not fit before partition 1: the disk is as it was");
        if (read_all("grub/c4pc-boot.img", buf, 512) != 512) return fail("GRUB's boot.img is not 512 bytes");
        i = 0;
        while (i < 440) { mbr[i] = buf[i]; ++i; }
        if (put_grub(d, coresz, mbr)) return 1;
    }
    if (ksys(SYS_MOUNT, 8 + d * 4, (long)"/mnt/install", 0) < 0) return fail("partition 1 could not be mounted again (dmesg says why)");
    return put_system(disk, d, p1start, dev1, guest);
}

// a disk's /etc/install.conf, which probe read into text: a line each
// the people in passwd text P: lines whose uid is 1000 to 65533
static int count_people(char *p) {
    int n, k, id;
    char *q;
    n = 0;
    while (*p) {
        q = p; k = 0;
        while (*q && *q != 10 && k < 2) { if (*q == ':') ++k; ++q; }
        if (k == 2 && *q >= '0' && *q <= '9') { id = uatoi(q); if (id >= 1000 && id < 65534) ++n; }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return n;
}
static void had_lines(char *nm) {
    char *p, *q;
    int c;
    p = text;
    while (*p) {
        q = p; while (*q && *q != 10) ++q;
        c = *q; *q = 0;
        if (*p && *p != '#') uprintf("@had %s %s\n", nm, p);
        *q = c;
        p = *q ? q + 1 : q;
    }
}
// --probe: the disks, the system, the components and versions (above)
static int probe() {
    char nm[8], model[64], sys[16], fl[64], t[16];
    int k, n, ro, sectors, parts, t1, d, st, size, hadn, people;
    n = ndisks();
    uprintf("@word %d\n@lm %d\n@hv %d\n@bridged %d\n@guest %d\n@cd %d\n", word, (__c4_info() & C4I_LM) != 0,
        (__c4_info() & C4I_HV) != 0, ctl_bridged(), (__c4_info() & C4I_HVG) != 0, boot_disc());
    d = 0;
    while (d < n) {
        nm[0] = 'h'; nm[1] = 'd'; nm[2] = '0' + d; nm[3] = 0;
        if ((sectors = disk_size(nm, &ro)) >= 0) {
            disk_model(nm, model);
            parts = disk_parts(nm, &t1);
            ustrcpy(fl, ro ? "ro" : "rw");
            if (disk_busy(nm)) ustrcat(fl, ",busy");
            ustrcat(fl, ",parts="); ustrcat(fl, uitoa(parts, t));
            ustrcpy(sys, parts ? "other" : "none");
            hadn = 0;
            people = 0 - 1;
            if (t1 == 0x83 && !disk_busy(nm)) {
                umkdir("/mnt"); umkdir("/mnt/probe");
                if (ksys(SYS_MOUNT, 8 + d * 4, (long)"/mnt/probe", 1) >= 0) {
                    if (is_dir("/mnt/probe/bin") && is_dir("/mnt/probe/etc") && is_file("/mnt/probe/boot/grub/grub.cfg", &size)) {
                        ustrcpy(sys, "c4ix32");
                        if ((k = uslurp("/mnt/probe/boot/grub/grub.cfg", buf, BUFSZ - 1)) > 0) {
                            buf[k] = 0;
                            if (menu_is64(buf)) ustrcpy(sys, "c4ix64");
                        }
                        if ((k = uslurp("/mnt/probe/etc/install.conf", text, 16383)) > 0) { text[k] = 0; hadn = k; }
                        // its people (decision 11: an upgrade offers the account to a disk with none)
                        if ((k = uslurp("/mnt/probe/etc/passwd", buf, BUFSZ - 1)) > 0) { buf[k] = 0; people = count_people(buf); }
                    }
                    ksys(SYS_UMOUNT, (long)"/mnt/probe", 0, 0);
                }
            }
            uprintf("@disk %s %d %s %s %s\n", nm, sectors, fl, sys, model);
            if (hadn) had_lines(nm);
            if (people >= 0) uprintf("@people %s %d\n", nm, people);
        }
        ++d;
    }
    // persist's store: no block device until it is given up, then the next
    if ((k = store_mb()) > 0) { nm[0] = 'h'; nm[1] = 'd'; nm[2] = '0' + n; nm[3] = 0; uprintf("@disk %s %d rw,store,parts=0 none persist's store (drive 1)\n", nm, k * 2048); }
    // the components' sizes, and the versions this PC can start. Without
    // the packages to say them: once the boot has unpacked the system's
    // files (the CD's Install entry starts setup at once), an @step line
    // saying it waits
    if (!(__c4_info() & C4I_HVG) && boot_disc()) use_packages();
    uprintf("@pkgs %d\n", bypkg);
    if (!bypkg) {
        k = progress; progress = 1; wait_unpack(); step("size", "adding up what each part takes"); progress = k;
        k = 0; while (k < ncomp) { c_sel[k] = 1; ++k; }
        size_tree("/", 1);
    }
    k = 0; while (k < ncomp) { if (!is_yes(c_hidden[k])) uprintf("@comp %s %d %d\n", c_name[k], c_kb[k], c_files[k]); ++k; }
    k = 0;
    while (k < nver) {
        if (uatoi(v_word[k]) == word) uprintf("@version %s %d\n", v_id[k], !is_yes(v_longmode[k]) || (__c4_info() & C4I_LM) != 0);
        ++k;
    }
    // two systems: the other word's versions, where it can go beside this
    // one (@other WORD KB: what its base takes) -- a PC's disk, the CD's
    // packages having its base, and long mode for the 64-bit system
    if (bypkg && !(__c4_info() & C4I_HVG) && (ow == 32 || (__c4_info() & C4I_LM))) {
        other_word(1);
        n = cbase >= 0 && c_package[cbase][0] && (k = pkg_of(c_package[cbase])) >= 0 ? i_kb[k] : 0 - 1;
        other_word(0);
        if (n >= 0) {
            uprintf("@other %d %d\n", ow, n);
            k = 0;
            while (k < nver) {
                if (uatoi(v_word[k]) == ow) uprintf("@version %s %d\n", v_id[k], !is_yes(v_longmode[k]) || (__c4_info() & C4I_LM) != 0);
                ++k;
            }
        }
    }
    return 0;
}

// --probe-source net|both: the network check (above, "Sources"), then the
// components' sizes from that source. 0, or 1 where it cannot be used
static int probe_source() {
    char a[16], g[16];
    int k, n, up;
    up = net_up();
    uprintf("@net card %d\n", net_card);
    ipstr(a, net_ip); ipstr(g, net_gw);
    uprintf("@net addr %s %s\n", a, g);
    if (!up) { uprintf("@net error %s\n", net_why); return 1; }
    if (a_src == SRC_BOTH && !boot_disc()) { uprintf("@net error c4pc's boot disc (the CD) is not in a drive: both needs its packages\n"); return 1; }
    if (use_packages() || !bypkg) { uprintf("@net error %s\n", net_why[0] ? net_why : "the packages do not have every component"); return 1; }
    n = 0; k = 0; while (k < ni) { if (i_net[k] && i_name[k][0]) ++n; ++k; }
    uprintf("@net index %d %s\n", net_all, a_repo);
    if (a_src == SRC_BOTH) uprintf("@net newer %d\n", n);
    uprintf("@net ok\n@pkgs 1\n");
    k = 0; while (k < ncomp) { if (!is_yes(c_hidden[k])) uprintf("@comp %s %d %d\n", c_name[k], c_kb[k], c_files[k]); ++k; }
    return 0;
}

int main(int argc, char **argv) {
    char *disk, *p, *ans, dev1[8], model[64];
    int k, yes, d, sectors, ro, p1, n, coresz, i, store, swmb, guest, hvdef, probing, sw, probe_src;
    if (!uroot("c4si", "install C4IX on a disk")) return 1;
    if (__c4_info() & C4I_MMU) uioperm(UIOPERM_DEV);
    word = sizeof(long) * 8;
    ow = 96 - word; iword = word;
    yes = 0; disk = "hd0"; swmb = 0 - 1; ans = 0; probing = 0; probe_src = 0;
    // the hypervisor's: a guest of it, or its control machine (VM 0)
    guest = (__c4_info() & C4I_HVG) != 0;
    hvdef = (__c4_info() & C4I_HV) != 0;
    k = 1;
    while (k < argc) {
        if (!ustrcmp(argv[k], "-y")) yes = 1;
        else if (!ustrcmp(argv[k], "-h")) hvdef = 1;
        else if (!ustrcmp(argv[k], "-u")) upgrade = 1;
        else if (!ustrcmp(argv[k], "-s") && k + 1 < argc) { ++k; swmb = uatoi(argv[k]); }
        else if (!ustrcmp(argv[k], "-n") && k + 1 < argc && (!ustrcmp(argv[k + 1], "nat") || !ustrcmp(argv[k + 1], "bridged"))) { ++k; a_net = !ustrcmp(argv[k], "bridged"); }
        else if (!ustrcmp(argv[k], "-m") && k + 1 < argc && (!ustrcmp(argv[k + 1], "short") || !ustrcmp(argv[k + 1], "all"))) { ++k; a_menu = !ustrcmp(argv[k], "all"); }
        else if (!ustrcmp(argv[k], "-a") && k + 1 < argc) { ++k; ans = argv[k]; }
        else if (!ustrcmp(argv[k], "--progress")) progress = 1;
        else if (!ustrcmp(argv[k], "--dry-run")) dry = 1;
        else if (!ustrcmp(argv[k], "--probe")) probing = 1;
        else if (!ustrcmp(argv[k], "--probe-source") && k + 1 < argc && (!ustrcmp(argv[k + 1], "net") || !ustrcmp(argv[k + 1], "both"))) { ++k; probe_src = 1; a_src = !ustrcmp(argv[k], "net") ? SRC_NET : SRC_BOTH; }
        else if (!ustrcmp(argv[k], "--repo") && k + 1 < argc) { ++k; cpy_to(a_repo, argv[k], PATHW); }
        else if (!ustrcmp(argv[k], "--ca") && k + 1 < argc) { ++k; cpy_to(a_ca, argv[k], PATHW); }
        else if (!ustrcmp(argv[k], "--copy")) a_copy = 1;
        else if (!ustrcmp(argv[k], "--all-words")) a_words = 1;
        else if (argv[k][0] == 'h' && argv[k][1] == 'd' && argv[k][2] >= '0' && argv[k][2] <= '7' && !argv[k][3]) disk = argv[k];
        else {
            ufprintf(STDERR, "usage: c4si [-y] [-h] [-n nat|bridged] [-m short|all] [-s 0|256|512] [hdN]   (hd0 by default: cat /proc/diskinfo; -h the hypervisor first;\n"
                             "              -n its network: NAT (behind its router) or bridged (the control on your LAN);\n"
                             "              -m the boot menu: short, the default and recovery entries, or all; -s the swap partition's MB;\n"
                             "              --all-words: the hypervisor's systems of every word it runs onto the disk, for no CD later)\n"
                             "       c4si -u [-y] [-h] [-m short|all] [hdN]   (upgrade an installed C4IX: your files kept, nothing erased)\n"
                             "       c4si -a ANSWERS [--progress] [--dry-run]   (as the installers do: src/c4ix/user/c4si.c says how)\n"
                             "       c4si --probe\n"
                             "       c4si --probe-source net|both [--repo URL] [--ca FILE]   (the network check before the internet repository)\n"
                             "  c4si is the C4 System Installer; setup is its text front end. install is Busybox's, as on Linux.\n");
            return 1;
        }
        ++k;
    }
    ustrcpy(src, "/mnt/c4pc");
    if (!a_repo[0]) ustrcpy(a_repo, PUBREPO + 5);
    if (!load_lists()) return fail("/usr/share/install has not this system's lists (components.txt, versions.txt)");
    if (probing) return probe();
    if (probe_src) return probe_source();
    // the answers: the disk, what and how
    if (ans) {
        answered = 1; yes = 1;
        if (read_answers(ans)) return 1;
        disk = a_disk;
        if (disk[0] != 'h' || disk[1] != 'd' || disk[2] < '0' || disk[2] > '7' || disk[3]) return fail("disk= is hd0 to hd7");
        upgrade = a_mode == M_UPGRADE;
        if (a_swap >= 0) swmb = a_swap;
        if (!upgrade) {
            if (choose(a_comps[0] ? a_comps : "all")) return 1;
            if (a_vers[0]) { if (choose_versions(a_vers, a_default)) return 1; } else if (menu_versions(a_menu == 1, hvdef)) return 1;
        } else if (a_vers[0] && choose_versions(a_vers, a_default)) return 1;
    } else if (!upgrade) {
        choose("all");
        menu_versions(a_menu == 1, hvdef);
        a_eject = 0;
    }
    d = disk[2] - '0';
    target = d;
    // the disk persist keeps its store on is not a block device until it
    // is given up (DISK_EJECT on drive 1): c4si takes it so, once asked;
    // it becomes the next disk
    store = 0;
    if ((sectors = disk_size(disk, &ro)) < 0 && (store = store_mb()) > 0 && d == ndisks()) {
        sectors = store * 2048;
        ro = 0;
    } else store = 0;
    if (sectors < 0) return fail("there is no such disk (cat /proc/diskinfo lists them; a SATA or SCSI disk is not seen: put the VM's disk on an IDE controller)");
    if (ro) return fail("the disk is read-only");
    if (upgrade && store) return fail("that is persist's store, not an installed C4IX: an upgrade is of a disk c4si made");
    if (disk_busy(disk)) return fail("the disk, or a partition of it, is mounted (/ on it, or mount): it cannot be installed onto");
    // the disk the answers were made for, and no other in its place
    if (answered && !store) {
        if (a_sectors >= 0 && a_sectors != sectors) return fail("the disk is not the one chosen (its size differs): nothing was written");
        disk_model(disk, model);
        if (a_model[0] && ustrcmp(a_model, model)) return fail("the disk is not the one chosen (its model differs): nothing was written");
    }
    if (guest) { hvdef = 0; swmb = 0; }       // the hypervisor boots it: no GRUB, no CD; no swap of the PC's
    else if (!boot_disc()) return fail("c4pc's boot disc (the CD it booted from) is not in a drive: boot from it to install");
    // a guest has no CD: the repository alone, where it is asked for
    if (guest && a_src == SRC_BOTH && !boot_disc()) a_src = SRC_NET;
    if (!guest || a_src == SRC_NET) {
        if (use_packages()) {
            ustrcpy(line, "the repository cannot be used: ");
            n = ustrlen(line); cpy_to(line + n, net_why, PATHW - n);
            return fail(line);
        }
        if (a_src != SRC_CD && !bypkg) return fail("the repository cannot be used: its packages do not have every component");
    }
    // two systems: the other's from the packages too, beside this one on
    // a PC's own disk
    if (two) {
        if (guest) return fail("two systems are for a PC's disk: a guest of the hypervisor boots one, from its hd0");
        if (ow == 64 && !(__c4_info() & C4I_LM)) return fail("the 64-bit system needs a CPU with long mode (x86-64), and this one has none");
        if (!bypkg) return fail("the other system comes from the packages, and these have not every component");
        if (two_size()) return 1;
    }
    if (!bypkg) {
        wait_unpack();
        k = 0; while (k < ncomp) { c_kb[k] = 0; c_files[k] = 0; ++k; }
        size_tree("/", 1);
    }
    size_chosen();
    if (upgrade) return up_main(disk, d, yes, guest, hvdef);
    // a swap partition after the system's (c4pc keeps the pages C4IX's
    // MMU puts out there: docs/c4ix-install.md): 512 MB on a disk of 2 GB
    // or more, else 256, -s's otherwise -- smaller, or none, where the
    // system would not fit beside it
    if (swmb < 0) swmb = sectors / 2048 >= 2048 ? 512 : 256;
    if (swmb != 0 && swmb != 256 && swmb != 512) return fail("the swap partition is 0, 256 or 512 MB");
    sw = swmb;
    swmb = swap_fit(sectors, swmb);
    if (answered && a_swap > 0 && swmb != sw) return fail("that swap partition leaves too little room for the system: nothing was written");
    p1 = (parts_end(sectors, guest) - START - swmb * 2048) / 2048 * 2048;
    p3len = 0;
    if (two) {
        p3len = split(p1);
        p1 = p1 - p3len;
    }
    if (p1 / 2 < need_kb(kb_all) || (two && p3len / 2 < need_kb(kb_two))) {
        ustrcpy(line, "the disk is too small for what was chosen (and room for an ext2's own blocks and yours): nothing was written");
        return fail(line);
    }
    p3start = START + p1 + swmb * 2048;
    if (dry) {
        uprintf("@plan install %s sectors %d kb %d files %d swap %d p1 %d", disk, sectors, kb_all, files_all, swmb, p1 / 2048);
        if (two) uprintf(" p3 %d kb3 %d word3 %d", p3len / 2048, kb_two, ow);
        uprintf("\n");
        return 0;
    }
    if (!progress) {
        uprintf("\n");
        uprintf("  c4si: C4IX (%d-bit) onto %s, a disk of %d MB.\n", word, disk, sectors / 2048);
        uprintf("\n");
        uprintf("  WARNING: EVERYTHING ON %s WILL BE ERASED: its partitions, its files,\n", disk);
        uprintf("  whatever system was on it. This cannot be undone.\n");
        if (store) {
            uprintf("\n");
            uprintf("  It is persist's store now (drive 1), where this session's saved files\n");
            uprintf("  are kept. They are in the system being installed, so they go onto the\n");
            uprintf("  disk with it; the store itself is erased.\n");
        }
        uprintf("\n");
        if (guest) uprintf("  It becomes one ext2 partition, %d MB, holding\n", p1 / 2048);
        else uprintf("  It becomes GRUB to boot from and one ext2 partition, %d MB, holding\n", p1 / 2048);
        uprintf("  the system (%d MB) and your files", kb_all / 1024);
        if (swmb) uprintf(",\n  and a swap partition of %d MB.\n", swmb); else uprintf(", and no swap.\n");
        if (two) uprintf("  Partition 3, %d MB, holds the %d-bit system (%d MB) beside it: the\n  menu has the entries of both.\n", p3len / 2048, ow, kb_two / 1024);
        uprintf("\n");
        if (hvdef) {
            uprintf("  It boots the C4PC hypervisor first (its control C4IX, this one), and the\n");
            uprintf("  systems Machines makes machines of are copied onto it, from the CD.\n");
            uprintf("\n");
        }
    }
    if (!yes && !guest) {
        uprintf("  Swap partition, MB (where pages go when memory is short): Enter for %d,\n", swmb);
        uprintf("  or 512, 256 or 0: ");
        n = uread(0, line, PATHW - 1);
        if (n < 0) n = 0;
        line[n] = 0;
        p = line;
        while (*p == ' ') ++p;
        if (*p >= '0' && *p <= '9') {
            k = uatoi(p);
            if (k != 0 && k != 256 && k != 512) { uprintf("c4si: stopped: 0, 256 or 512; %s is as it was\n", disk); return 1; }
            if (swap_fit(sectors, k) != k) { uprintf("c4si: %d MB of swap leaves too little room for the system; %s is as it was\n", k, disk); return 1; }
            swmb = k;
            p1 = (parts_end(sectors, guest) - START - swmb * 2048) / 2048 * 2048;
            if (two) { p3len = split(p1); p1 = p1 - p3len; p3start = START + p1 + swmb * 2048; }
            uprintf("  ext2 %d MB, swap %d MB.\n", p1 / 2048, swmb);
        }
        uprintf("\n");
    }
    if (!yes) {
        ustrcpy(model, "erase "); ustrcat(model, disk); ustrcat(model, " and install");
        if (!ask_yes(model)) { uprintf("c4si: stopped; %s is as it was\n", disk); return 1; }
    }
    // the store's disk given up: a block device now (c4pc's store.c)
    if (store) {
        *(long *)DISK_EJECT = 1;
        if ((k = disk_size(disk, &ro)) < 0) return fail("the store's disk was not given up as a disk (dmesg, and c4pc's log, say why)");
        sectors = k;
        p1 = (parts_end(sectors, guest) - START - swmb * 2048) / 2048 * 2048;
        if (two) { p3len = split(p1); p1 = p1 - p3len; p3start = START + p1 + swmb * 2048; }
        if (!progress) uprintf("c4si: the store's disk is %s now, %d MB\n", disk, sectors / 2048);
    }
    // GRUB: core.img into the sectors before the first partition, then
    // boot.img and the partition table in sector 0
    step("prepare", "the partition table and GRUB");
    if (guest) {
        // no GRUB: a table with no boot code, nothing before the partition
        i = 0; while (i < 512) { buf[i] = 0; ++i; }
        coresz = 0;
    } else {
        if ((coresz = read_all("grub/c4pc-core.img", core, CORE_MAX)) <= 512) return fail("GRUB's core.img is not on the boot disc");
        if (coresz == CORE_MAX) return fail("GRUB's core.img is too big to fit before sector 2048");
        if (read_all("grub/c4pc-boot.img", buf, 512) != 512) return fail("GRUB's boot.img is not 512 bytes");
    }
    // the MBR: boot.img's code (440 bytes), a disk signature, the table:
    // partition 1, active, ext2 (0x83), from 2048 to the end
    i = 440;
    while (i < 510) { buf[i] = 0; ++i; }
    put32(buf + 440, ucycles() | 1);
    p = buf + 446;
    p[0] = 0x80; p[1] = 0xFE; p[2] = 0xFF; p[3] = 0xFF; p[4] = 0x83; p[5] = 0xFE; p[6] = 0xFF; p[7] = 0xFF;
    put32(p + 8, START); put32(p + 12, p1);
    // partition 2, swap (0x82), after it, where there is one
    if (swmb) {
        p = buf + 462;
        p[0] = 0; p[1] = 0xFE; p[2] = 0xFF; p[3] = 0xFF; p[4] = 0x82; p[5] = 0xFE; p[6] = 0xFF; p[7] = 0xFF;
        put32(p + 8, START + p1); put32(p + 12, swmb * 2048);
    }
    // partition 3, ext2, the other word's system, after the swap
    if (two) {
        p = buf + 478;
        p[0] = 0; p[1] = 0xFE; p[2] = 0xFF; p[3] = 0xFF; p[4] = 0x83; p[5] = 0xFE; p[6] = 0xFF; p[7] = 0xFF;
        put32(p + 8, p3start); put32(p + 12, p3len);
    }
    // partition 4, the EFI system partition, at the disk's end
    if (esp_at) {
        p = buf + 494;
        p[0] = 0; p[1] = 0xFE; p[2] = 0xFF; p[3] = 0xFF; p[4] = 0xEF; p[5] = 0xFE; p[6] = 0xFF; p[7] = 0xFF;
        put32(p + 8, esp_at); put32(p + 12, sectors - esp_at);
    }
    buf[510] = 0x55; buf[511] = 0xAA;
    if (put_grub(d, coresz, buf)) return 1;
    if (esp_at && put_esp(d)) return 1;
    ustrcpy(dev1, disk); ustrcpy(dev1 + 3, "p1");
    step("mkfs", "an ext2 filesystem on partition 1");
    if (ksys(SYS_MKFS, 8 + d * 4, 0, (long)"C4IX") < 0) return fail("partition 1 could not be made ext2 (dmesg says why)");
    if (two && ksys(SYS_MKFS, 8 + d * 4 + 2, 0, (long)(ow == 64 ? "C4IX64" : "C4IX32")) < 0) return fail("partition 3 could not be made ext2 (dmesg says why)");
    umkdir("/mnt");
    umkdir("/mnt/install");
    if (ksys(SYS_MOUNT, 8 + d * 4, (long)"/mnt/install", 0) < 0) return fail("partition 1 could not be mounted at /mnt/install (dmesg says why)");
    return put_system(disk, d, START, dev1, guest);
}
