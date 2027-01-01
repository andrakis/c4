// C4IX userland: vm -- the hypervisor's machines (c4pc --hv: docs/c4pc-hypervisor.md).
//
//   vm                                 the machines: id, state, name, MB
//   vm new NAME KERNEL BOOT.tar MB [ARGS...]
//                                      a machine: its kernel and boot disk read
//                                      from these files (copied: they may go),
//                                      MB of memory, its kernel's arguments
//                                      (--desktop --no-top if none)
//   vm disk ID IMAGE                   its hd0: IMAGE, a file on a disk here
//                                      (vm mkdisk), read and written where it lies
//   vm cdrom ID ISO                    its CD drive: ISO, a file on a disk here
//   vm start ID | stop ID [-f] | info ID
//   vm place ID K                      a running machine onto the PC's processor K
//                                      (0, or one of the machines' pool), from its
//                                      next slice; one of several CPUs stays put
//   vm place auto | off                the attached machine on a processor of its
//                                      own and the others spread (the default),
//                                      or every machine left where it is
//   vm pause ID | resume ID            a running machine stopped where it is
//                                      (its memory and screen kept, its clock
//                                      stopped), and on again; resume also starts
//                                      its sparse disk's helper if none is alive
//   vm delete NAME [-y]                the machine gone: out of the hypervisor,
//                                      and /vm/NAME (vm.cfg, its disk images)
//                                      removed, once yes is typed (-y: not
//                                      asked). Not while it runs or is paused
//   vm rename OLD NEW                  the machine called NEW: /vm/OLD is
//                                      /vm/NEW (its vm.cfg's paths with it),
//                                      and the hypervisor, the switch and its
//                                      lease know it so -- running or not (its
//                                      disk's blocks stay where they are). A
//                                      C4IX in it shows the new name at once,
//                                      unless it has a name of its own
//                                      (/etc/hostname, hostname)
//   vm attach ID                       the screen, keyboard and mouse ID's;
//                                      Ctrl+Alt+Home, or `detach` in it, back
//   vm detach                          the same as `detach`
//   vm view NAME                       Machines shows NAME's screen, its view
//                                      holding the keys (Ctrl+Alt+Home lets go)
//   vm keys ID TEXT...                 TEXT and Enter typed as keys at ID's
//                                      screen (its desktop's window with the
//                                      focus, or its text screen), as
//                                      Machines' view types them
//   vm send ID TEXT...                 TEXT and a newline typed at ID's console
//   vm forward                         the PC's own network card and its router:
//                                      address, flows, drops, the forwards
//   vm forward tcp|udp PORT ID:PORT2   the PC's outside address's PORT to
//                                      machine ID's PORT2 (0 the control
//                                      machine); PORT not one of 40000-59999
//   vm forward tcp|udp PORT NAME:PORT2 --keep
//                                      the same, and kept in NAME's vm.cfg
//                                      ("forward tcp PORT PORT2"): vm up puts
//                                      it back at each start, to the address
//                                      NAME has then (made now if it runs)
//   vm forward -d tcp|udp PORT         that forward taken away (and a vm.cfg's
//                                      kept one with it)
//   vm net [ID NETWORK]                each machine's network; ID onto NETWORK:
//                                      nat (the default), none (unplugged), lan
//                                      [A.B.C.D/N[,GW[,DNS]]] (bridged onto the
//                                      PC's LAN; bridge is the same) or one of
//                                      vm network's -- at once if it runs, and
//                                      in its vm.cfg (net ...) for vm up
//   vm network                         the networks: subnet, gateway, way out,
//                                      machines (docs/c4pc-network.md "Networks")
//   vm network add NAME A.B.C.D/N [outside|hostonly]
//                                      a NAT network of its own: the router at
//                                      its last address; hostonly: no way out
//   vm network set NAME [A.B.C.D/N] [outside|hostonly]
//   vm network del NAME                (no machine on it; nat and lan stay)
//                                      kept in /vm/networks.cfg
//   vm mkdisk FILE MB [--sparse]       a disk image of MB, all of its blocks
//                                      written; --sparse: none written, VM 0's
//                                      disk giving it what its machine writes,
//                                      where the hypervisor holds a sparse
//                                      disk's writes (else made whole, said).
//                                      Not over a file that is there already
//   vm create NAME MB [DISK_MB] [SYSTEM|ISO] [cpus=N] [swap=MB] [net=NET] [bits=32|64] [autostart] [--full]
//                                      /vm/NAME: a disk image of DISK_MB (none
//                                      for 0), sparse unless --full; not said,
//                                      C4IX's is 2048 MB, sparse, where the
//                                      hypervisor holds a sparse disk's writes
//                                      (c4pc's; libjs's, 2047, its HOST
//                                      diskcap), else none (an older c4pc's,
//                                      C4KE, C4DOS); and
//                                      vm.cfg (net: nat, lan, none or one of
//                                      vm network's; nat by default). A NAME a
//                                      machine has, or another vm create is
//                                      making, is refused: /vm/NAME is made
//                                      first, and only if it is not there.
//                                      For SYSTEM (c4ix by default):
//                                        c4ix       C4IX's desktop
//                                        c4ix-text  C4IX at its text console
//                                        c4ke       C4KE, at its shell
//                                        c4dos      C4DOS, grin and the games
//                                        linux-openrisc1000  Linux on OpenRISC 1000
//                                                   (jor1k): libjs's hypervisor,
//                                                   or c4pc's (its or1k HOST
//                                                   line: the kernel and files
//                                                   on its CD); no disk, one CPU,
//                                                   on nat as the others
//                                                   (net=lan: onto the relay)
//                                      or C4IX's desktop with ISO as its CD.
//                                      bits: the machine's word, the
//                                      hypervisor's own if not said, one of
//                                      the words it runs (HOST's "words":
//                                      c4pc.elf and c4pc64.elf 32, c4pcw64.elf
//                                      64 and 32; another is refused). At 64:
//                                      each of 64-bit words (c4ix64, c4ke64
//                                      and c4dos64's .c4r and .tar), c4dos
//                                      with its BUILD floppy (grin and the
//                                      games are 32-bit: bits=32 for them);
//                                      not OpenRISC. vm.cfg's bits line says it
//   vm images [--all-words] [DIR]      the systems of this hypervisor's word
//                                      (--all-words: of every word it runs)
//                                      into /vm/images (DIR) from the C4PC
//                                      disc (vm create and vm up do, a word's
//                                      the first time one is wanted; c4si
//                                      does onto a disk)
//   vm games [--dos]                   machine games, a 32-bit C4IX desktop
//                                      with the games, made the first time (vm
//                                      create games 384 0 c4ix bits=32), started
//                                      if it is not running, and shown in
//                                      Machines' view (the desktop's Games
//                                      icon); --dos: machine games-dos, the
//                                      32-bit C4DOS (grin and the games in
//                                      \GAMES), the same way
//   vm up NAME                         make and start the machine /vm/NAME/vm.cfg
//                                      says; `vmd` (or vm autostart) every one
//                                      whose vm.cfg says "autostart yes", in
//                                      their "order N" (1 first; none: after
//                                      those that say), then by name
//   vm order NAME N|-                  its vm.cfg's order N (1-999), or none
//   vm helper NAME                     NAME's sparse-disk helper (vm sparse, which
//                                      makes the pieces its writes into holes
//                                      need) started again if it is not
//                                      running; vm info NAME says whether it is
//   vm tasks NAME|ID                   a guest's tasks, as its kernel last put
//                                      them for VM 0 (C_TASKS: docs/c4pc-vmtop.md):
//                                      id, parent, user id, state, CPU, KB, CPU
//                                      seconds, name, command line; how old they are
//   vm trace [0|1|2|3|clear]           the hypervisor's trace: what it did for
//                                      each vm command and each step of a
//                                      guest's start, halt and stop, a line
//                                      each with its time (ms) and processor
//                                      (its last 64 KB). With a level: 0 none,
//                                      1 kept (the default), 2 kept and
//                                      written to COM1 as it happens, 3 also
//                                      the commands polled (vm list, hvweb,
//                                      vmtop). c4pc's --hv-trace N at boot
//                                      (docs/c4pc-hypervisor.md "The trace")
//   vm log [NAME]                      c4pc's log: what it and the guests said;
//                                      with NAME, that machine's console alone,
//                                      as the hypervisor keeps it (its last
//                                      16 KB: what it printed, nothing typed)
//   vm ssh NAME on [-s] | off | key | add
//                                      NAME's SSH server (its sshd, typed at its
//                                      console, the answer read back from it):
//                                      on, this machine's public keys given to
//                                      it first (-s keys only); off; its host
//                                      key's fingerprint; the keys alone; with
//                                      no word, whether it is on (docs/c4ix-ssh.md)
//   vm pcdisk                          in the browser (libjs's hypervisor): hd0, the
//                                      PC's disk, mounted at /vm (made the first
//                                      time), then vmd
//
//   vm mkswap NAME MB                  /vm/NAME/swap.img of MB (1 to 2048; 2048
//                                      is 2 GB less 4 KB), its swap from its
//                                      next start (vm.cfg's swap line)
//
// vm.cfg, a line each: kernel FILE, boot FILE (the boot archive; - for none:
// a machine that boots from its disk, args --root hd0p1), mb N, mmu yes|no
// (yes when it does not say), disk FILE, cdrom FILE or pc (VM 0's own CD
// drive), args ... (none for the console), autostart yes|no, system NAME.
// A machine's ID may be its name.
//
// /vm/images is where the systems' kernels and boot archives are, copied
// once from the C4PC disc, so that a machine starts with no CD in the drive:
// c4ix32.c4r and c4ix.tar (the disc's /boot/disk.tar, which C4KE boots
// from too), c4ke32.c4r, c4dos32.c4r and c4dos.tar (its /boot/images'); on
// the 64-bit hypervisor c4ix64.c4r and c4ix64.tar (/boot/c4ix64.c4r and
// /boot/disk64.tar), c4ke64.c4r, c4ke64.tar, c4dos64.c4r and c4dos64.tar.
//
// Only the control machine (VM 0) may make, start, stop and attach; any may
// detach. A guest's disk or CD is its file's blocks as this disk keeps them
// (SYS_FMAP): leave the file alone, and do not move it, while the guest runs.
// So is its boot archive, which the hypervisor reads from the disk itself
// (C_BOOTMAP) when it lies on one. vm up on a machine made already and
// halted makes it again from its files (vm start starts it as it was made).
//
// Where the hypervisor is libjs's (the page's "C4PC hypervisor", cli.js --hv:
// HOST says "images host"), the systems are the host's own, its images and
// disks, not files in /vm/images: vm create writes kernel host:SYSTEM and boot
// host:SYSTEM, and vm up names them to the hypervisor (C_HOSTSYS), which
// starts the guest on them -- nothing is copied out of this machine.

#include "c4ix_user.h"
#include "hvcall.h"

enum { R_ID = 0x560, R_A0 = 0x564, R_A1 = 0x568, R_A2 = 0x56c, R_A3 = 0x570, R_CMD = 0x574, R_RES = 0x578, R_COUNT = 0x57c };
enum { C_NAME = 1, C_MB = 2, C_ARGS = 3, C_NEW = 4, C_START = 5, C_STOP = 6, C_ATTACH = 7, C_DETACH = 8,
       C_STATE = 9, C_INFO = 10, C_DELETE = 11, C_DISK = 12, C_ATTACHED = 13, C_CDROM = 14, C_SEND = 15,
       C_LOG = 17, C_PAUSE = 18, C_RESUME = 19, C_SWAP = 20, C_HOST = 21, C_PLACE = 22,
       C_FORWARD = 23, C_NETMODE = 24, C_BOOTMAP = 25, C_NETDEF = 26, C_NETDEL = 27, C_NETINFO = 28,
       C_HOSTSYS = 29, C_RENAME = 31, C_INPUT = 33, C_VIEWREQ = 35, C_BOOTDEV = 36, C_OR1KMAP = 37,
       C_SPARSE = 39, C_ALLOC_ASK = 40, C_ALLOC_DONE = 41, C_SPHELD = 42, C_SPRESET = 43, C_SPGEN = 44,
       C_TRIMON = 45, C_PUNCH_ASK = 46, C_PUNCH_DONE = 47, C_SETUP = 48,
       C_HOME = 49, C_HOMEGET = 50, C_HOMEGEN = 51, C_TASKS = 52, C_TRACE = 53 };   // (38: C_SCREEN, hvweb's; 45-47 plan-trim)
enum { NET_NONE = 255 };
enum { S_RUN = 2, S_PAUSE = 4 };
enum { DISK_COUNT = 0x188, N_SYS = 5, N_IMG = 11, LOGW = 32768 };
// Linux on OpenRISC 1000: jor1k's machine, not c4m's (libjs/or1k.js), which
// only libjs's hypervisor has: its kernel and files are the host's
enum { SYS_OR1K = 4 };
// its /home's disk when vm create says 0: every block is written (no sparse
// images yet), so less than the plan's 1024 MB
enum { OR1K_HOME_MB = 128 };
// a C4IX machine's disk when vm create is not told its size: sparse (vm
// create, above sparse_ok), so 2 GB costs nothing until it is written
enum { DEF_DISK_MB = 2048 };
enum { FMAP_RUN = 0x40000000, SYS_STATFS = 251, SYS_SYNC = 252, SYS_FMAP = 257, C4I_MMU = 0x80000, C4I_HV = 0x400000, CHUNK = 1048576, ARGW = 256 };
// SYS_TTY's session calls (c4ix.h TTY_SETSID, TTY_SID)
enum { VM_TTY_SETSID = 13, VM_TTY_SID = 16 };

// a system call by number (c4si.c's)
static int ksys(int num, long a, long b, long c) { return __c4_opcode(c, b, a, num); }

static char info_buf[4096];   // the control's INFO is past 512 bytes
static char cfg[2048];
static char path_buf[256];
static char args_buf[ARGW];
static char zeros[CHUNK];
static char text[4096];
static char from_buf[256];

// the systems vm create knows: their names, what they are, their kernels,
// boot archives, arguments and memory
static char *sys_name[N_SYS] = { "c4ix", "c4ix-text", "c4ke", "c4dos", "linux-openrisc1000" };
static char *sys_label[N_SYS] = { "C4IX, its desktop", "C4IX, its text console", "C4KE, at its shell", "C4DOS, grin and the games",
                                  "Linux on OpenRISC 1000 (jor1k)" };
static char *sys_kernel[N_SYS] = { "c4ix32.c4r", "c4ix32.c4r", "c4ke32.c4r", "c4dos32.c4r", "-" };
static char *sys_boot[N_SYS] = { "c4ix.tar", "c4ix.tar", "c4ix.tar", "c4dos.tar", "-" };
static char *sys_args[N_SYS] = { "--desktop --no-top", "", "", "", "fs=full" };
static int sys_mb[N_SYS] = { 256, 128, 128, 256, 64 };
// ... and on the 64-bit hypervisor (c4pcw64.elf), the systems of 64-bit
// words: C4KE with its own root (C4IX's 64-bit disk has none of it), C4DOS
// with its BUILD floppy (grin and the games are 32-bit only); OpenRISC is
// libjs's alone
static char *sys_label64[N_SYS] = { "C4IX 64-bit, its desktop", "C4IX 64-bit, its text console", "C4KE 64-bit, at its shell",
                                    "C4DOS 64-bit, its BUILD floppy (grin and the games are 32-bit)", "Linux on OpenRISC 1000 (jor1k)" };
static char *sys_kernel64[N_SYS] = { "c4ix64.c4r", "c4ix64.c4r", "c4ke64.c4r", "c4dos64.c4r", "-" };
static char *sys_boot64[N_SYS] = { "c4ix64.tar", "c4ix64.tar", "c4ke64.tar", "c4dos64.tar", "-" };
// ... and the host's systems they are, where it has its own (host_images)
static char *sys_hostk[N_SYS] = { "c4ix", "c4ix", "c4ke", "c4dos", "linux-openrisc1000" };
static char *sys_hostb[N_SYS] = { "c4ix", "c4ix", "c4ix", "c4dos", "linux-openrisc1000" };
// /vm/images' files, and where each is on the C4PC disc
static char *img_name[N_IMG] = { "c4ix32.c4r", "c4ix.tar", "c4ke32.c4r", "c4dos32.c4r", "c4dos.tar", "c4ix64.c4r", "c4ix64.tar",
                                 "c4ke64.c4r", "c4ke64.tar", "c4dos64.c4r", "c4dos64.tar" };
static char *img_disc[N_IMG] = { "boot/c4ix32.c4r", "boot/disk.tar", "boot/images/c4ke32.c4r", "boot/images/c4dos32.c4r", "boot/images/c4dos.tar",
                                 "boot/c4ix64.c4r", "boot/disk64.tar", "boot/images/c4ke64.c4r", "boot/images/c4ke64.tar",
                                 "boot/images/c4dos64.c4r", "boot/images/c4dos64.tar" };
// each one's word: vm images copies its hypervisor's own
static int img_bits[N_IMG] = { 32, 32, 32, 32, 32, 64, 64, 64, 64, 64, 64 };
static int images();
static int images_for(char *name);
static int hv_words();
static int word_bit(int bits);
static int or1k_images(char *src, char *dir);
static int or1k_map(int id, char *set);
// T somewhere in S
static int has_text(char *s, char *t) { int n; n = ustrlen(t); while (*s) { if (!ustrncmp(s, t, n)) return 1; ++s; } return 0; }
static int is_image(char *name);

// in one store (hvcall.h: nothing comes between, plan-spflush)
static int hv(int c, long a0, long a1, long a2, long a3) { return hv_call(c, a0, a1, a2, a3); }
// A machine made: NAME, MB, MMU, CPUS, ARGS, the host's systems for its
// kernel HOSTK and its boot archive HOSTB (0: none; WANT 1 if one is asked
// for), the image ILEN bytes at IMG, the boot archive TLEN at TAR. One call (C_SETUP: plan-spflush), so two vm's making
// machines at once cannot mix them; an older c4pc (-1) has it staged by
// C_NAME, C_MB, C_ARGS, C_HOSTSYS and C_NEW, as before. Its id; -1 no slot,
// -2 no memory for its files, -4 no such host system
static int vm_new(char *name, int mb, int mmu, int cpus, char *args, char *hostk, char *hostb, int want, char *img, int ilen, char *tar, int tlen) {
    long rec[12];
    int id;
    rec[0] = (long)name; rec[1] = mb; rec[2] = mmu; rec[3] = cpus; rec[4] = (long)args; rec[5] = (long)hostk;
    rec[6] = (long)img; rec[7] = ilen; rec[8] = (long)tar; rec[9] = tlen; rec[10] = want; rec[11] = (long)hostb;
    if ((id = hv(C_SETUP, (long)rec, 0, 0, 0)) != 0 - 1) return id == 0 - 3 ? 0 - 1 : id;
    hv(C_NAME, (long)name, 0, 0, 0);
    hv(C_MB, mb, mmu, cpus, 0);
    hv(C_ARGS, (long)args, 0, 0, 0);
    if (want && hv(C_HOSTSYS, (long)hostk, (long)hostb, 0, 0) < 0) return 0 - 4;
    return hv(C_NEW, (long)img, ilen, (long)tar, tlen);
}
static int there() { return (__c4_info() & C4I_HV) != 0; }
// HOST's line KEY (what the hypervisor says of its host): its value, or 0
static char host_val[64];
static char *host_line(char *key) {
    char *p;
    int n, k;
    if (!there() || hv(C_HOST, (long)text, sizeof text, 0, 0) < 0) return 0;
    n = ustrlen(key);
    p = text;
    while (*p) {
        if (!ustrncmp(p, key, n) && (p[n] == ' ' || p[n] == 10 || !p[n])) {
            p = p + n;
            while (*p == ' ') ++p;
            k = 0;
            while (*p && *p != 10 && k < 63) { host_val[k] = *p; ++k; ++p; }
            host_val[k] = 0;
            return host_val;
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return 0;
}
// the hypervisor has the systems itself (libjs's: HOST's "images host")
static int host_imgs = 0 - 1;
static int host_images() {
    char *v;
    if (host_imgs >= 0) return host_imgs;
    host_imgs = (v = host_line("images")) && !ustrcmp(v, "host") ? 1 : 0;
    return host_imgs;
}
// the hypervisor runs Linux on OpenRISC 1000 itself, its kernel and files
// its own (c4pc's pc/hvor1k.c: HOST's "or1k" line), though not the other
// systems (host_images)
static int host_or1k() { return host_images() || host_line("or1k") != 0; }
// KERNEL (vm.cfg's) is the hypervisor's own Linux on OpenRISC
static int or1k_kernel(char *kernel) { return !ustrcmp(kernel, "host:linux-openrisc1000"); }
// the most MB a disk image may be here (libjs's: the browser's storage is
// the PC's disk, HOST's "diskcap"), or 0 for no such limit
static int disk_cap() {
    char *v;
    return (v = host_line("diskcap")) ? uatoi(v) : 0;
}

static int file_size(char *path) {
    long st[4];
    if (ustat(path, st) < 0 || st[0] != 2) return 0 - 1;
    return st[1];
}
// PATH's size in sectors (a last one part filled counted), to 1 TB: the
// size's two words (ST_SIZE_LO, ST_SIZE_HI), which a kernel with C4IX_LFS
// fills past 2 GB (ST_SIZE alone stops there on a 32-bit word); -1 if none
static int file_sectors(char *path) {
    long st[ST_WORDS];
    int lo, hi;
    if (ustat2(path, st, ST_WORDS) < 0 || st[ST_TYPE] != 2) return 0 - 1;
    lo = st[ST_SIZE_LO];
    hi = st[ST_SIZE_HI] & 255;
    return (hi << 23) + ((lo >> 9) & 0x7FFFFF) + ((lo & 511) != 0);
}
// FD's kernel keeps 64-bit file positions (C4IX_LFS): a seek to 4 GB is
// taken, and FD is put back at 0. Always so at the 64-bit word
static int lfs_kernel(int fd) {
    long pos[2];
    if (sizeof(long) == 8) return 1;
    pos[0] = 0; pos[1] = 1;
    if (ulseek64(fd, pos, 0) < 0) return 0;
    pos[0] = 0; pos[1] = 0;
    ulseek64(fd, pos, 0);
    return 1;
}
// PATH whole into memory: its address, its length in *N; 0
static char *read_whole(char *path, int *n) {
    int fd, size, k, got;
    char *p;
    if ((size = file_size(path)) <= 0) { ufprintf(STDERR, "vm: no file %s\n", path); return 0; }
    if (!(p = (char *)ualloc(size))) { ufprintf(STDERR, "vm: no memory for %s (%d KB)\n", path, size / 1024); return 0; }
    if ((fd = uopen(path, O_RD)) < 0) { ufprintf(STDERR, "vm: cannot read %s\n", path); return 0; }
    got = 0;
    while (got < size && (k = uread(fd, p + got, size - got > CHUNK ? CHUNK : size - got)) > 0) got = got + k;
    uclose(fd);
    if (got != size) { ufprintf(STDERR, "vm: %s: read %d of %d bytes\n", path, got, size); return 0; }
    *n = size;
    return p;
}

// IMAGE's blocks as extents for the hypervisor (4 words each: its first
// sector in the image, the disk, the first sector there, how many): the
// table's address, how many in *N, the image's sectors in *SECTORS; 0.
// A call a run of blocks (SYS_FMAP's FMAP_RUN), not a block. map_quiet:
// a file on no disk is no error (up's boot archive, read the old way)
static int map_quiet;
static int fhole_ok = 1;                // the kernel has SYS_FHOLE (till it says no)
static long *extents(char *image, int *n, int *sectors) {
    int fd, size, lbn, nb;
    long r;
    int ne, cap;
    long *t, out[3];
    int spb, img, run, k;
    // its size in sectors: an image past 2 GB has more than an int's bytes
    if ((size = file_sectors(image)) <= 0) { ufprintf(STDERR, "vm: no file %s\n", image); return 0; }
    if ((fd = uopen(image, O_RD)) < 0) { ufprintf(STDERR, "vm: cannot open %s\n", image); return 0; }
    r = ksys(SYS_FMAP, fd, 0, (long)out);
    if (r < 0) { uclose(fd); if (!map_quiet) ufprintf(STDERR, "vm: %s is not a file on a disk (an ext2 one: mount hdNpP)\n", image); return 0; }
    spb = out[2];
    nb = (size + spb - 1) / spb;
    cap = 64; ne = 0;
    if (!(t = (long *)ualloc(cap * 4 * sizeof(long)))) { uclose(fd); return 0; }
    lbn = 0;
    while (lbn < nb) {
        r = ksys(SYS_FMAP, fd, lbn | FMAP_RUN, (long)out);
        if (r < 0) { uclose(fd); ufprintf(STDERR, "vm: %s: its block %d cannot be found\n", image, lbn); return 0; }
        run = r > 0 ? r : 1;
        // a hole: how long, at once (SYS_FHOLE; a kernel without it: a block a call)
        if (!r && fhole_ok) { k = ksys(SYS_FHOLE, fd, lbn, nb - lbn); if (k > 0) run = k; else if (k < 0) fhole_ok = 0; }
        if (run > nb - lbn) run = nb - lbn;
        if (r > 0) {
            img = lbn * spb;
            if (ne && t[4 * (ne - 1) + 1] == out[0] && t[4 * (ne - 1)] + t[4 * (ne - 1) + 3] == img &&
                t[4 * (ne - 1) + 2] + t[4 * (ne - 1) + 3] == out[1]) t[4 * (ne - 1) + 3] = t[4 * (ne - 1) + 3] + run * spb;
            else {
                if (ne == cap) {
                    cap = cap * 2;
                    r = (long)ualloc(cap * 4 * sizeof(long));
                    if (!r) { uclose(fd); ufprintf(STDERR, "vm: no memory for %s's map\n", image); return 0; }
                    memcpy((char *)r, (char *)t, ne * 4 * sizeof(long));
                    t = (long *)r;
                }
                t[4 * ne] = img; t[4 * ne + 1] = out[0]; t[4 * ne + 2] = out[1]; t[4 * ne + 3] = run * spb;
                ++ne;
            }
        }
        lbn = lbn + run;
    }
    uclose(fd);
    // none: a sparse image nothing has been written to yet (vm create's)
    *n = ne;
    *sectors = nb * spb;
    return t;
}

// NAME's disk image (vm.cfg's disk): its size, and what of it VM 0's disk
// holds -- a sparse one's MBs its guest has written (plan-2gb A5) -- and
// how much VM 0's disk has free, a line
static int cfg_get(char *key, char *out, int w);
static int disk_use(char *name) {
    char dk[128];
    long *t;
    int n, sectors, used, k;
    long st[8];
    if (name[0] >= '0' && name[0] <= '9') return 0;
    upathjoin(path_buf, 256, "/vm", name);
    upathjoin(path_buf, 256, path_buf, "vm.cfg");
    if ((k = uslurp(path_buf, cfg, sizeof cfg - 1)) <= 0) return 0;
    cfg[k] = 0;
    if (!cfg_get("disk", dk, 128)) return 0;
    map_quiet = 1;
    t = extents(dk, &n, &sectors);
    map_quiet = 0;
    if (!t) return 0;
    used = 0; k = 0;
    while (k < n) { used = used + t[4 * k + 3]; ++k; }
    used = (used + 2047) / 2048;                  // sectors to MB, a part one counted
    uprintf("disk %s %d MB, %d MB of it on VM 0's disk%s", dk, sectors / 2048, used, used < sectors / 2048 ? " (sparse)" : "");
    if (ksys(SYS_STATFS, (long)dk, (long)st, 0) >= 0 && st[0] > 0) uprintf(", %d MB free there", st[2] / (1048576 / st[0]));
    uprintf("\n");
    return used < sectors / 2048;
}
static void show(int id) {
    int k;
    if (hv(C_INFO, id, (long)info_buf, sizeof info_buf, 0) < 0) return;
    uprintf("%s", info_buf);
    // the control's: who has its display, from its own kernel (DISP_INFO):
    // a desktop that draws nothing tells here whether it stands aside, and
    // for whom (include/display.h)
    if (id == 0) {
        k = udisplay(DISP_INFO, 0);
        uprintf("%sdisplay holder %d%s prev %d want %d parked %d screen %d\n", info_buf[0] && info_buf[ustrlen(info_buf) - 1] != '\n' ? "\n" : "",
                k, udisplay(DISP_INFO, 5) ? "" : " gone", udisplay(DISP_INFO, 1), udisplay(DISP_INFO, 2), udisplay(DISP_INFO, 3), udisplay(DISP_INFO, 4));
    }
}
// An image of MB at PATH, its last SHORT bytes left off: 0, or 1
static int mkimage(char *path, int mb, int short_) {
    int fd, k, n, w, cap;
    if ((cap = disk_cap()) > 0 && mb > cap) { ufprintf(STDERR, "vm: an image is %d MB at most here (the PC's disk is this browser's storage)\n", cap); return 1; }
    if ((fd = uopen(path, O_WR + O_CREATE + O_TRUNCATE)) < 0) { ufprintf(STDERR, "vm: cannot make %s\n", path); return 1; }
    // past 2 GB its positions are 64-bit: a kernel without them (an older
    // one, or libjs's: C4IX_LFS) would leave a file of 2 GB less a byte
    if ((mb > 2048 || (mb == 2048 && !short_)) && !lfs_kernel(fd)) { uclose(fd); uunlink(path); ufprintf(STDERR, "vm: a disk image is 2047 MB at most on this kernel (no 64-bit file positions)\n"); return 1; }
    n = mb * (1048576 / CHUNK);
    k = 0;
    while (k < n) {
        w = k == n - 1 ? CHUNK - short_ : CHUNK;
        if (write(fd, zeros, w) != w) { uclose(fd); ufprintf(STDERR, "vm: %s: the disk is full at %d MB\n", path, k * (CHUNK / 1024) / 1024); return 1; }
        ++k;
        if (k % (64 * 1048576 / CHUNK) == 0) uprintf("vm: %s: %d of %d MB\n", path, k * (CHUNK / 1024) / 1024, mb);
    }
    uclose(fd);
    ksys(SYS_SYNC, 0, 0, 0);
    if (short_) uprintf("vm: %s: %d MB, less %d bytes\n", path, mb, short_);
    else uprintf("vm: %s: %d MB\n", path, mb);
    return 0;
}
static int find(char *s);
static char sp_img[128];               // delete's: the machine's disk, for sp_stop
// a sparse image of MB at PATH (plan-2gb A5): its size set, no block
// written (SYS_FTRUNC64), so it costs VM 0's disk only what its guest
// writes, the hypervisor having VM 0 make each MB it writes into (vm
// sparse, below). 0, or 1
static int mksparse(char *path, int mb) {
    int fd;
    long w[2];
    int k;
    if (mb < 1 || mb > 1048575) { ufprintf(STDERR, "vm: a disk image is 1 to 1048575 MB (1 TB)\n"); return 1; }
    if ((k = disk_cap()) > 0 && mb > k) { ufprintf(STDERR, "vm: an image is %d MB at most here (the PC's disk is this browser's storage)\n", k); return 1; }
    if ((fd = uopen(path, O_WR + O_CREATE + O_TRUNCATE)) < 0) { ufprintf(STDERR, "vm: cannot make %s\n", path); return 1; }
    if (mb > 2047 && !lfs_kernel(fd)) { uclose(fd); uunlink(path); ufprintf(STDERR, "vm: a disk image is 2047 MB at most on this kernel (no 64-bit file positions)\n"); return 1; }
    // MB * 2^20 in two words: the low 12 bits of MB go into the high half of the low word
    w[0] = (long)(mb & 4095) << 20; w[1] = mb >> 12;
    if ((k = ksys(SYS_FTRUNC64, fd, (long)w, 0)) < 0) {
        uclose(fd); uunlink(path);
        if (k == 0 - 27) { ufprintf(STDERR, "vm: %s: %d MB is longer than a file on VM 0's disk can be (16 GB at 1 KB blocks, 4 TB at 4 KB)\n", path, mb); return 1; }
        return 2;
    }
    uclose(fd);
    ksys(SYS_SYNC, 0, 0, 0);
    uprintf("vm: %s: %d MB, sparse (VM 0's disk gives it what its machine writes)\n", path, mb);
    return 0;
}
// sparse here: the hypervisor holds a sparse disk's writes (C_SPARSE: an
// older c4pc's, and libjs's, refuse writes into an image's holes)
// machine ID's name, where S is its number (the helper's pid file is by
// name), else S
static char mname_buf[32];
static char *mname(int id, char *s) {
    char *p;
    int k;
    if (s[0] < '0' || s[0] > '9') return s;
    if (hv(C_INFO, id, (long)info_buf, sizeof info_buf, 0) < 0) return s;
    p = info_buf;
    while (*p && ustrncmp(p, "name ", 5)) { while (*p && *p != 10) ++p; if (*p) ++p; }
    if (!*p) return s;
    p = p + 5; k = 0;
    while (*p && *p != 10 && k < 31) { mname_buf[k] = *p; ++k; ++p; }
    mname_buf[k] = 0;
    return mname_buf;
}
static int sparse_ok() { return there() && hv(C_SPARSE, 0, 0, 0, 0) == 0 - 2; }

// ---- a sparse disk's MBs (plan-2gb A5; hv.c, above xmap_rw) ----
// Machine ID's MBs its guest wrote into where FD's image has no blocks:
// each made on VM 0's disk, not written (SYS_FALLOC: the hypervisor writes
// what it holds there), and its sectors given (C_ALLOC_DONE). NB the
// image's blocks, SPB sectors each. How many served, or -1: no such disk
enum { SP_EXT = 1024 };                 // an MB's blocks at most (1 KB blocks), so its extents
static long sp_t[4 * SP_EXT];
static int sp_why;                      // the call sp_serve was told -2 by ("not your disk")
static int sp_serve(int id, int fd, int nb, int spb, int unit, int gen) {
    int mb, bpm, lbn, k, b, r, run, ne, n;
    long out[3], pk[2];
    n = 0;
    // what the guest gave back first (plan-trim: its discards, which the
    // hypervisor cut out of its map): the image's blocks there freed
    // (SYS_FPUNCH). The hypervisor asks for no piece a punch is over until
    // the punch is done, so these go before the pieces below
    while ((r = hv(C_PUNCH_ASK, id, gen, (long)pk, 0)) == 1) {
        ++n;
        r = pk[0] % spb || pk[1] % spb ? 0 - 1 : ksys(SYS_FPUNCH, fd, pk[0] / spb, pk[1] / spb);
        hv(C_PUNCH_DONE, id, pk[0], r, 0);
    }
    if (r == 0 - 2) { sp_why = C_PUNCH_ASK; return 0 - 1; }
    bpm = unit / spb;                      // the hypervisor's piece (C_SPARSE), in VM 0's blocks
    if (bpm < 1) bpm = 1;
    while ((mb = hv(C_ALLOC_ASK, id, gen, 0, 0)) >= 0) {
        ++n;
        lbn = mb * bpm;
        k = nb - lbn; if (k > bpm) k = bpm;
        if (k < 1) { hv(C_ALLOC_DONE, id, mb, 0, 0 - 22); continue; }
        if ((r = ksys(SYS_FALLOC, fd, lbn, k)) < 0) { hv(C_ALLOC_DONE, id, mb, 0, r == 0 - 1 ? 0 - 5 : r); continue; }
        ne = 0; b = 0;
        while (b < k) {
            if ((r = ksys(SYS_FMAP, fd, (lbn + b) | FMAP_RUN, (long)out)) <= 0) break;
            run = r < k - b ? r : k - b;
            if (ne && sp_t[4 * (ne - 1) + 1] == out[0] && sp_t[4 * (ne - 1) + 2] + sp_t[4 * (ne - 1) + 3] == out[1])
                sp_t[4 * (ne - 1) + 3] = sp_t[4 * (ne - 1) + 3] + run * spb;
            else {
                if (ne == SP_EXT) break;
                sp_t[4 * ne] = (lbn + b) * spb; sp_t[4 * ne + 1] = out[0]; sp_t[4 * ne + 2] = out[1]; sp_t[4 * ne + 3] = run * spb;
                ++ne;
            }
            b = b + run;
        }
        hv(C_ALLOC_DONE, id, mb, (long)sp_t, b == k ? ne : 0 - 5);
    }
    // the blocks' map on the disk once the hypervisor has written them
    if (n) ksys(SYS_SYNC, 0, 0, 0);
    if (mb == 0 - 2) { sp_why = C_ALLOC_ASK; return 0 - 1; }
    return n;
}
// IMAGE's block count and size in sectors (*NB, *SPB) on FD: 0, or -1
static int sp_geom(int fd, char *image, int *nb, int *spb) {
    long out[3];
    int s;
    if (ksys(SYS_FMAP, fd, 0, (long)out) < 0 || out[2] < 1) return 0 - 1;
    *spb = out[2];
    if ((s = file_sectors(image)) <= 0) return 0 - 1;
    *nb = (s + *spb - 1) / *spb;
    return 0;
}
// ID's MBs held, all served here (its helper stopped, or never started):
// before the machine is taken out. 0, or 1
static int sp_drain(int id, char *image) {
    int fd, nb, spb, tries, unit, gen;
    // pieces left asked (its helper stopped mid-piece) or full: wanted again
    if (hv(C_SPRESET, id, 0, 0, 0) <= 0) return 0;
    if ((fd = uopen(image, O_RDWR)) < 0 || sp_geom(fd, image, &nb, &spb) < 0) { if (fd >= 0) uclose(fd); return 1; }
    if ((unit = hv(C_SPARSE, id, 0, 0, 0)) < 1) unit = 2048;
    gen = hv(C_SPGEN, id, 0, 0, 0);
    tries = 0;
    while (hv(C_SPHELD, id, 0, 0, 0) > 0 && tries < 300) { if (sp_serve(id, fd, nb, spb, unit, gen) <= 0) { umsleep(100); ++tries; } }
    uclose(fd);
    ksys(SYS_SYNC, 0, 0, 0);
    return hv(C_SPHELD, id, 0, 0, 0) > 0;
}
// /vm/NAME/sparse.pid: its helper's process
static void sp_pidfile(char *name, char *out) {
    upathjoin(out, 128, "/vm", name);
    upathjoin(out, 128, out, "sparse.pid");
}
// NAME's helper for machine ID, if it still runs: the task sparse.pid
// names, if its command line is "... sparse ID ..." (SYS_TASKARGS), so
// that an id another task has since been given is never taken for it;
// 0 if none. By the machine's id alone, not its name: a machine renamed
// while it ran keeps the helper it had, under its old name, and vm delete
// left it holding the image, which then could not be removed
// (test-hvweb-admin, 2026-12-27)
static char hp_line[200];
static int helper_task(int id, char *name) {
    char pf[128], b[16], want[96], *p;
    int k, pid, n;
    sp_pidfile(name, pf);
    if ((k = uslurp(pf, b, 15)) <= 0) return 0;
    b[k] = 0;
    if ((pid = uatoi(b)) <= 1) return 0;
    if (ksys(SYS_TASKARGS, pid, (long)hp_line, sizeof hp_line) < 0) return 0;
    ustrcpy(want, " sparse "); ustrcat(want, uitoa(id, b)); ustrcat(want, " ");
    n = ustrlen(want);
    p = hp_line;
    while (*p) { if (!ustrncmp(p, want, n)) return pid; ++p; }
    return 0;
}
// NAME's helper stopped, and what its machine ID holds drained (IMAGE): a
// machine about to be taken out. 0, or 1 (still held). Only the helper
// itself is stopped: an id in sparse.pid that is now another task's is left
static int sp_stop(int id, char *name, char *image) {
    char pf[128];
    int k;
    sp_pidfile(name, pf);
    if ((k = helper_task(id, name)) > 1) { ukill(k, 9); umsleep(100); }
    uunlink(pf);
    return image && image[0] ? sp_drain(id, image) : 0;
}
// vm sparse ID NAME IMAGE: the helper vm up starts for a sparse disk (not
// for people): it serves ID's asks every 10 ms while the machine is NAME's
// and runs, is paused, or holds MBs, and ends 10 s after it does none
static int sparse_helper(int id, char *name, char *image) {
    int fd, nb, spb, r, st, unit, gen, down, waited, k, odd;
    // a session and group of its own (setsid): not its starter's, whose
    // terminal's hang-up (an SSH login's, a desktop terminal's, closed)
    // goes to the whole session -- a helper that dies so leaves its machine
    // paused at its next write into a hole, with nothing to say why
    ksys(SYS_TTY, VM_TTY_SETSID, 0, 0);
    if ((fd = uopen(image, O_RDWR)) < 0 || sp_geom(fd, image, &nb, &spb) < 0) { ufprintf(STDERR, "vm: sparse: %s cannot be opened\n", image); return 1; }
    if ((unit = hv(C_SPARSE, id, 0, 0, 0)) < 1) unit = 2048;
    gen = hv(C_SPGEN, id, 0, 0, 0);       // this disk's: another's later in the slot is told no
    ksys(SYS_HALTHOLD, 1, 0, 0);          // VM 0's shutdown waits for this (2 minutes at most)
    down = 0; waited = 0; odd = 0;
    // while the machine has this disk: halted too, as vm start (or
    // Machines) may start it again with no vm up
    while (1) {
        // told "not your disk" (-2): asked again, ten times over a second,
        // before this ends -- a call can be told what was another's (an
        // older hypervisor's registers, plan-spflush), and a helper gone
        // leaves its machine waiting for good. Gone only if the disk is
        if ((r = sp_serve(id, fd, nb, spb, unit, gen)) < 0) {
            k = 0;
            while (k < 10 && hv(C_SPGEN, id, 0, 0, 0) == gen) { umsleep(100); ++k; }
            if (k == 10) {
                if (++odd <= 3) ufprintf(STDERR, "vm sparse %d %s: call %d answered -2 (not this disk), but its disk is still gen %d: going on\n", id, name, sp_why, gen);
                continue;
            }
            ufprintf(STDERR, "vm sparse %d %s: ends: call %d answered -2, and the machine's disk is now gen %d, not this helper's %d\n",
                     id, name, sp_why, hv(C_SPGEN, id, 0, 0, 0), gen);
            uclose(fd);
            ksys(SYS_SYNC, 0, 0, 0);
            return 3;                     // (not 0: the kernel's log says a helper ended so)
        }
        if (r > 0) continue;
        st = hv(C_STATE, id, 0, 0, 0);
        // VM 0 shutting down: its machine stopped, as by its power button,
        // and what it holds put on the disk before this ends
        if (!down && ksys(SYS_HALTHOLD, 0, 0, 0) == 1) { down = 1; if (st == S_RUN || st == S_PAUSE) hv(C_STOP, id, 0, 0, 0); }
        if (down && ((st != S_RUN && st != S_PAUSE && hv(C_SPHELD, id, 0, 0, 0) <= 0) || ++waited > 9000)) break;
        umsleep(down || st == S_RUN || st == S_PAUSE ? 10 : 100);
    }
    uclose(fd);
    ksys(SYS_SYNC, 0, 0, 0);
    return 0;
}
// NAME's helper for machine ID's sparse IMAGE started (vm sparse, spawned
// and not waited for), its id in sparse.pid: the id, or -1
static int helper_spawn(int id, char *name, char *image) {
    char pf[128], b[16], *av[6], ids[12];
    int k, fd;
    uitoa(id, ids);
    av[0] = "vm"; av[1] = "sparse"; av[2] = ids; av[3] = name; av[4] = image; av[5] = 0;
    if ((k = spawn("/bin/vm", 5, av)) < 0) { ufprintf(STDERR, "vm: %s: no helper for its sparse disk: its writes into its holes wait\n", name); return 0 - 1; }
    sp_pidfile(name, pf);
    uitoa(k, b);
    if ((fd = uopen(pf, O_WR + O_CREATE + O_TRUNCATE)) >= 0) { write(fd, b, ustrlen(b)); write(fd, "\n", 1); uclose(fd); }
    return k;
}
// ---- a C4DOS machine's home drive, B: (2026-12-27). C4DOS's disk says
// DRIVES.SYS HOME=B: (the page's B: is the browser's store); a hypervisor
// guest had none, and DOS said so. vm up gives it /vm/NAME/home.tar (its
// vm.cfg's "home FILE", or "home none" for none) as a drive the guest
// writes (C_HOME); `vm home NAME`, started with it, writes the file again
// whenever its files changed (C_HOMEGEN, C_HOMEGET): two seconds after,
// when the machine halts, and when VM 0 shuts down. vm up takes them once
// more before a halted machine is made again ----
// the home file for the vm.cfg read into CFG, into OUT (128): 1, or 0 none
// (not C4DOS, or "home none")
static int home_path(char *name, char *out) {
    char sys[24];
    if (!cfg_get("system", sys, 24) || ustrcmp(sys, "c4dos")) return 0;
    if (cfg_get("home", out, 128)) return ustrcmp(out, "none") && out[0] == '/';
    upathjoin(out, 128, "/vm", name);
    upathjoin(out, 128, out, "home.tar");
    return 1;
}
// machine ID's home files into PATH (PATH.new first, then renamed over it,
// so that a power cut leaves the old one or the new, never half): 0, or 1
static char *home_buf;
static int home_cap;
static int home_save(int id, char *path) {
    char tmp[140];
    int n, fd, k;
    if ((n = hv(C_HOMEGET, id, 0, 0, 0)) < 0) return 1;
    if (n > home_cap) {
        if (!(home_buf = (char *)ualloc(n + 65536))) { home_cap = 0; ufprintf(STDERR, "vm: no memory for a home drive of %d KB\n", n / 1024); return 1; }
        home_cap = n + 65536;
    }
    if ((n = hv(C_HOMEGET, id, (long)home_buf, home_cap, 0)) < 0) return 1;
    ustrcpy(tmp, path); ustrcat(tmp, ".new");
    if ((fd = uopen(tmp, O_WR + O_CREATE + O_TRUNCATE)) < 0) { ufprintf(STDERR, "vm: cannot write %s\n", tmp); return 1; }
    k = write(fd, home_buf, n);
    uclose(fd);
    if (k != n || urename(tmp, path) < 0) { uunlink(tmp); ufprintf(STDERR, "vm: %s not written\n", path); return 1; }
    ksys(SYS_SYNC, 0, 0, 0);
    return 0;
}
// /vm/NAME/home.pid: its home helper's process
static void home_pidfile(char *name, char *out) {
    upathjoin(out, 128, "/vm", name);
    upathjoin(out, 128, out, "home.pid");
}
// NAME's home helper stopped, if it runs (its command line "... home NAME")
static void home_stop(char *name) {
    char pf[128], b[16], want[64], *p;
    int k, pid;
    home_pidfile(name, pf);
    if ((k = uslurp(pf, b, 15)) > 0) {
        b[k] = 0;
        if ((pid = uatoi(b)) > 1 && ksys(SYS_TASKARGS, pid, (long)hp_line, sizeof hp_line) >= 0) {
            ustrcpy(want, " home "); ustrcat(want, name);
            k = ustrlen(want);
            p = hp_line;
            while (*p) { if (!ustrncmp(p, want, k) && (!p[k] || p[k] == ' ')) { ukill(pid, 9); umsleep(100); break; } ++p; }
        }
    }
    uunlink(pf);
}
// machine ID (NAME) given its home drive, from PATH (none there yet: empty)
static int home_give(int id, char *name, char *path) {
    char *t;
    int n, k;
    n = 0; t = 0;
    if (file_size(path) > 0 && !(t = read_whole(path, &n))) return 1;
    // -1 for a machine just made is an older c4pc's, which knows no C_HOME
    k = hv(C_HOME, id, (long)t, n, 0);
    if (k == 0 - 1) { uprintf("vm: %s: this hypervisor keeps no home drive (an older c4pc): DOS has no B:\n", name); return 0; }
    if (k < 0) { ufprintf(STDERR, "vm: %s: its home drive %s was not given (%d)\n", name, path, k); return 1; }
    uprintf("vm: %s: its home drive B: is %s (%d KB)\n", name, path, n / 1024);
    return 0;
}
static int home_spawn(char *name) {
    char pf[128], b[16], *av[4];
    int k, fd;
    av[0] = "vm"; av[1] = "home"; av[2] = name; av[3] = 0;
    if ((k = spawn("/bin/vm", 3, av)) < 0) { ufprintf(STDERR, "vm: %s: no helper for its home drive: what DOS writes to B: is not kept\n", name); return 0 - 1; }
    home_pidfile(name, pf);
    uitoa(k, b);
    if ((fd = uopen(pf, O_WR + O_CREATE + O_TRUNCATE)) >= 0) { write(fd, b, ustrlen(b)); write(fd, "\n", 1); uclose(fd); }
    return k;
}
// vm home NAME: the helper. Its machine's home written whenever it changed,
// while the machine has it and is NAME's; once more as it halts, or as VM 0
// shuts down (which waits for this: SYS_HALTHOLD)
static int home_helper(char *name) {
    char path[128];
    int id, gen, saved, st, down, k;
    upathjoin(path_buf, 256, "/vm", name);
    upathjoin(path_buf, 256, path_buf, "vm.cfg");
    if ((k = uslurp(path_buf, cfg, sizeof cfg - 1)) <= 0) return 1;
    cfg[k] = 0;
    if (!home_path(name, path) || (id = find(name)) <= 0) return 1;
    ksys(SYS_HALTHOLD, 1, 0, 0);
    saved = 0; down = 0;
    while (1) {
        if (find(name) != id || (gen = hv(C_HOMEGEN, id, 0, 0, 0)) < 0) break;   // taken out: vm up took its files first
        if (gen != saved && !home_save(id, path)) saved = gen;
        st = hv(C_STATE, id, 0, 0, 0);
        if (!down && ksys(SYS_HALTHOLD, 0, 0, 0) == 1) down = 1;
        if ((down || (st != S_RUN && st != S_PAUSE)) && gen == saved) break;
        umsleep(down ? 200 : 2000);
    }
    return 0;
}

// vm info NAME's line for a sparse disk's helper (a sparse.pid, or a disk
// with holes): running, and in a session of its own, or none
static void helper_info(int id, char *name, int sparse) {
    char pf[128];
    int k, sid;
    if (name[0] >= '0' && name[0] <= '9') return;
    sp_pidfile(name, pf);
    if (!sparse && file_size(pf) < 0) return;
    if ((k = helper_task(id, name)) > 0) {
        sid = ksys(SYS_TTY, VM_TTY_SID, k, 0);
        if (sid == k) uprintf("helper task %d (vm sparse), its own session\n", k);
        else uprintf("helper task %d (vm sparse), in session %d\n", k, sid);
    } else uprintf("helper none: its writes into the disk's holes wait (vm helper %s starts one)\n", name);
}
// vm helper NAME: its sparse disk's helper started if it is not running
// (a running or paused machine; vm up starts one with the machine)
static int helper_cmd(char *name) {
    char dk[128];
    int id, st, k;
    if (name[0] >= '0' && name[0] <= '9') { ufprintf(STDERR, "vm: helper NAME: a machine's name, not its id\n"); return 1; }
    if ((id = find(name)) <= 0) { ufprintf(STDERR, "vm: no machine %s (vm list lists them)\n", name); return 1; }
    st = hv(C_STATE, id, 0, 0, 0);
    if (st != S_RUN && st != S_PAUSE) { ufprintf(STDERR, "vm: %s is not running: vm up %s starts it and its helper\n", name, name); return 1; }
    if ((k = helper_task(id, name)) > 0) { uprintf("vm: %s's helper is running (task %d)\n", name, k); return 0; }
    upathjoin(path_buf, 256, "/vm", name);
    upathjoin(path_buf, 256, path_buf, "vm.cfg");
    if ((k = uslurp(path_buf, cfg, sizeof cfg - 1)) <= 0) { ufprintf(STDERR, "vm: no %s\n", path_buf); return 1; }
    cfg[k] = 0;
    if (!cfg_get("disk", dk, 128)) { ufprintf(STDERR, "vm: %s has no disk: no helper to start\n", name); return 1; }
    if (hv(C_SPARSE, id, 0, 0, 0) < 0) { ufprintf(STDERR, "vm: this hypervisor holds no sparse disks: no helper to start\n"); return 1; }
    if ((k = helper_spawn(id, name, dk)) < 0) return 1;
    uprintf("vm: %s's helper started (task %d)%s\n", name, k, st == S_PAUSE ? "; a pause for its disk ends once it has served what is held" : "");
    return 0;
}
// vm resume's: machine ID (NAME) running or paused, its disk (vm.cfg's)
// sparse, with holes, and no helper alive: one started, as vm helper
// would, since a machine paused because its helper died is paused again
// at its next write into a hole. Nothing said when there is nothing to do
static void helper_resume(int id, char *name) {
    char dk[128];
    long *t;
    int n, sectors, used, k, st;
    if (name[0] >= '0' && name[0] <= '9') return;
    st = hv(C_STATE, id, 0, 0, 0);
    if ((st != S_RUN && st != S_PAUSE) || helper_task(id, name) > 0) return;
    upathjoin(path_buf, 256, "/vm", name);
    upathjoin(path_buf, 256, path_buf, "vm.cfg");
    if ((k = uslurp(path_buf, cfg, sizeof cfg - 1)) <= 0) return;
    cfg[k] = 0;
    if (!cfg_get("disk", dk, 128) || hv(C_SPARSE, id, 0, 0, 0) < 0) return;
    map_quiet = 1;
    t = extents(dk, &n, &sectors);
    map_quiet = 0;
    if (!t) return;
    used = 0; k = 0;
    while (k < n) { used = used + t[4 * k + 3]; ++k; }
    if (used >= sectors) return;                          // preallocated: no hole to write into
    if ((k = helper_spawn(id, name, dk)) >= 0) uprintf("vm: %s's sparse disk had no helper: one started (task %d)\n", name, k);
}
// IMAGE, given ID as its disk by T's N extents of SECTORS: sparse to the
// hypervisor, and where it has holes, NAME's helper started
static void sp_start(int id, char *name, char *image, long *t, int n, int sectors) {
    int k, used, fd, nb, spb;
    if (hv(C_SPARSE, id, 0, 0, 0) < 0) return;          // an older c4pc: holes refused, as before
    used = 0; k = 0;
    while (k < n) { used = used + t[4 * k + 3]; ++k; }
    if (used >= sectors) return;                          // preallocated: no hole to write into
    sp_stop(id, name, 0);
    // what the guest frees given back to VM 0's disk (plan-trim): its disk
    // says it takes discards from now on, before it runs (an older c4pc:
    // no such call, and nothing changes)
    if ((fd = uopen(image, O_RDWR)) >= 0) {
        if (sp_geom(fd, image, &nb, &spb) == 0) hv(C_TRIMON, id, spb, 0, 0);
        uclose(fd);
    }
    helper_spawn(id, name, image);
}

// the longest file the disk holding PATH can have, in MB, from its block
// size (ext2's direct, single, double and triple indirect blocks, as
// e2_maxblk): 16448 at 1 KB blocks, 4198404 at 4 KB; 0 if not said
static int max_file_mb(char *path) {
    char dir[128];
    long st[8];
    int k, p, bs;
    ustrcpy(dir, path);
    k = ustrlen(dir);
    while (k > 0 && dir[k - 1] != '/') --k;
    if (k > 1) dir[k - 1] = 0; else ustrcpy(dir, k ? "/" : ".");
    if (ksys(SYS_STATFS, (long)dir, (long)st, 0) < 0 || (bs = st[0]) < 1024 || bs > 1048576) return 0;
    p = bs / 4;
    if (p > 1024) return 0;
    return (12 + p + p * p + p * p * p) / (1048576 / bs);
}
// the MB free on the disk PATH would be on, PATH's own blocks (made again)
// counted free; -1 if not known
static int free_mb(char *path) {
    char dir[128];
    long st[8];
    int k, bs, own;
    ustrcpy(dir, path);
    k = ustrlen(dir);
    while (k > 0 && dir[k - 1] != '/') --k;
    if (k > 1) dir[k - 1] = 0; else ustrcpy(dir, k ? "/" : ".");
    if (ksys(SYS_STATFS, (long)dir, (long)st, 0) < 0 || (bs = st[0]) < 1024 || bs > 1048576) return 0 - 1;
    own = file_sectors(path);
    return st[2] / (1048576 / bs) + (own > 0 ? own / 2048 : 0);
}
static int mkdisk(char *path, int mb);
// vm mkdisk FILE MB [--sparse] (Machines' and hvweb's New disk image): never
// over an image that is there (a machine's disk, its files gone with it)
static int mkdisk_cmd(char *path, int mb, int sparse) {
    int k;
    if (file_size(path) >= 0) { ufprintf(STDERR, "vm: %s is there already: vm mkdisk does not write over a file (rm it first, or another name)\n", path); return 1; }
    if (sparse && !sparse_ok()) { uprintf("vm: this hypervisor does not hold a sparse disk's writes: %s made whole\n", path); sparse = 0; }
    if (sparse) {
        if ((k = mksparse(path, mb)) != 2) return k;
        uprintf("vm: no sparse file on this kernel: %s made whole\n", path);
    }
    return mkdisk(path, mb);
}
static int mkdisk(char *path, int mb) {
    int k;
    if (mb < 1) { ufprintf(STDERR, "vm: mkdisk FILE MB\n"); return 1; }
    // past 2047 MB only where the kernel has 64-bit file positions
    // (mkimage asks it); 1 TB at most, the sectors an int holds
    if (mb > 1048575) { ufprintf(STDERR, "vm: a disk image is 1048575 MB (1 TB) at most\n"); return 1; }
    // past what VM 0's disk can hold in a file: said now, not GBs of zeros later
    if ((k = max_file_mb(path)) > 0 && mb > k) {
        ufprintf(STDERR, "vm: %s: %d MB is longer than a file on VM 0's disk can be (%d MB with its blocks)\n", path, mb, k);
        return 1;
    }
    // more than VM 0's disk has free: said now, not after it is filled with zeros
    // (vm create --full, 2048 MB when not told, on a small disk)
    if ((k = free_mb(path)) >= 0 && mb > k) {
        ufprintf(STDERR, "vm: %s: %d MB written whole is more than VM 0's disk has free (%d MB): a smaller one, or sparse (no --full)\n", path, mb, k);
        return 1;
    }
    return mkimage(path, mb, 0);
}

// KEY's value in the vm.cfg text at CFG, into OUT (W bytes): 1, or 0
static int cfg_get(char *key, char *out, int w) {
    char *p;
    int k, n;
    p = cfg;
    n = ustrlen(key);
    while (*p) {
        while (*p == ' ' || *p == 9) ++p;
        if (*p != '#' && !ustrncmp(p, key, n) && (p[n] == ' ' || p[n] == 9 || p[n] == 10 || p[n] == 13 || !p[n])) {
            p = p + n;
            while (*p == ' ' || *p == 9) ++p;
            k = 0;
            while (*p && *p != 10 && *p != 13 && k < w - 1) { out[k] = *p; ++k; ++p; }
            while (k > 0 && (out[k - 1] == ' ' || out[k - 1] == 9)) --k;
            out[k] = 0;
            return 1;
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return 0;
}

// ---- vm tasks: a guest's tasks (C_TASKS 52, docs/c4pc-vmtop.md) ----
// The hypervisor's 32-byte header, then the record its kernel put, which
// the hypervisor checked and cleaned (names printable, NUL-ended), read
// byte by byte: the same at either word
enum { TK_HDR = 32, TK_BUF = 32 + 24576, TK_TRIES = 15 };
static char tk_buf[TK_BUF];
static int tk16(char *p) { return (p[0] & 255) | (p[1] & 255) << 8; }
// (an i32: its sign at 64 bits too)
static int tk32(char *p) { int v; v = tk16(p) | tk16(p + 2) << 16; if (sizeof(int) > 4 && ((v >> 31) & 1)) v = v - (1 << 31) * 2; return v; }
static long long tk64(char *p) { return (long long)tk16(p) | (long long)tk16(p + 2) << 16 | (long long)tk16(p + 4) << 32 | (long long)tk16(p + 6) << 48; }
// guest ID's (NAME's) tasks: 0, or 1 none reported. The ask wants them, so
// a running guest's kernel puts them within its second: asked again a
// few times meanwhile
static int tasks_show(int id, char *name) {
    int r, k, n, head, entry, st, cpms, tries, secs;
    char *h, *e;
    long long c;
    if (id == 0) { ufprintf(STDERR, "vm: tasks: VM 0's own are top's and ps's\n"); return 1; }
    tries = 0;
    while (1) {
        r = hv(C_TASKS, id, (int)tk_buf, TK_BUF, 0);
        if (r < TK_HDR) { ufprintf(STDERR, "vm: tasks %s: no such machine (%d)\n", name, r); return 1; }
        if (r > TK_HDR || tk32(tk_buf + 8) != S_RUN || ++tries > TK_TRIES) break;
        umsleep(200);
    }
    st = tk32(tk_buf + 8);
    if (r <= TK_HDR) {
        uprintf("vm %d %s: no tasks reported (%s)\n", id, name, st == S_RUN ? "its kernel does not report them" : "not running");
        return 1;
    }
    h = tk_buf + TK_HDR;
    head = tk16(h + 4); entry = tk16(h + 6); n = tk32(h + 8); cpms = tk32(h + 28);
    uprintf("vm %d %s: %d of %d tasks, %d-bit, %d CPUs, as of %d ms ago%s\n", id, name, n, tk32(h + 12), tk32(tk_buf + 12),
            tk32(h + 24), tk32(tk_buf + 24) - tk32(tk_buf + 16), st == S_PAUSE ? ", paused" : "");
    uprintf("  PID  PPID   UID S CPU      KB   CPU-S NAME             COMMAND\n");
    k = 0;
    while (k < n && TK_HDR + head + (k + 1) * entry <= r) {
        e = h + head + k * entry;
        c = tk64(e + 40) + tk64(e + 48);
        secs = cpms > 0 ? (int)(c / ((long long)cpms * 1000)) : 0 - 1;
        uprintf("%5d %5d %5d %c %3d %7d %7d %-16s %s\n", tk32(e), tk32(e + 4), tk32(e + 16), e[12], tk32(e + 24), tk32(e + 28),
                secs, e + 56, e + 72);
        ++k;
    }
    return 0;
}

// a machine's id from its number or its name; -1
static int find(char *s) {
    int id, n;
    char *q;
    if (s[0] >= '0' && s[0] <= '9') return uatoi(s);
    if (!ustrcmp(s, "control")) return 0;
    n = *(long *)R_COUNT;
    id = 1;
    while (id < n) {
        if (hv(C_STATE, id, 0, 0, 0) > 0 && hv(C_INFO, id, (long)info_buf, sizeof info_buf, 0) >= 0) {
            q = info_buf;
            while (*q && ustrncmp(q, "name ", 5)) { while (*q && *q != 10) ++q; if (*q) ++q; }
            if (*q && !ustrncmp(q + 5, s, ustrlen(s)) && (q[5 + ustrlen(s)] == 10 || !q[5 + ustrlen(s)])) return id;
        }
        ++id;
    }
    return 0 - 1;
}

// an address A.B.C.D at P into *IP: past it, or 0
static char *ip_scan(char *p, int *ip) {
    int v, d, k;
    v = 0;
    k = 0;
    while (k < 4) {
        if (*p < '0' || *p > '9') return 0;
        d = 0;
        while (*p >= '0' && *p <= '9') { d = d * 10 + *p - '0'; ++p; }
        if (d > 255) return 0;
        v = (v << 8) | d;
        if (k < 3) { if (*p != '.') return 0; ++p; }
        ++k;
    }
    *ip = v;
    return p;
}

// ---- the networks (vm network; docs/c4pc-network.md, "Networks") ----
// c4pc keeps them until it restarts; /vm/networks.cfg keeps them for good,
// a line each: NAME nat A.B.C.D/N outside|hostonly. vmd (vm autostart) and
// vm up give c4pc the ones it has not got first.
static char ni_buf[4096];
static char nets_cfg[2048];

// c4pc's networks and ports, a line each (C_NETINFO), into ni_buf: 1, or
// 0 (an older c4pc, with no networks)
static int ninfo() { return hv(C_NETINFO, (long)ni_buf, sizeof ni_buf, 0, 0) >= 0; }

// word K (0 the first) of the line at P into OUT (W bytes): 1, or 0
static int word_at(char *p, int k, char *out, int w) {
    int n;
    while (*p == ' ') ++p;
    while (k > 0) {
        while (*p && *p != ' ' && *p != 10) ++p;
        while (*p == ' ') ++p;
        if (!*p || *p == 10) { out[0] = 0; return 0; }
        --k;
    }
    n = 0;
    while (*p && *p != ' ' && *p != 10 && n < w - 1) { out[n] = *p; ++n; ++p; }
    out[n] = 0;
    return n > 0;
}
// the next line after P's, or its end
static char *next_line(char *p) {
    while (*p && *p != 10) ++p;
    if (*p) ++p;
    return p;
}
// the count called NAME on the card line at P ("card e1000 rx R tx T ..."):
// the word after it, into OUT (24 bytes); "0" when there is none
static void card_word(char *p, char *name, char *out) {
    char w[16];
    int k;
    out[0] = '0'; out[1] = 0;
    k = 2;
    while (word_at(p, k, w, 16)) {
        if (!ustrcmp(w, name)) { word_at(p, k + 1, out, 24); return; }
        k = k + 2;
    }
}
// the PC's own card, from C_NETINFO's card line (c4pc's e1000.c, since
// 2026-12-09): what came and went, what it lost -- frames missed with no
// buffer for them, polls that found every buffer full, sends dropped with
// the ring full -- and its resets for a ring that had stopped. Nothing
// when the PC has no card (or c4pc is older)
static void card_say() {
    char *p, a[24], b[24], c[24], d[24], e[24], f[24], g[24], h[24], i[24];
    if (!ninfo()) return;
    p = ni_buf;
    while (*p) {
        if (!ustrncmp(p, "card ", 5)) {
            word_at(p, 1, a, 24);
            card_word(p, "rx", b); card_word(p, "tx", c); card_word(p, "missed", d);
            card_word(p, "ringfull", e); card_word(p, "txfull", f); card_word(p, "resets", g);
            card_word(p, "rxstuck", h); card_word(p, "txstuck", i);
            uprintf("the PC's card (%s): %s frames in, %s out; %s missed, every buffer full %s times, %s sends dropped; %s resets (receiving stopped %s, sending %s)\n",
                    a, b, c, d, e, f, g, h, i);
        }
        p = next_line(p);
    }
}
// ni_buf's line for network NAME ("network I NAME ..."): its start, or 0
static char *net_line(char *name) {
    char *p, w[20];
    p = ni_buf;
    while (*p) {
        if (!ustrncmp(p, "network ", 8) && word_at(p, 2, w, 20) && !ustrcmp(w, name)) return p;
        p = next_line(p);
    }
    return 0;
}
// network NAME's index in c4pc: -1 none such
static int net_index(char *name) {
    char *p, w[8];
    if (!ninfo() || !(p = net_line(name))) return 0 - 1;
    word_at(p, 1, w, 8);
    return uatoi(w);
}
// A.B.C.D/N at S into *BASE, *BITS: 1, or 0
static int cidr_scan(char *s, int *base, int *bits) {
    char *p;
    int b;
    if (!(p = ip_scan(s, base)) || *p != '/') return 0;
    ++p;
    if (*p < '0' || *p > '9') return 0;
    b = 0;
    while (*p >= '0' && *p <= '9') { b = b * 10 + *p - '0'; ++p; }
    *bits = b;
    return !*p;
}
// outside: 1; hostonly (host-only): 0; else -1
static int out_word(char *s) {
    if (!ustrcmp(s, "outside")) return 1;
    if (!ustrcmp(s, "hostonly") || !ustrcmp(s, "host-only")) return 0;
    return 0 - 1;
}
// network NAME (nat, or another: a new one, or the one of that name)
// given c4pc as BASE/BITS, its way out OUTSIDE: its index; -1 a bad name or
// subnet, -2 no room, -3 overlapping another
static int net_define(char *name, int base, int bits, int outside) {
    int idx;
    idx = !ustrcmp(name, "nat") ? 0 : NET_NONE;
    return hv(C_NETDEF, idx | (bits << 8) | (outside << 16), base, idx ? (long)name : 0, 0);
}
static void net_why(char *name, int r) {
    if (r == 0 - 2) ufprintf(STDERR, "vm: network %s: no room (8 networks at most, nat and lan among them)\n", name);
    else if (r == 0 - 3) ufprintf(STDERR, "vm: network %s: its subnet overlaps another network's\n", name);
    else ufprintf(STDERR, "vm: network %s: no -- a name of a-z, 0-9, - and _ (15 at most), and a subnet A.B.C.D/16 to /28 on its boundary (10.3.0.0/24)\n", name);
}
// every network /vm/networks.cfg has, given c4pc unless it has it already as it is
static void nets_load() {
    char *p, nm[20], a[24], o[16], w[24];
    int k, base, bits, outside;
    if ((k = uslurp("/vm/networks.cfg", nets_cfg, sizeof nets_cfg - 1)) <= 0) return;
    nets_cfg[k] = 0;
    if (!ninfo()) return;
    p = nets_cfg;
    while (*p) {
        if (*p != '#' && word_at(p, 0, nm, 20) && word_at(p, 2, a, 24) && cidr_scan(a, &base, &bits)) {
            word_at(p, 3, o, 16);
            outside = out_word(o) != 0;
            k = 1;
            if (net_line(nm)) {
                // as it is already: "network I NAME nat A.B.C.D/N gw G outside|hostonly ..."
                word_at(net_line(nm), 4, w, 24);
                k = ustrcmp(w, a);
                word_at(net_line(nm), 7, w, 24);
                if (!k && (out_word(w) != 0) == outside) k = 0; else k = 1;
            }
            if (k && (k = net_define(nm, base, bits, outside)) < 0) { ufprintf(STDERR, "vm: from /vm/networks.cfg: "); net_why(nm, k); }
            ninfo();
        }
        p = next_line(p);
    }
}
// c4pc's NAT networks into /vm/networks.cfg: 0, or 1 (not written)
static int nets_save() {
    char *p, *q, w[24];
    int fd;
    if (!ninfo()) return 1;
    q = nets_cfg; *q = 0;
    p = ni_buf;
    while (*p) {
        if (!ustrncmp(p, "network ", 8) && word_at(p, 3, w, 24) && !ustrcmp(w, "nat")) {
            word_at(p, 2, w, 24); ustrcat(nets_cfg, w); ustrcat(nets_cfg, " nat ");
            word_at(p, 4, w, 24); ustrcat(nets_cfg, w); ustrcat(nets_cfg, " ");
            word_at(p, 7, w, 24); ustrcat(nets_cfg, w); ustrcat(nets_cfg, "\n");
        }
        p = next_line(p);
    }
    if ((fd = uopen("/vm/networks.cfg", O_WR + O_CREATE + O_TRUNCATE)) < 0) {
        ufprintf(STDERR, "vm: /vm/networks.cfg not written (no /vm?): c4pc has the networks until it restarts\n");
        return 1;
    }
    write(fd, nets_cfg, ustrlen(nets_cfg));
    uclose(fd);
    return 0;
}
// S, then spaces to W columns
static void col(char *s, int w) {
    int n;
    uprintf("%s", s);
    n = ustrlen(s);
    while (n < w) { uprintf(" "); ++n; }
}
// the machines on network IDX (a word: its index, or none), from ni_buf's port lines
static void members(char *idx) {
    char *p, w[40];
    int any;
    p = ni_buf; any = 0;
    while (*p) {
        if (!ustrncmp(p, "port ", 5) && word_at(p, 4, w, 40) && !ustrcmp(w, idx)) {
            word_at(p, 2, w, 40);
            uprintf("%s%s", any ? " " : "", w);
            word_at(p, 7, w, 40);
            if (!ustrcmp(w, "down")) uprintf("(off)");
            any = 1;
        }
        p = next_line(p);
    }
    if (!any) uprintf("-");
}
// vm network: each network, its subnet, gateway, way out and machines
static int nets_list() {
    char *p, i[8], nm[20], kind[12], a[24], g[24], o[16];
    uprintf("NETWORK   KIND     SUBNET            GATEWAY          WAY OUT    MACHINES\n");
    p = ni_buf;
    while (*p) {
        if (!ustrncmp(p, "network ", 8)) {
            word_at(p, 1, i, 8); word_at(p, 2, nm, 20); word_at(p, 3, kind, 12);
            col(nm, 10);
            if (!ustrcmp(kind, "nat")) {
                word_at(p, 4, a, 24); word_at(p, 6, g, 24); word_at(p, 7, o, 16);
                col("nat", 9); col(a, 18); col(g, 17); col(!ustrcmp(o, "outside") ? "outside" : "host-only", 11);
            } else {
                word_at(p, 5, o, 16);
                col("bridged", 9); col("the PC's LAN", 18); col("its own", 17); col(!ustrcmp(o, "yes") ? "the card" : "no card", 11);
            }
            members(i);
            uprintf("\n");
        }
        p = next_line(p);
    }
    p = ni_buf; o[0] = 0;
    while (*p) { if (!ustrncmp(p, "port ", 5) && word_at(p, 4, a, 24) && !ustrcmp(a, "none")) o[0] = 1; p = next_line(p); }
    if (o[0]) { col("(none)", 10); col("unplugged", 56); members("none"); uprintf("\n"); }
    card_say();
    return 0;
}
// the vm.cfg of each machine in /vm whose net line names network NAME, said
static void nets_users(char *name) {
    char mn[64], v[128], w[24];
    int i, k;
    i = 0;
    while (ureaddir("/vm", i, mn) >= 0) {
        upathjoin(path_buf, 256, "/vm", mn);
        upathjoin(path_buf, 256, path_buf, "vm.cfg");
        if ((k = uslurp(path_buf, cfg, sizeof cfg - 1)) > 0) {
            cfg[k] = 0;
            if (cfg_get("net", v, 128) && word_at(v, 0, w, 24) && !ustrcmp(w, name))
                uprintf("vm: %s's vm.cfg still says net %s: it starts unplugged until vm net %s NETWORK\n", mn, name, mn);
        }
        ++i;
    }
}
// a machine's port on the switch from SPEC: a network's name -- "nat"
// (inside, the default), "none" (unplugged), "lan" or "bridge" (the PC's
// LAN, its address by DHCP, or "lan A.B.C.D/N[,GW[,DNS]]" given), or one
// of vm network's. 0; -1 the hypervisor said no (no card of the PC's);
// -2 SPEC is not one; -3 no such network
static int net_apply(int id, char *spec) {
    char *p, w[20];
    int ip, bits, gw, dns, k, seg;
    ip = 0; bits = 0; gw = 0; dns = 0;
    k = 0;
    while (spec[k] && spec[k] != ' ' && k < 19) { w[k] = spec[k]; ++k; }
    w[k] = 0;
    p = spec + k;
    while (*p == ' ') ++p;
    if (!ustrcmp(w, "none")) return *p ? 0 - 2 : hv(C_NETMODE, id | (NET_NONE << 8), 0, 0, 0) < 0 ? 0 - 1 : 0;
    if (ustrcmp(w, "bridge") && ustrcmp(w, "lan")) {
        if (*p) return 0 - 2;
        seg = !ustrcmp(w, "nat") ? 0 : net_index(w);
        if (seg < 0) return 0 - 3;
        return hv(C_NETMODE, id | (seg << 8), 0, 0, 0) < 0 ? 0 - 1 : 0;
    }
    if (*p) {
        bits = 24;
        if (!(p = ip_scan(p, &ip))) return 0 - 2;
        if (*p == '/') { ++p; bits = 0; while (*p >= '0' && *p <= '9') { bits = bits * 10 + *p - '0'; ++p; } }
        if (bits < 8 || bits > 30) return 0 - 2;
        if (*p == ',') { if (!(p = ip_scan(p + 1, &gw))) return 0 - 2; }
        if (*p == ',') { if (!(p = ip_scan(p + 1, &dns))) return 0 - 2; }
        if (*p) return 0 - 2;
    }
    return hv(C_NETMODE, id | 256 | (bits << 16), ip, gw, dns) < 0 ? 0 - 1 : 0;
}

// the machine NAME's vm.cfg made and started: 0, or 1
// the forwards vm.cfg keeps ("forward tcp|udp PORT PORT2", vm forward
// ... --keep), in the text at CFG, made again to machine ID: the router's
// forward of PORT taken away first, as it may still go to the address the
// machine had before (another slot, at another boot), and then given to ID
static void fwd_kept(int id, char *name) {
    char *p, w[8];
    int k, proto, port, to;
    p = cfg;
    while (*p) {
        while (*p == ' ' || *p == 9) ++p;
        if (!ustrncmp(p, "forward ", 8)) {
            p = p + 8;
            k = 0; while (*p && *p != ' ' && *p != 10 && k < 7) { w[k] = *p; ++k; ++p; }
            w[k] = 0;
            proto = !ustrcmp(w, "tcp") ? 6 : !ustrcmp(w, "udp") ? 17 : 0;
            while (*p == ' ') ++p;
            port = 0; while (*p >= '0' && *p <= '9') { port = port * 10 + *p - '0'; ++p; }
            while (*p == ' ') ++p;
            to = 0; while (*p >= '0' && *p <= '9') { to = to * 10 + *p - '0'; ++p; }
            if (proto && port > 0 && port < 65536 && to > 0 && to < 65536) {
                hv(C_FORWARD, proto + 256, port, 0, 0);
                if (hv(C_FORWARD, proto, port, id, to) < 0) ufprintf(STDERR, "vm: %s: its kept forward of %s %d was not made (vm forward says why it can be refused)\n", name, w, port);
                else uprintf("vm: %s: %s %d forwarded to its port %d (kept)\n", name, w, port, to);
            }
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
}

static int up(char *name) {
    char kernel[128], boot[128], mb[16], disk[128], cd[128], v[16], *img, *tar, *av[3];
    int ilen, tlen, id, k, n, sectors;
    long *t;
    int mmu, cpus;
    long *bt;
    int bn, bsec, st, hostk, hostb, hk;
    upathjoin(path_buf, 256, "/vm", name);
    upathjoin(path_buf, 256, path_buf, "vm.cfg");
    if ((k = uslurp(path_buf, cfg, sizeof cfg - 1)) <= 0) { ufprintf(STDERR, "vm: no %s\n", path_buf); return 1; }
    cfg[k] = 0;
    // made already: running, it is left alone; halted, it is taken out and
    // made again from its files (what it was made with may be gone stale)
    if ((id = find(name)) > 0) {
        st = hv(C_STATE, id, 0, 0, 0);
        if (st == S_RUN || st == S_PAUSE) { ufprintf(STDERR, "vm: %s is %s (vm stop %s, then vm up)\n", name, st == S_RUN ? "running" : "paused", name); return 1; }
        if (!cfg_get("disk", disk, 128)) disk[0] = 0;
        if (sp_stop(id, name, disk)) { ufprintf(STDERR, "vm: %s: what it wrote is not all on VM 0's disk yet: try again\n", name); return 1; }
        // its home drive's files kept first (its helper may have stopped already)
        home_stop(name);
        if (home_path(name, cd) && hv(C_HOMEGEN, id, 0, 0, 0) >= 0 && home_save(id, cd)) { ufprintf(STDERR, "vm: %s: its home drive could not be written to %s: not made again\n", name, cd); return 1; }
        if (hv(C_DELETE, id, 0, 0, 0) < 0) { ufprintf(STDERR, "vm: %s could not be taken out of the hypervisor\n", name); return 1; }
        uprintf("vm: %s made again from its files\n", name);
    }
    if (!cfg_get("kernel", kernel, 128)) ustrcpy(kernel, "/boot/c4ix32.c4r");
    // its kernel on the C4PC disc, not mounted yet: mount cdrom
    if (!ustrncmp(kernel, "/mnt/cdrom/", 11) && file_size(kernel) <= 0) {
        av[0] = "mount"; av[1] = "cdrom"; av[2] = 0;
        if ((k = spawn("/bin/mount", 2, av)) >= 0) uwait(k);
    }
    if (!cfg_get("boot", boot, 128)) ustrcpy(boot, "-");
    if (!cfg_get("mb", mb, 16)) ustrcpy(mb, "256");
    mmu = !cfg_get("mmu", v, 16) || ustrcmp(v, "no") ? 1 : 2;
    cpus = cfg_get("cpus", v, 16) ? uatoi(v) : 1;
    if (!cfg_get("args", args_buf, ARGW)) ustrcpy(args_buf, "--desktop --no-top");
    // a system's file in /vm/images not there yet: copied from the disc now
    if (!ustrncmp(kernel, "/vm/images/", 11) && file_size(kernel) <= 0 && is_image(kernel + 11) && images_for(kernel + 11)) return 1;
    if (!ustrncmp(boot, "/vm/images/", 11) && file_size(boot) <= 0 && is_image(boot + 11) && images_for(boot + 11)) return 1;
    // the host's system (kernel host:SYSTEM, boot host:SYSTEM): nothing read here
    hostk = !ustrncmp(kernel, "host:", 5);
    hostb = !ustrncmp(boot, "host:", 5);
    if ((hostk || hostb) && !host_images() && !(or1k_kernel(kernel) && host_or1k())) { ufprintf(STDERR, "vm: %s: %s is the host's, and this hypervisor has no systems of its own\n", name, hostk ? kernel : boot); return 1; }
    img = 0; ilen = 0;
    if (!hostk && !(img = read_whole(kernel, &ilen))) return 1;
    // a kernel of a word this hypervisor does not run (its header's byte 4)
    if (img && ilen > 4 && (img[4] == 32 || img[4] == 64) && !(hv_words() & word_bit(img[4]))) {
        ufprintf(STDERR, "vm: %s: its kernel %s is of %d-bit words, and this hypervisor runs %d-bit machines (c4pcw64.elf's runs both)\n", name, kernel, img[4], hv_bits());
        return 1;
    }
    // its boot archive (C4IX's is 90 MB): where its file lies on a disk, the
    // hypervisor reads it from there itself (C_BOOTMAP, below), synced
    // first; a file on no disk (a CD's) is read here and copied, as every
    // one was before. The copy out of VM 0's memory left a guest made at
    // VM 0's boot an archive with no manifest (2026-12-06)
    tar = 0; tlen = 0; bt = 0; bn = 0;
    if (ustrcmp(boot, "-") && !hostb) {
        ksys(SYS_SYNC, 0, 0, 0);
        map_quiet = 1;
        bt = (tlen = file_size(boot)) > 0 ? extents(boot, &bn, &bsec) : 0;
        map_quiet = 0;
        if (!bt && !(tar = read_whole(boot, &tlen))) return 1;
    }
    // a host's kernel needs one (its boot archive host: too, or its own file's)
    id = vm_new(name, uatoi(mb), mmu, cpus, args_buf, hostk ? kernel + 5 : 0, hostb ? boot + 5 : 0, hostk || hostb, img, ilen, tar, bt ? 0 : tlen);
    if (id == 0 - 4) { ufprintf(STDERR, "vm: %s: the host has no system %s\n", name, hostk ? kernel : boot); return 1; }
    if (id < 0) { ufprintf(STDERR, "vm: %s was not made (%d: no free slot, or no memory for its files)\n", name, id); return 1; }
    // Linux on OpenRISC: its files from /vm/images/or1k, where vm images put them, else the CD's
    if (or1k_kernel(kernel) && !host_images() && or1k_map(id, has_text(args_buf, "fs=base") ? "base" : "full") < 0) { hv(C_DELETE, id, 0, 0, 0); return 1; }
    // the hypervisor refuses what is not a tar: synced and mapped again and
    // asked again; then read here and copied, the machine made again with it
    if (bt && hv(C_BOOTMAP, id, (long)bt, bn, tlen) < 0) {
        ksys(SYS_SYNC, 0, 0, 0);
        if (!(bt = extents(boot, &bn, &bsec)) || hv(C_BOOTMAP, id, (long)bt, bn, tlen) < 0) {
            uprintf("vm: %s: its boot archive %s did not read whole from the disk: read here instead\n", name, boot);
            hv(C_DELETE, id, 0, 0, 0);
            if (!(tar = read_whole(boot, &tlen))) return 1;
            if ((id = vm_new(name, uatoi(mb), mmu, cpus, args_buf, hostk ? kernel + 5 : 0, hostb ? boot + 5 : 0, hostk || hostb, img, ilen, tar, tlen)) < 0) { ufprintf(STDERR, "vm: %s was not made (%d: no free slot, or no memory for its files)\n", name, id); return 1; }
        }
    }
    if (cfg_get("disk", disk, 128)) {
        if (!(t = extents(disk, &n, &sectors)) || hv(C_DISK, id, (long)t, n, sectors) < 0) { ufprintf(STDERR, "vm: %s: its disk %s was not given\n", name, disk); hv(C_DELETE, id, 0, 0, 0); return 1; }
        sp_start(id, name, disk, t, n, sectors);
    }
    // its swap: an image of its own (the guest's MMU puts pages out there)
    if (cfg_get("swap", disk, 128) && disk[0] && ustrcmp(disk, "none")) {
        if (!(t = extents(disk, &n, &sectors)) || hv(C_SWAP, id, (long)t, n, sectors) < 0) { ufprintf(STDERR, "vm: %s: its swap %s was not given\n", name, disk); hv(C_DELETE, id, 0, 0, 0); return 1; }
    }
    if (cfg_get("cdrom", cd, 128)) {
        if (!ustrcmp(cd, "pc")) {
            // VM 0's CD drive: none, and the machine starts without a CD
            if (hv(C_CDROM, id, 0, 0, 0) < 0) uprintf("vm: %s: no CD drive here, so no CD\n", name);
        } else {
            k = (t = extents(cd, &n, &sectors)) ? hv(C_CDROM, id, (long)t, n, sectors) : 0 - 1;
            if (k < 0) { ufprintf(STDERR, "vm: %s: its CD %s was not given\n", name, cd); hv(C_DELETE, id, 0, 0, 0); return 1; }
        }
    }
    // its port on the switch (vm net): inside (nat) unless vm.cfg's net line says another network
    if (cfg_get("net", cd, 128)) {
        nets_load();
        if ((k = net_apply(id, cd)) == 0 - 3) {
            uprintf("vm: %s: no network %s (vm network add makes one): unplugged\n", name, cd);
            hv(C_NETMODE, id | (NET_NONE << 8), 0, 0, 0);
        } else if (k < 0) uprintf("vm: %s: net %s not taken (no card of the PC's?): inside, behind the router\n", name, cd);
    }
    // a C4DOS machine's home drive, B: (home_path: /vm/NAME/home.tar)
    hk = home_path(name, cd);
    if (hk && home_give(id, name, cd)) { hv(C_DELETE, id, 0, 0, 0); return 1; }
    if (hv(C_START, id, 0, 0, 0) < 0) { ufprintf(STDERR, "vm: %s did not start: not memory enough for its %s MB now; the rest runs on (vm trace says why)\n", name, mb); hv(C_DELETE, id, 0, 0, 0); return 1; }
    uprintf("vm %d: %s up, %s MB%s%s\n", id, name, mb, cfg_get("disk", disk, 128) ? ", hd0 " : "", cfg_get("disk", disk, 128) ? disk : "");
    fwd_kept(id, name);
    if (hk && hv(C_HOMEGEN, id, 0, 0, 0) >= 0) { home_stop(name); home_spawn(name); }
    return 0;
}

// every /vm/NAME/vm.cfg that says "autostart yes", up: in their "order N"
// (1 first), those that say none after them, each lot by name. The order
// they are made in is the order of their slots, so of their ids and their
// addresses inside (10.4.0.ID+1): the directory's own order, which ext2
// does not keep alphabetical, was the order before (2026-12-27, Cyron)
enum { AUTO_MAX = 64, AUTO_NONE = 1000000 };
static char auto_name[AUTO_MAX][32];
static int auto_ord[AUTO_MAX];
static int autostart() {
    char name[64], v[16];
    int i, k, n, j, o, bad;
    i = 0; bad = 0; n = 0;
    // the networks first, for the machines that are on them
    if (ninfo()) nets_load();
    while (ureaddir("/vm", i, name) >= 0) {
        ++i;
        upathjoin(path_buf, 256, "/vm", name);
        upathjoin(path_buf, 256, path_buf, "vm.cfg");
        if (ustrlen(name) > 31 || (k = uslurp(path_buf, cfg, sizeof cfg - 1)) <= 0) continue;
        cfg[k] = 0;
        if (!cfg_get("autostart", v, 16) || ustrcmp(v, "yes")) continue;
        if (n == AUTO_MAX) { ufprintf(STDERR, "vm: more than %d machines say autostart: %s not started\n", AUTO_MAX, name); bad = bad + 1; continue; }
        o = cfg_get("order", v, 16) && uatoi(v) > 0 ? uatoi(v) : AUTO_NONE;
        // kept in order as they come: by order, then by name
        j = n;
        while (j > 0 && (auto_ord[j - 1] > o || (auto_ord[j - 1] == o && ustrcmp(auto_name[j - 1], name) > 0))) {
            ustrcpy(auto_name[j], auto_name[j - 1]); auto_ord[j] = auto_ord[j - 1]; --j;
        }
        ustrcpy(auto_name[j], name); auto_ord[j] = o;
        ++n;
    }
    j = 0;
    while (j < n) { bad = bad + up(auto_name[j]); ++j; }
    return bad ? 1 : 0;
}

// vm order NAME N|-: its vm.cfg's order line (1-999), or none
static int order_set(char *name, char *n) {
    int k;
    k = uatoi(n);
    if (ustrcmp(n, "-") && (k < 1 || k > 999)) { ufprintf(STDERR, "vm: order %s: a number 1-999, or - for none\n", n); return 1; }
    if (cfg_put(name, "order", ustrcmp(n, "-") ? n : 0)) { ufprintf(STDERR, "vm: no /vm/%s/vm.cfg\n", name); return 1; }
    if (ustrcmp(n, "-")) uprintf("vm: %s starts at boot in order %d (vm autostart, vmd)\n", name, k);
    else uprintf("vm: %s has no order: it starts after those that do, by name\n", name);
    return 0;
}

// c4pc's boot disc: where it is mounted, mounted at /mnt/c4pc now if it is
// in a drive (the CD whose label is C4PC: N:.c4pc-drive); 0 if it is not
static char *disc() {
    char name[16], *av[4], *p;
    int n, k, id;
    if (file_size("/mnt/c4pc/boot/c4ix32.c4r") > 0) return "/mnt/c4pc";
    if (file_size("/mnt/cdrom/boot/c4ix32.c4r") > 0) return "/mnt/cdrom";
    n = *(long *)DISK_COUNT;
    k = 2;
    while (k < n && k < 10) {
        name[0] = '0' + k; name[1] = ':'; ustrcpy(name + 2, ".c4pc-drive");
        if (uslurp(name, text, sizeof text - 1) >= 0) {
            p = text;
            while (*p) {
                if (!ustrncmp(p, "label C4PC", 10) && (p[10] == 10 || p[10] == 13 || !p[10])) {
                    name[0] = '0' + k; name[1] = 0;
                    umkdir("/mnt");
                    av[0] = "mount"; av[1] = name; av[2] = "/mnt/c4pc"; av[3] = 0;
                    if ((id = spawn("/bin/mount", 3, av)) < 0 || uwait(id) != 0) return 0;
                    return file_size("/mnt/c4pc/boot/c4ix32.c4r") > 0 ? "/mnt/c4pc" : 0;
                }
                while (*p && *p != 10) ++p; if (*p) ++p;
            }
        }
        ++k;
    }
    return 0;
}

// FROM copied to TO, a MB at a time: 0, or 1
static int copy_file(char *from, char *to) {
    int in, out, k, done, size, part;
    // in MB and the bytes of the MB under way: a file past 2 GB has more
    // bytes than an int holds
    size = (file_sectors(from) + 2047) / 2048;
    part = 0;
    if ((in = uopen(from, O_RD)) < 0) { ufprintf(STDERR, "vm: cannot read %s\n", from); return 1; }
    if ((out = uopen(to, O_WR + O_CREATE + O_TRUNCATE)) < 0) { uclose(in); ufprintf(STDERR, "vm: cannot make %s\n", to); return 1; }
    done = 0;
    while ((k = uread(in, zeros, CHUNK)) > 0) {
        if (write(out, zeros, k) != k) { uclose(in); uclose(out); ufprintf(STDERR, "vm: %s: a write failed (the disk full?)\n", to); return 1; }
        part = part + k;
        while (part >= 1048576) {
            part = part - 1048576;
            ++done;
            if (size > 8 && done % 8 == 0) uprintf("vm:   %s: %d of %d MB\n", to, done, size);
        }
    }
    uclose(in);
    if (uclose(out) < 0 || k < 0) { ufprintf(STDERR, "vm: %s was not copied whole\n", to); return 1; }
    return 0;
}

// the word of the machines this hypervisor runs: its control's own (one
// engine word a hypervisor: c4pc.elf and c4pc64.elf 32, c4pcw64.elf 64;
// libjs's, the host's, 32)
static int hv_bits() { return sizeof(long) == 8 ? 64 : 32; }
// ... and every word it runs, a bit each: 1 the 32-bit, 2 the 64-bit (HOST's
// "words" line: c4pcw64.elf's hypervisor runs both, plan-mixedword; a
// hypervisor before it says none, and runs its control's word alone)
static int hv_wmask = 0;
static int hv_words() {
    char *v;
    if (hv_wmask) return hv_wmask;
    if ((v = host_line("words"))) {
        if (has_text(v, "32")) hv_wmask = hv_wmask | 1;
        if (has_text(v, "64")) hv_wmask = hv_wmask | 2;
    }
    if (!hv_wmask) hv_wmask = hv_bits() == 64 ? 2 : 1;
    return hv_wmask;
}
static int word_bit(int bits) { return bits == 64 ? 2 : 1; }
// the word of a system's file in /vm/images (its img_bits), or 0
static int img_word(char *name);
// the word of a machine whose vm.cfg names KERNEL: its own file's, else by
// its name (c4ix32.c4r, c4ke64.c4r ...), else this hypervisor's
static int kernel_bits(char *kernel) {
    if (has_text(kernel, "64.c4r")) return 64;
    if (has_text(kernel, "32.c4r")) return 32;
    return hv_bits();
}

// SYS's own boot archive in /vm/images at word BITS, into OUT (C4IX's for
// a system not known)
static void sys_archive(char *sys, int bits, char *out) {
    int s;
    s = 0;
    while (s < N_SYS && ustrcmp(sys, sys_name[s])) ++s;
    if (s == N_SYS || s == SYS_OR1K) s = 0;
    ustrcpy(out, "/vm/images/");
    ustrcat(out, bits == 64 ? sys_boot64[s] : sys_boot[s]);
}

// the systems' files of the words in MASK (word_bit's) into DIR
// (/vm/images) from the C4PC disc, each that is not there with its size
// already: 0, or 1. vm images is this hypervisor's word's (c4si's, onto a
// disk, too), --all-words every word it runs
static int vm_images_w(char *dir, int mask) {
    char *src, to[160];
    int k, bad;
    if (!(src = disc())) {
        ufprintf(STDERR, "vm: the C4PC disc is not in a drive: its systems are copied from it to %s once\n", dir);
        ufprintf(STDERR, "vm: (put the ISO in the PC's CD drive, then vm images)\n");
        return 1;
    }
    // DIR and the directories it is in
    k = 1;
    while (dir[k]) { if (dir[k] == '/') { ustrcpy(to, dir); to[k] = 0; umkdir(to); } ++k; }
    umkdir(dir);
    bad = 0; k = 0;
    while (k < N_IMG) {
        if (!(mask & word_bit(img_bits[k]))) { ++k; continue; }
        upathjoin(from_buf, 256, src, img_disc[k]);
        upathjoin(to, 160, dir, img_name[k]);
        if (file_size(from_buf) <= 0) { ufprintf(STDERR, "vm: %s is not on the disc (an older C4PC disc?)\n", from_buf); bad = 1; }
        else if (file_size(to) != file_size(from_buf)) {
            uprintf("vm: %s (%d MB)\n", to, (file_size(from_buf) + 1048575) / 1048576);
            bad = bad + copy_file(from_buf, to);
        }
        ++k;
    }
    bad = bad + or1k_images(src, dir);
    ksys(SYS_SYNC, 0, 0, 0);
    if (!bad) uprintf("vm: the systems are in %s\n", dir);
    return bad ? 1 : 0;
}
int vm_images(char *dir) { return vm_images_w(dir, word_bit(hv_bits())); }
static int images() { return vm_images("/vm/images"); }
static int up(char *name);
static int create(char *name, int mb, int dmb, char *system, int cpus, int autostart, char *net, int bits);
static int find(char *s);
// the desktop's Games icon (plan-mixedword X6): machine games, a 32-bit
// C4IX at its desktop with the games (its archive, the disc's 32-bit disk,
// has them: Doom, Quake, the puzzles...), which are 32-bit; with DOS,
// machine games-dos, the 32-bit C4DOS (grin and the games in \GAMES), as
// games was before 2026-12-27 (the person expected C4IX's desktop). Made
// the first time, started (or resumed) if it is not running, and shown in
// Machines' view with the keys (VIEWREQ, which Machines takes at its next
// second). No disk of its own: it runs from its archive, as the CD's
// desktop does
enum { GAMES_MB = 384 };
static int games(int dos) {
    char *name, cfgp[40];
    int id, st;
    name = dos ? "games-dos" : "games";
    if (!(hv_words() & 1)) { ufprintf(STDERR, "vm: games: this hypervisor runs no 32-bit machines, and the games are 32-bit\n"); return 1; }
    ustrcpy(cfgp, "/vm/"); ustrcat(cfgp, name); ustrcat(cfgp, "/vm.cfg");
    if (file_size(cfgp) <= 0 && create(name, dos ? 0 : GAMES_MB, 0, dos ? "c4dos" : "c4ix", 1, 0, 0, 32)) return 1;
    st = (id = find(name)) >= 0 ? hv(C_STATE, id, 0, 0, 0) : 0 - 1;
    if (st == S_PAUSE) hv(C_RESUME, id, 0, 0, 0);
    else if (st != S_RUN && up(name)) return 1;
    hv(C_VIEWREQ, (long)name, 1, 0, 0);
    uprintf("vm: %s: Machines shows it\n", name);
    return 0;
}
// /vm/images' systems of the word of its file NAME, which a machine wants
static int images_for(char *name) { return vm_images_w("/vm/images", word_bit(img_word(name) ? img_word(name) : hv_bits())); }
// Linux on OpenRISC's files (the disc's /boot/or1k), for c4pc's hypervisor
static char *or1k_files[6] = { "vmlinux.gz", "base.idx", "base.blob", "full.idx", "full.blob", "NOTICE" };
// ... into DIR/or1k (vm images, c4si), each not there with its size: 0, or 1
static int or1k_images(char *src, char *dir) {
    char to[160], d[160];
    int k, bad;
    upathjoin(from_buf, 256, src, "boot/or1k/vmlinux.gz");
    if (file_size(from_buf) <= 0) return 0;        // a disc without them: nothing to copy
    upathjoin(d, 160, dir, "or1k");
    umkdir(d);
    bad = 0;
    for (k = 0; k < 6; ++k) {
        upathjoin(from_buf, 256, src, "boot/or1k");
        ustrcat(from_buf, "/"); ustrcat(from_buf, or1k_files[k]);
        upathjoin(to, 160, d, or1k_files[k]);
        if (file_size(from_buf) > 0 && file_size(to) != file_size(from_buf)) {
            uprintf("vm: %s (%d MB)\n", to, (file_size(from_buf) + 1048575) / 1048576);
            bad = bad + copy_file(from_buf, to);
        }
    }
    return bad ? 1 : 0;
}
// a machine of Linux on OpenRISC (ID, its set SET): the copy in
// /vm/images/or1k given to the hypervisor by its extents (C_OR1KMAP: 0 the
// kernel, 1 the index, 2 the blob), so it reads it from the disk, not the
// CD. 0 none there (the CD's, then), 1 given, -1 not
static int or1k_map(int id, char *set) {
    char p[96], nm[24];
    int k;
    long *t;
    int n, sectors;
    if (file_size("/vm/images/or1k/vmlinux.gz") <= 0) return 0;
    ksys(SYS_SYNC, 0, 0, 0);
    for (k = 0; k < 3; ++k) {
        if (k == 0) ustrcpy(nm, "vmlinux.gz");
        else { ustrcpy(nm, set); ustrcat(nm, k == 1 ? ".idx" : ".blob"); }
        upathjoin(p, 96, "/vm/images/or1k", nm);
        if (!(t = extents(p, &n, &sectors)) || hv(C_OR1KMAP, id | (k << 8), (long)t, n, file_size(p)) < 0) {
            ufprintf(STDERR, "vm: %s was not given to the hypervisor\n", p);
            return 0 - 1;
        }
    }
    return 1;
}
// is NAME one of /vm/images' files (one the disc has)
static int is_image(char *name) {
    int k;
    k = 0;
    while (k < N_IMG) { if (!ustrcmp(name, img_name[k])) return 1; ++k; }
    return 0;
}
static int img_word(char *name) {
    int k;
    k = 0;
    while (k < N_IMG) { if (!ustrcmp(name, img_name[k])) return img_bits[k]; ++k; }
    return 0;
}

// a new machine's name: letters, digits, - and _, 23 at most, not starting
// with a digit (vm reads that as a machine's number), not images or control
static int new_name_ok(char *s) {
    int k;
    if (s[0] >= '0' && s[0] <= '9') return 0;
    k = 0;
    while (s[k]) {
        if (!((s[k] >= 'a' && s[k] <= 'z') || (s[k] >= 'A' && s[k] <= 'Z') || (s[k] >= '0' && s[k] <= '9') || s[k] == '-' || s[k] == '_')) return 0;
        ++k;
    }
    return k > 0 && k < 24 && ustrcmp(s, "images") && ustrcmp(s, "control");
}
// DIR (/vm/NAME, made by create_dir) and the files put in it, gone again
static void create_undo(char *dir) {
    char f[64], p[160];
    int n;
    n = 0;
    while (ureaddir(dir, 0, f) >= 0 && n < 100) { upathjoin(p, 160, dir, f); if (uunlink(p) < 0) break; ++n; }
    uunlink(dir);
}

// /vm/NAME: its disk image and a vm.cfg for SYSTEM (c4ix if 0), or for
// C4IX's desktop with the ISO file SYSTEM as its CD; on network NET (0: nat);
// a machine of BITS (32 or 64; 0: the hypervisor's own)
static int create_full;                // vm create's --full: a preallocated image
static int create(char *name, int mb, int dmb, char *system, int cpus, int autostart, char *net, int bits) {
    int fd, s, k;
    char disk[128], dir[96], *iso, *kern, *boot, *label;
    s = 0; iso = 0;
    if (!bits) bits = hv_bits();
    if (!(hv_words() & word_bit(bits))) {
        if (bits == 64) ufprintf(STDERR, "vm: bits=64: this hypervisor runs 32-bit machines; a 64-bit one needs the 64-bit hypervisor (GRUB's \"64-bit hypervisor\" entries, c4pcw64.elf)\n");
        else ufprintf(STDERR, "vm: bits=32: this hypervisor runs 64-bit machines alone; c4pcw64.elf's newer one runs 32-bit ones too, and c4pc.elf's and c4pc64.elf's do\n");
        return 1;
    }
    if (!new_name_ok(name)) { ufprintf(STDERR, "vm: %s: a name is letters, digits, - and _, 23 at most, not starting with a digit\n", name); return 1; }
    if (net && there() && ustrcmp(net, "nat") && ustrcmp(net, "lan") && ustrcmp(net, "bridge") && ustrcmp(net, "none")) {
        nets_load();
        if (net_index(net) < 0) { ufprintf(STDERR, "vm: no network %s (vm network lists them; vm network add makes one)\n", net); return 1; }
    }
    if (system) {
        while (s < N_SYS && ustrcmp(system, sys_name[s])) ++s;
        if (s == N_SYS) {
            if (file_size(system) <= 0) {
                ufprintf(STDERR, "vm: %s is not a system (c4ix, c4ix-text, c4ke, c4dos, linux-openrisc1000) or an ISO file\n", system);
                return 1;
            }
            iso = system; s = 0;
        }
    }
    kern = bits == 64 ? sys_kernel64[s] : sys_kernel[s];
    boot = bits == 64 ? sys_boot64[s] : sys_boot[s];
    label = bits == 64 ? sys_label64[s] : sys_label[s];
    if (mb <= 0) mb = sys_mb[s];
    // DISK_MB not said (-1): C4IX's disk, 2048 MB, sparse where this
    // hypervisor holds a sparse disk's writes (it costs VM 0's disk only
    // what the guest writes), HOST's diskcap at most; else none, as
    // before. 0 said: none
    // (the browser's: HOST's diskcap, 2047, as its kernel keeps a file under 2 GB)
    if (dmb < 0) {
        dmb = s < 2 && sparse_ok() ? DEF_DISK_MB : 0;
        if (dmb > 0 && (k = disk_cap()) > 0 && dmb > k) dmb = k;
    }
    // Linux on OpenRISC 1000: the hypervisor's own (libjs's, or c4pc's from
    // its CD), its files in memory (no disk of its own), one CPU
    if (s == SYS_OR1K) {
        if (!host_or1k()) { ufprintf(STDERR, "vm: %s: this hypervisor does not run it (libjs's does, and c4pc's with the C4PC disc in a drive)\n", sys_name[s]); return 1; }
        // its /home (plan B, B7): a disk of its own on c4pc's hypervisor,
        // DISK_MB of it (OR1K_HOME_MB when 0); libjs's keeps none
        if (host_images() && dmb > 0) { uprintf("vm: %s has no disk of its own on this hypervisor (its files are the host's, kept in memory): none made\n", sys_name[s]); dmb = 0; }
        else if (!host_images() && dmb <= 0) dmb = OR1K_HOME_MB;
        cpus = 1;
    }
    // the name, taken: none of the hypervisor's machines has it, and
    // /vm/NAME is made here or not at all -- the kernel's mkdir fails on one
    // there already, so of two vm creates of one name at once only one gets it
    if (there() && find(name) > 0) { ufprintf(STDERR, "vm: there is a machine %s already (vm lists them): choose another name\n", name); return 1; }
    umkdir("/vm");
    upathjoin(dir, 96, "/vm", name);
    if (umkdir(dir) < 0) {
        ufprintf(STDERR, "vm: there is a machine %s already (%s is there; vm delete %s removes it): choose another name\n", name, dir, name);
        return 1;
    }
    // its system's files, from the disc if they are not here yet (none: the host's)
    if (!host_images() && s != SYS_OR1K) {
        // (the systems of the machine's word: a 32-bit one's on the 64-bit
        // hypervisor the first time one is made)
        upathjoin(from_buf, 256, "/vm/images", kern);
        if (file_size(from_buf) <= 0 && images_for(kern)) { create_undo(dir); return 1; }
        upathjoin(from_buf, 256, "/vm/images", boot);
        if (file_size(from_buf) <= 0 && images_for(boot)) { create_undo(dir); return 1; }
    }
    upathjoin(disk, 128, dir, s == SYS_OR1K ? "home.img" : "disk0.img");
    // sparse (plan-2gb A5) unless --full, or this hypervisor cannot hold a
    // sparse disk's writes; a kernel without SYS_FTRUNC64: preallocated
    if (dmb > 0) {
        k = !create_full && sparse_ok() ? mksparse(disk, dmb) : 2;   // a Linux guest's /home too (plan or1k-sparse P2)
        if (k == 1 || (k == 2 && mkdisk(disk, dmb))) { create_undo(dir); return 1; }
    }
    upathjoin(path_buf, 256, dir, "vm.cfg");
    if ((fd = uopen(path_buf, O_WR + O_CREATE + O_TRUNCATE)) < 0) { ufprintf(STDERR, "vm: cannot write %s\n", path_buf); create_undo(dir); return 1; }
    ufprintf(fd, "# %s: %s. vm up %s starts it (docs/c4pc-hypervisor.md)\n", name, label, name);
    // what c4si -a writes here after: the root, and the system's own args
    // (c4ix's --desktop --no-top; c4ix-text has none: init runs top only
    // beside --desktop)
    if (dmb > 0 && s < 2)
        ufprintf(fd, "# c4si, in it, puts C4IX on hd0; then boot -, args --root hd0p1%s%s\n", sys_args[s][0] ? " " : "", sys_args[s]);
    if (host_images() || s == SYS_OR1K) ufprintf(fd, "system %s\nkernel host:%s\nboot host:%s\nmb %d\nmmu yes\n", sys_name[s], sys_hostk[s], sys_hostb[s], mb);
    else ufprintf(fd, "system %s\nkernel /vm/images/%s\nboot /vm/images/%s\nmb %d\nmmu yes\nbits %d\n", sys_name[s], kern, boot, mb, bits);
    if (dmb > 0) ufprintf(fd, "disk %s\n", disk);
    if (iso) ufprintf(fd, "cdrom %s\n", iso);
    ufprintf(fd, "args %s\nautostart %s\n", sys_args[s], autostart ? "yes" : "no");
    if (cpus > 1) ufprintf(fd, "cpus %d\n", cpus);
    // its network, as said (vm net's words); nat when not said, Linux on
    // OpenRISC too (its address written into its /etc: or1k.js)
    if (net && ustrcmp(net, "nat")) ufprintf(fd, "net %s\n", ustrcmp(net, "bridge") ? net : "lan");
    uclose(fd);
    uprintf("vm: %s made: %s. vm up %s starts it\n", path_buf, label, name);
    return 0;
}

// c4pc's log, as much of it as it keeps; or machine NAME's console, its
// last bytes as the hypervisor keeps them for vm ssh and Machines (C_LOG,
// A2 = ID + 1; 0 or control: VM 0's own), ended with a newline if it is not
// the trace (C_TRACE): shown, or its level set, or emptied
static int trace(int argc, char **argv) {
    char *b;
    int n, lv;
    if (argc == 3) {
        if (!ustrcmp(argv[2], "clear")) { if (hv(C_TRACE, -3, 0, 0, 0) < 0) return 1; uprintf("vm: trace emptied\n"); return 0; }
        if (!ustrcmp(argv[2], "fatal")) { hv(C_TRACE, -9, 0, 0, 0); ufprintf(STDERR, "vm: trace fatal: refused (c4pc not started --hv-trace-test)\n"); return 1; }
        if (argv[2][0] < '0' || argv[2][0] > '3' || argv[2][1]) return usage();
        lv = hv(C_TRACE, argv[2][0] - '0', 0, 0, 0);
        if (lv < 0) { ufprintf(STDERR, "vm: no trace (an older c4pc?)\n"); return 1; }
        uprintf("vm: trace level %c (was %d)\n", argv[2][0], lv);
        return 0;
    }
    // (--hv-trace-test, for test-c4pc-hvtrace) the Nth allocation from now in a
    // KIND (command, start, turn) section fails; a guest's next turn faults
    if (argc >= 5 && !ustrcmp(argv[2], "fail")) {
        lv = !ustrcmp(argv[3], "command") ? 1 : !ustrcmp(argv[3], "start") ? 2 : !ustrcmp(argv[3], "turn") ? 3 : 0;
        if (!lv) return usage();
        n = argc > 5 ? find(argv[5]) : 0;
        if (n < 0) n = 0;                               // not made yet (a start): any machine's
        if (lv == 1 && argc > 5) n = uatoi(argv[5]);   // a command's number
        if (hv(C_TRACE, -10, lv, uatoi(argv[4]), n) < 0) { ufprintf(STDERR, "vm: trace fail: refused (c4pc not started --hv-trace-test)\n"); return 1; }
        uprintf("vm: the allocation %s from now in a %s fails\n", argv[4], argv[3]);
        return 0;
    }
    if (argc == 4 && !ustrcmp(argv[2], "fatal")) {
        if (hv(C_TRACE, -9, uatoi(argv[3]), 0, 0) < 0) { ufprintf(STDERR, "vm: trace fatal: refused\n"); return 1; }
        uprintf("vm: trace fatal in %s s\n", argv[3]);
        return 0;
    }
    if (argc == 4 && !ustrcmp(argv[2], "fault")) {
        if ((n = find(argv[3])) <= 0 || hv(C_TRACE, -11, n, 0, 0) < 0) { ufprintf(STDERR, "vm: trace fault: refused\n"); return 1; }
        uprintf("vm: %s's next turn faults\n", argv[3]);
        return 0;
    }
    if (argc != 2) return usage();
    if (!(b = (char *)ualloc(65536 + 1))) return 1;
    lv = hv(C_TRACE, -2, 0, 0, 0);
    if (lv < 0) { ufprintf(STDERR, "vm: no trace (an older c4pc?)\n"); return 1; }
    n = hv(C_TRACE, -1, (int)b, 65536, 0);
    if (n > 0) write(STDOUT, b, n);
    uprintf("vm: trace level %d; %d polled commands not kept\n", lv, hv(C_TRACE, -4, 0, 0, 0));
    return 0;
}

static int show_log(char *name) {
    char *b;
    int n, id;
    if (!(b = (char *)ualloc(LOGW + 1))) return 1;
    if (name) {
        if ((id = find(name)) < 0) { ufprintf(STDERR, "vm: no machine %s (vm list lists them)\n", name); return 1; }
        n = hv(C_LOG, (long)b, LOGW + 1, id + 1, 0);
        if (n < 0) { ufprintf(STDERR, "vm: no console kept for %s (none at that id, or an older c4pc)\n", name); return 1; }
        write(STDOUT, b, n);
        if (n > 0 && b[n - 1] != 10) write(STDOUT, "\n", 1);
        return 0;
    }
    n = hv(C_LOG, (long)b, LOGW + 1, 0, 0);
    if (n < 0) { ufprintf(STDERR, "vm: no log (an older c4pc?)\n"); return 1; }
    write(STDOUT, b, n);
    return 0;
}

// PATH's every byte written 0, where it lies (the browser's PC disk keeps
// no chunk of zeros, so this gives its storage back): 0, or 1
// (only its blocks: a sparse image's holes are no chunk of the store, and
// zeros written into them would make every block of it; extents() says
// where they are)
static int zero_file(char *path) {
    int fd, n, sectors, done, k, w, e, at, len;
    long pos[2];
    long *t;
    if (file_sectors(path) <= 0) return 0;
    map_quiet = 1; t = extents(path, &n, &sectors); map_quiet = 0;
    if (!t) return 1;
    k = 0;
    while (k < CHUNK) { zeros[k] = 0; ++k; }      // copy_file uses it as its buffer
    if ((fd = uopen(path, O_WR)) < 0) return 1;
    e = 0; w = 1;
    while (e < n && w > 0) {
        // the extent's sectors, CHUNK's at a time: past 2 GB too
        at = t[4 * e]; len = t[4 * e + 3];
        pos[0] = (long)(at & 0x7FFFFF) << 9; pos[1] = at >> 23;
        if (ulseek64(fd, pos, 0) < 0) break;
        w = 1;
        done = 0;
        while (done < len) {
            w = len - done > CHUNK / 512 ? CHUNK / 512 : len - done;
            if (write(fd, zeros, w * 512) != w * 512) { w = 0; break; }
            done = done + w;
        }
        if (w > 0) ++e;
    }
    uclose(fd);
    ksys(SYS_SYNC, 0, 0, 0);
    return e < n;
}

// NAME gone: out of the hypervisor if it was made (not while it runs or is
// paused), and /vm/NAME removed, its files and itself, once YES or asked
static int delete(char *name, int yes) {
    char file[64], dir[128], ans[16];
    int id, st, n, k;
    id = find(name);
    if (id == 0) { ufprintf(STDERR, "vm: the control machine is not deleted\n"); return 1; }
    if (id > 0) {
        st = hv(C_STATE, id, 0, 0, 0);
        if (st == S_RUN || st == S_PAUSE) { ufprintf(STDERR, "vm: %s is %s: stop it first (vm stop %s)\n", name, st == S_RUN ? "running" : "paused", name); return 1; }
    }
    k = 0;
    while (name[k]) { if (name[k] == '/') break; ++k; }
    if (name[k] || name[0] == '.' || !ustrcmp(name, "images")) { ufprintf(STDERR, "vm: %s is not a machine's name\n", name); return 1; }
    upathjoin(dir, 128, "/vm", name);
    if (id < 0 && ureaddir(dir, 0, file) < 0) {
        if (uunlink(dir) < 0) { ufprintf(STDERR, "vm: no machine %s\n", name); return 1; }
        uprintf("vm: %s deleted\n", name);
        return 0;
    }
    if (!yes && ureaddir(dir, 0, file) >= 0) {
        uprintf("vm: delete %s: %s and everything in it (its vm.cfg and disk images), for good?\n", name, dir);
        uprintf("    Type yes to delete it: ");
        n = uread(0, ans, 15);
        if (n < 0) n = 0;
        ans[n] = 0;
        if (ustrncmp(ans, "yes", 3)) { uprintf("vm: %s kept\n", name); return 1; }
    }
    if (id > 0) {
        upathjoin(path_buf, 256, "/vm", name);
        upathjoin(path_buf, 256, path_buf, "vm.cfg");
        if ((n = uslurp(path_buf, cfg, sizeof cfg - 1)) > 0) { cfg[n] = 0; if (!cfg_get("disk", sp_img, 128)) sp_img[0] = 0; } else sp_img[0] = 0;
        if (sp_stop(id, name, sp_img)) { ufprintf(STDERR, "vm: %s: what it wrote is not all on VM 0's disk yet: try again\n", name); return 1; }
    }
    if (id > 0 && hv(C_DELETE, id, 0, 0, 0) < 0) { ufprintf(STDERR, "vm: %s could not be taken out of the hypervisor\n", name); return 1; }
    // its files (flat: vm create makes no directories in it), then it; in
    // the browser each zeroed first, so its storage is given back
    n = 0;
    while (ureaddir(dir, 0, file) >= 0 && n < 1000) {
        upathjoin(path_buf, 256, dir, file);
        if (host_images()) zero_file(path_buf);
        // (a sparse disk's helper, just stopped, may have it open a moment yet)
        k = 0;
        while (k < 30 && uunlink(path_buf) < 0) { umsleep(100); ++k; }
        if (k == 30) { ufprintf(STDERR, "vm: %s could not be removed\n", path_buf); return 1; }
        ++n;
    }
    uunlink(dir);
    ksys(SYS_SYNC, 0, 0, 0);
    uprintf("vm: %s deleted (%d files)\n", name, n);
    return 0;
}

// the PC's disk, in the browser (libjs's hypervisor: pcdisk.js), as an
// installed C4PC disc has it: hd0's ext2 at /vm, made the first time (the
// disk is empty), then the machines that say autostart started (vmd).
// VM 0's argv runs it (-e 'vm pcdisk'): 0, or 1
static int pcdisk() {
    char *av[6];
    int k;
    umkdir("/vm");
    av[0] = "mount"; av[1] = "hd0"; av[2] = "/vm"; av[3] = 0;
    if ((k = spawn("/bin/mount", 3, av)) < 0 || uwait(k) != 0) {
        uprintf("vm: the PC's disk has no filesystem yet: mkfs hd0\n");
        av[0] = "mkfs"; av[1] = "-L"; av[2] = "c4pc"; av[3] = "hd0"; av[4] = 0;
        if ((k = spawn("/bin/mkfs", 4, av)) < 0 || uwait(k) != 0) { ufprintf(STDERR, "vm: mkfs hd0 failed: no PC disk here?\n"); return 1; }
        av[0] = "mount"; av[1] = "hd0"; av[2] = "/vm"; av[3] = 0;
        if ((k = spawn("/bin/mount", 3, av)) < 0 || uwait(k) != 0) { ufprintf(STDERR, "vm: mount hd0 /vm failed\n"); return 1; }
    }
    uprintf("vm: /vm is the PC's disk (hd0)\n");
    return there() ? autostart() : 0;
}

// /vm/NAME/swap.img of MB, and vm.cfg's swap line set to it: 0, or 1
static int mkswap(char *name, int mb) {
    char img[128], *out, *p, *q;
    int fd, k, done;
    upathjoin(path_buf, 256, "/vm", name);
    upathjoin(path_buf, 256, path_buf, "vm.cfg");
    if ((k = uslurp(path_buf, cfg, sizeof cfg - 1)) < 0) { ufprintf(STDERR, "vm: no %s\n", path_buf); return 1; }
    cfg[k] = 0;
    upathjoin(img, 128, "/vm", name);
    upathjoin(img, 128, img, "swap.img");
    // 2048 MB at most: at the 32-bit word that is 2 GB less a page (a
    // file stops at 2^31 - 1 bytes), whose last slot the guest goes without
    if (mb < 1 || mb > 2048) { ufprintf(STDERR, "vm: swap is 1 to 2048 MB\n"); return 1; }
    if (sizeof(long) == 4 && mb == 2048 ? mkimage(img, mb, 4096) : mkdisk(img, mb)) return 1;
    // vm.cfg again, its swap line this image
    if (!(out = (char *)ualloc(sizeof cfg + 160))) return 1;
    p = cfg; q = out; done = 0;
    while (*p) {
        if (!ustrncmp(p, "swap", 4) && (p[4] == ' ' || p[4] == 9 || p[4] == 10)) { while (*p && *p != 10) ++p; if (*p) ++p; continue; }
        while (*p && *p != 10) { *q = *p; ++q; ++p; }
        if (*p) { *q = *p; ++q; ++p; }
    }
    *q = 0;
    if (q > out && q[-1] != 10) ustrcat(out, "\n");
    ustrcat(out, "swap "); ustrcat(out, img); ustrcat(out, "\n");
    if ((fd = uopen(path_buf, O_WR + O_CREATE + O_TRUNCATE)) < 0) { ufprintf(STDERR, "vm: cannot write %s\n", path_buf); return 1; }
    write(fd, out, ustrlen(out));
    uclose(fd);
    uprintf("vm: %s: swap %s, %d MB, from its next start\n", name, img, mb);
    return 0;
}

// a name a machine may be given: letters, digits, - and _, 23 at most, not
// starting with a digit (that is a machine's number), and not taken
static int good_name(char *s) {
    int k;
    k = 0;
    while (s[k]) {
        if (!((s[k] >= 'a' && s[k] <= 'z') || (s[k] >= 'A' && s[k] <= 'Z') || (s[k] >= '0' && s[k] <= '9') || s[k] == '-' || s[k] == '_')) return 0;
        ++k;
    }
    return k > 0 && k < 24 && !(s[0] >= '0' && s[0] <= '9') && ustrcmp(s, "images") && ustrcmp(s, "control");
}
// P starts with A, OLD and B: how much of it that is, else 0
static int starts(char *p, char *a, char *old, char *b) {
    char s[64];
    ustrcpy(s, a); ustrcat(s, old); ustrcat(s, b);
    return ustrncmp(p, s, ustrlen(s)) ? 0 : ustrlen(s);
}
// Q gets A, NEW and B: past them
static char *put3(char *q, char *a, char *new, char *b) {
    ustrcpy(q, a); ustrcat(q, new); ustrcat(q, b);
    return q + ustrlen(q);
}
// /vm/NEW/vm.cfg, where it says OLD: its paths under /vm/OLD/, and what vm
// create's first line calls it ("# OLD: ... vm up OLD starts it")
static int repath(char *old, char *new) {
    char *out, *p, *q;
    int k, n, fd;
    upathjoin(path_buf, 256, "/vm", new);
    upathjoin(path_buf, 256, path_buf, "vm.cfg");
    if ((k = uslurp(path_buf, cfg, sizeof cfg - 1)) < 0) return 1;
    cfg[k] = 0;
    // a name is a path's or a comment's, each 24 bytes longer at most
    if (!(out = (char *)ualloc(sizeof cfg * 2))) return 1;
    p = cfg; q = out;
    while (*p && q - out < sizeof cfg * 2 - 64) {
        if ((n = starts(p, "/vm/", old, "/"))) q = put3(q, "/vm/", new, "/");
        else if (p == cfg && (n = starts(p, "# ", old, ": "))) q = put3(q, "# ", new, ": ");
        else if ((n = starts(p, "vm up ", old, " starts it"))) q = put3(q, "vm up ", new, " starts it");
        else { *q = *p; ++q; n = 1; }
        p = p + n;
    }
    *q = 0;
    if ((fd = uopen(path_buf, O_WR + O_CREATE + O_TRUNCATE)) < 0) return 1;
    write(fd, out, ustrlen(out));
    uclose(fd);
    return 0;
}
static int rename_machine(char *old, char *new) {
    char was[32], olddir[96], newdir[96], file[96], *q;
    int id, st, k, here, r, run;
    id = find(old);
    // given by number: its name
    if (old[0] >= '0' && old[0] <= '9') {
        if (id > 0 && hv(C_INFO, id, (long)info_buf, sizeof info_buf, 0) >= 0) {
            q = info_buf;
            while (*q && ustrncmp(q, "name ", 5)) { while (*q && *q != 10) ++q; if (*q) ++q; }
            k = 0;
            if (*q) q = q + 5;
            while (*q && *q != 10 && k < 31) { was[k] = *q; ++k; ++q; }
            was[k] = 0;
            old = was;
        } else if (id > 0) { ufprintf(STDERR, "vm: no machine %s\n", old); return 1; }
    }
    if (id == 0) { ufprintf(STDERR, "vm: the control machine renames itself: hostname NAME (/etc/hostname keeps it)\n"); return 1; }
    k = 0;
    while (old[k] && old[k] != '/') ++k;
    if (old[k] || !old[0] || old[0] == '.' || !ustrcmp(old, "images")) { ufprintf(STDERR, "vm: %s is not a machine's name\n", old); return 1; }
    if (!good_name(new)) { ufprintf(STDERR, "vm: %s: a name is letters, digits, - and _, 23 at most, not starting with a digit\n", new); return 1; }
    upathjoin(olddir, 96, "/vm", old);
    upathjoin(newdir, 96, "/vm", new);
    upathjoin(file, 96, olddir, "vm.cfg");
    here = file_size(file) >= 0;
    if (!here && id < 0) { ufprintf(STDERR, "vm: no machine %s\n", old); return 1; }
    upathjoin(file, 96, newdir, "vm.cfg");
    if (find(new) >= 0 || file_size(file) >= 0 || ureaddir(newdir, 0, file) >= 0) { ufprintf(STDERR, "vm: there is a %s already\n", new); return 1; }
    run = id > 0 && ((st = hv(C_STATE, id, 0, 0, 0)) == S_RUN || st == S_PAUSE);
    if (here && urename(olddir, new) < 0) { ufprintf(STDERR, "vm: %s could not be renamed to %s\n", olddir, newdir); return 1; }
    if (id > 0 && (r = hv(C_RENAME, id, (long)new, 0, 0)) < 0) {
        if (here) urename(newdir, old);
        ufprintf(STDERR, "vm: %s was not renamed: %s\n", old, r == 0 - 2 ? "the hypervisor has a machine of that name" : "the hypervisor refused");
        return 1;
    }
    if (here && repath(old, new)) ufprintf(STDERR, "vm: %s/vm.cfg was not rewritten: its paths still say %s\n", newdir, olddir);
    ksys(SYS_SYNC, 0, 0, 0);
    uprintf("vm: %s is now %s%s\n", old, new, run ? " (running: a C4IX in it takes the name now, others at their next start)" : "");
    return 0;
}

// ---- vm list (vm ls; vm alone): every machine, VM 0 first --------------
// A row from the hypervisor's INFO (its id, state, MB and its network's
// address, where it is up) and from /vm/NAME/vm.cfg (its word, disk, network
// and autostart). The machines in /vm come in their names' order, whether
// up or not (id -), then any the hypervisor has that /vm has not (vm new's).
// Machines (the desktop's) and hvweb keep their own lists, in their own
// libraries (libgui, libc): this one is vm's.
enum { LIST_MAX = 64, LIST_NW = 32 };
static void info_line(char *t, char *key, char *out, int max);
static char list_names[LIST_MAX * LIST_NW];
static int list_ids[LIST_MAX];
static int list_cfgs[LIST_MAX];
static char list_info[4096];            // INFO's text whole (VM 0's is past info_buf's 512)
static char *list_name(int k) { return list_names + k * LIST_NW; }
// the MBs in D, a number of bytes in decimal (INFO's, past an int's)
static int list_mb(char *d) {
    int q, r;
    q = 0; r = 0;
    while (*d >= '0' && *d <= '9') { r = r * 10 + *d - '0'; q = q * 10 + r / 1048576; r = r % 1048576; ++d; }
    return q;
}
// INFO's state as vm list says it: running, paused or stopped (made, halted)
static char *list_state(char *t) {
    char s[16];
    info_line(t, "state", s, 16);
    if (!ustrcmp(s, "running")) return "running";
    if (!ustrcmp(s, "paused")) return "paused";
    return "stopped";
}
// its network from INFO's netmode line (net.c, hvnet.js), else its netip
// line, into OUT (48 bytes): "nat 10.4.0.2", "lab 10.3.0.2", "lan
// 192.168.1.23", "none"; "" when INFO says neither
static void list_net(char *t, char *out) {
    char w[24], a[24], nm[24], *p;
    int k;
    out[0] = 0;
    p = t;
    while (*p && ustrncmp(p, "netmode ", 8)) p = next_line(p);
    if (*p) {
        word_at(p, 1, w, 24);
        if (!ustrcmp(w, "none")) { ustrcpy(out, "none"); return; }
        word_at(p, 2, a, 24);
        k = 0; while (a[k] && a[k] != '/') ++k;
        a[k] = 0;
        if (!ustrcmp(w, "bridge")) ustrcpy(out, "lan");
        else if (word_at(p, 4, nm, 24)) ustrcpy(out, nm);
        else ustrcpy(out, "nat");
        if (a[0] && ustrcmp(a, "waiting") && ustrcmp(a, "0.0.0.0")) { ustrcat(out, " "); ustrcat(out, a); }
        return;
    }
    info_line(t, "netip", a, 24);
    if (ustrcmp(a, "?") && ustrcmp(a, "0.0.0.0")) { ustrcpy(out, "nat "); ustrcat(out, a); }
}
// the word of vm.cfg's kernel (in cfg): c4ix64.c4r's 64, c4ix32.c4r's 32,
// the host's systems this hypervisor's (Linux on OpenRISC 32); 0 none
static int list_word() {
    char k[128];
    int n;
    if (!cfg_get("kernel", k, 128)) return 0;
    if (!ustrncmp(k, "host:", 5)) return ustrcmp(k + 5, "linux-openrisc1000") ? hv_bits() : 32;
    n = ustrlen(k);
    if (n >= 6 && !ustrcmp(k + n - 6, "64.c4r")) return 64;
    return 32;
}
// vm.cfg's disk (in cfg): its size, sparse (holes VM 0's disk has not
// made yet) or full, into OUT (48 bytes); "-" with none
static void list_disk(char *out) {
    char dk[128], num[12];
    long *t;
    int n, sectors, used, k;
    ustrcpy(out, "-");
    if (!cfg_get("disk", dk, 128) || (k = file_sectors(dk)) <= 0) return;
    map_quiet = 1;
    t = extents(dk, &n, &sectors);
    map_quiet = 0;
    if (!t) { ustrcpy(out, uitoa(k / 2048, num)); ustrcat(out, " MB"); return; }
    used = 0; k = 0;
    while (k < n) { used = used + t[4 * k + 3]; ++k; }
    ustrcpy(out, uitoa(sectors / 2048, num));
    ustrcat(out, used < sectors ? " MB sparse" : " MB full");
}
static void list_row(char *id, char *name, int nw, char *state, int word, int mb, char *disk, char *net, char *autos) {
    char num[12];
    col(id, 4); col(name, nw); col(state, 9);
    col(word ? uitoa(word, num) : "?", 6);
    col(mb > 0 ? uitoa(mb, num) : "?", 7);
    col(disk, 16); col(net[0] ? net : "-", 20);
    uprintf("%s\n", autos);
}
static int list() {
    char name[64], net[48], disk[48], idw[12], autos[16], mbw[16], *p;
    int i, k, n, id, cnt, nw, mb, up, word;
    // the machines in /vm (a folder with a vm.cfg), by name
    cnt = 0; i = 0;
    while (ureaddir("/vm", i, name) >= 0 && cnt < LIST_MAX) {
        upathjoin(path_buf, 256, "/vm", name);
        upathjoin(path_buf, 256, path_buf, "vm.cfg");
        if (name[0] != '.' && ustrlen(name) < LIST_NW && file_size(path_buf) >= 0) {
            k = cnt;
            while (k > 0 && ustrcmp(list_name(k - 1), name) > 0) {
                ustrcpy(list_name(k), list_name(k - 1)); list_ids[k] = list_ids[k - 1]; list_cfgs[k] = 1; --k;
            }
            ustrcpy(list_name(k), name); list_ids[k] = 0 - 1; list_cfgs[k] = 1;
            ++cnt;
        }
        ++i;
    }
    // the hypervisor's: each up, paused or stopped machine's id (vm new's too)
    n = *(long *)R_COUNT;
    id = 1;
    while (id < n) {
        if (hv(C_STATE, id, 0, 0, 0) > 0 && hv(C_INFO, id, (long)list_info, sizeof list_info, 0) >= 0) {
            info_line(list_info, "name", name, LIST_NW);
            k = 0; while (k < cnt && ustrcmp(list_name(k), name)) ++k;
            if (k == cnt && cnt < LIST_MAX) { ustrcpy(list_name(k), name); list_cfgs[k] = 0; ++cnt; }
            if (k < cnt) list_ids[k] = id;
        }
        ++id;
    }
    nw = 9;
    k = 0; while (k < cnt) { if (ustrlen(list_name(k)) + 2 > nw) nw = ustrlen(list_name(k)) + 2; ++k; }
    col("ID", 4); col("NAME", nw); col("STATE", 9); col("WORD", 6); col("MB", 7); col("DISK", 16); col("NET", 20); uprintf("AUTOSTART\n");
    // VM 0: its own disk (hd0, INFO's blk0: its bytes) and card
    mb = 0; net[0] = 0; ustrcpy(disk, "-");
    if (hv(C_INFO, 0, (long)list_info, sizeof list_info, 0) >= 0) {
        info_line(list_info, "mb", mbw, 16);
        mb = uatoi(mbw);
        list_net(list_info, net);
        p = list_info;
        while (*p && ustrncmp(p, "blk0 ", 5)) p = next_line(p);
        if (*p && word_at(p, 3, name, 24)) { ustrcpy(disk, "hd0 "); ustrcat(disk, uitoa(list_mb(name), idw)); ustrcat(disk, " MB"); }
    }
    list_row("0", "control", nw, "running", hv_bits(), mb, disk, net, "-");
    k = 0;
    while (k < cnt) {
        cfg[0] = 0;
        if (list_cfgs[k]) {
            upathjoin(path_buf, 256, "/vm", list_name(k));
            upathjoin(path_buf, 256, path_buf, "vm.cfg");
            if ((i = uslurp(path_buf, cfg, sizeof cfg - 1)) > 0) cfg[i] = 0;
            else cfg[0] = 0;
        }
        word = list_word();
        mb = cfg_get("mb", mbw, 16) ? uatoi(mbw) : 0;
        net[0] = 0;
        up = list_ids[k] >= 0 && hv(C_INFO, list_ids[k], (long)list_info, sizeof list_info, 0) >= 0;
        if (up) {
            info_line(list_info, "mb", mbw, 16);
            if (uatoi(mbw) > 0) mb = uatoi(mbw);
            list_net(list_info, net);
        }
        // not up, or INFO has no address: vm.cfg's net (nat when it says none)
        if (!net[0]) { if (!cfg_get("net", net, 48)) ustrcpy(net, list_cfgs[k] ? "nat" : ""); }
        list_disk(disk);
        if (!cfg_get("autostart", autos, 16)) ustrcpy(autos, list_cfgs[k] ? "no" : "-");
        list_row(list_ids[k] >= 0 ? uitoa(list_ids[k], idw) : "-", list_name(k), nw, up ? list_state(list_info) : "stopped",
                 word, mb, disk, net, autos);
        ++k;
    }
    return 0;
}

static int usage_to(int fd) {
    ufprintf(fd, "usage: vm [list | ls | help | new NAME KERNEL BOOT.tar MB [ARGS...] | disk ID IMAGE | cdrom ID ISO |\n");
    ufprintf(fd, "          start ID | stop ID [-f] | pause ID | resume ID | attach ID | detach | view NAME | delete NAME [-y] |\n");
    ufprintf(fd, "          rename OLD NEW | boot NAME disk [ROOT] | boot NAME archive | boots |\n");
    ufprintf(fd, "          info ID | tasks ID | send ID TEXT | keys ID TEXT | place ID PROCESSOR | place auto|off |\n");
    ufprintf(fd, "          forward [tcp|udp PORT ID:PORT2 [--keep]] | forward -d tcp|udp PORT | order NAME N|- |\n");
    ufprintf(fd, "          net [ID nat|none|NETWORK | ID lan [A.B.C.D/N[,GW[,DNS]]]] |\n");
    ufprintf(fd, "          network [add NAME A.B.C.D/N [outside|hostonly] | set NAME [A.B.C.D/N] [outside|hostonly] | del NAME] |\n");
    ufprintf(fd, "          mkdisk FILE MB [--sparse] | create NAME MB [DISK_MB] [c4ix|c4ix-text|c4ke|c4dos|ISO] [cpus=N] [swap=MB] [net=NET] [bits=32|64] [autostart] [--full] |\n");
    ufprintf(fd, "          images | mkswap NAME MB | up NAME | helper NAME | autostart | log [NAME] | trace [0|1|2|3|clear] | games [--dos] |\n");
    ufprintf(fd, "          ssh NAME on [-s] | ssh NAME off | ssh NAME key | ssh NAME add | ssh NAME]\n");
    return 2;
}
static int usage() { return usage_to(STDERR); }

// vm network [add NAME A.B.C.D/N [outside|hostonly] | set NAME [A.B.C.D/N]
// [outside|hostonly] | del NAME]
static int network(int argc, char **argv) {
    char *p, w[24], a[24], o[16];
    int base, bits, outside, idx, k, r;
    if (!ninfo()) { ufprintf(STDERR, "vm: this c4pc has no networks of its own (an older c4pc)\n"); return 1; }
    nets_load();
    ninfo();
    if (argc == 2) return nets_list();
    if (argc < 4) return usage();
    if (!ustrcmp(argv[2], "add")) {
        if (argc < 5 || argc > 6 || !cidr_scan(argv[4], &base, &bits)) return usage();
        if (net_line(argv[3])) { ufprintf(STDERR, "vm: there is a network %s already (vm network set changes it)\n", argv[3]); return 1; }
        outside = 1;
        if (argc == 6 && (outside = out_word(argv[5])) < 0) return usage();
        if (!ustrcmp(argv[3], "nat") || !ustrcmp(argv[3], "lan") || (r = hv(C_NETDEF, NET_NONE | (bits << 8) | (outside << 16), base, (long)argv[3], 0)) < 0) {
            net_why(argv[3], !ustrcmp(argv[3], "nat") || !ustrcmp(argv[3], "lan") ? 0 - 1 : r);
            return 1;
        }
        nets_save();
        uprintf("vm: network %s: %s, %s (vm net NAME %s puts a machine on it)\n", argv[3], argv[4],
            outside ? "its way out through the PC's address (NAT)" : "host-only: the machines and the gateway, no way out", argv[3]);
        return 0;
    }
    if (!ustrcmp(argv[2], "set")) {
        if (!(p = net_line(argv[3]))) { ufprintf(STDERR, "vm: no network %s (vm network lists them)\n", argv[3]); return 1; }
        word_at(p, 3, w, 24);
        if (ustrcmp(w, "nat")) { ufprintf(STDERR, "vm: %s is the PC's own LAN: nothing of it to set\n", argv[3]); return 1; }
        word_at(p, 4, a, 24); cidr_scan(a, &base, &bits);
        word_at(p, 7, o, 16); outside = out_word(o) != 0;
        k = 4;
        while (k < argc) {
            if (cidr_scan(argv[k], &base, &bits)) ustrcpy(a, argv[k]);
            else if ((r = out_word(argv[k])) >= 0) outside = r;
            else return usage();
            ++k;
        }
        if ((r = net_define(argv[3], base, bits, outside)) < 0) { net_why(argv[3], r); return 1; }
        nets_save();
        uprintf("vm: network %s: %s, %s\n", argv[3], a, outside ? "its way out on" : "host-only");
        return 0;
    }
    if (!ustrcmp(argv[2], "del") || !ustrcmp(argv[2], "delete")) {
        if ((idx = net_index(argv[3])) < 0) { ufprintf(STDERR, "vm: no network %s\n", argv[3]); return 1; }
        if (idx < 2) { ufprintf(STDERR, "vm: nat and lan are built in: they stay\n"); return 1; }
        r = hv(C_NETDEL, idx, 0, 0, 0);
        if (r == 0 - 2) { ufprintf(STDERR, "vm: machines are on %s: vm net NAME nat (or another network) first\n", argv[3]); return 1; }
        if (r < 0) { ufprintf(STDERR, "vm: network %s was not deleted\n", argv[3]); return 1; }
        nets_save();
        uprintf("vm: network %s deleted\n", argv[3]);
        nets_users(argv[3]);
        return 0;
    }
    return usage();
}

// vm forward: the router's lines of the control machine's INFO ("nic",
// "nat", "forward"); or a forward made (tcp|udp PORT ID:PORT2) or taken
// away (-d tcp|udp PORT)
static char fwd_buf[3072];
// every vm.cfg's kept forward of PROTO's PORT (KEY "forward tcp PORT")
// taken out, but NAME's (0: all of them); how many
static int fwd_unkeep(char *key, char *name) {
    char m[64], v[16];
    int i, k, n;
    i = 0; n = 0;
    while (ureaddir("/vm", i, m) >= 0) {
        ++i;
        if (name && !ustrcmp(m, name)) continue;
        upathjoin(path_buf, 256, "/vm", m);
        upathjoin(path_buf, 256, path_buf, "vm.cfg");
        if ((k = uslurp(path_buf, cfg, sizeof cfg - 1)) <= 0) continue;
        cfg[k] = 0;
        if (cfg_get(key, v, 16) && !cfg_put(m, key, 0)) { uprintf("vm: %s's kept forward of%s taken out\n", m, key + 7); ++n; }
    }
    return n;
}
static int forward(int argc, char **argv) {
    char *p, *q, key[32], num[12];
    int del, proto, id, port, k, c, keep;
    if (argc == 2) {
        if (hv(C_INFO, 0, (long)fwd_buf, sizeof fwd_buf, 0) < 0) return 1;
        p = fwd_buf;
        k = 0;
        while (*p) {
            q = p;
            while (*q && *q != 10) ++q;
            if (!ustrncmp(p, "nic ", 4) || !ustrncmp(p, "nat ", 4) || !ustrncmp(p, "forward ", 8)) {
                c = *q; *q = 0; uprintf("%s\n", p); *q = c;
                k = 1;
            }
            p = *q ? q + 1 : q;
        }
        if (!k) uprintf("vm: the PC has no network card of its own (or c4pc --no-nic): no router\n");
        return 0;
    }
    del = !ustrcmp(argv[2], "-d");
    k = del ? 3 : 2;
    keep = !del && argc == 6 && !ustrcmp(argv[5], "--keep");
    if (argc != 5 && !keep) return usage();                 // -d tcp PORT, or tcp PORT ID:PORT2 [--keep]
    proto = !ustrcmp(argv[k], "tcp") ? 6 : !ustrcmp(argv[k], "udp") ? 17 : 0;
    port = uatoi(argv[k + 1]);
    if (!proto || port <= 0 || port > 65535) return usage();
    ustrcpy(key, "forward "); ustrcat(key, argv[k]); ustrcat(key, " "); uitoa(port, num); ustrcat(key, num);
    if (del) {
        c = fwd_unkeep(key, 0);
        if (hv(C_FORWARD, proto + 256, port, 0, 0) < 0) {
            if (c) return 0;
            ufprintf(STDERR, "vm: no forward of %s %d\n", argv[k], port); return 1;
        }
        uprintf("vm: %s %d no longer forwarded\n", argv[k], port);
        return 0;
    }
    p = argv[k + 2];
    q = p;
    while (*q && *q != ':') ++q;
    if (*q != ':' || q == p || !q[1]) return usage();
    *q = 0;
    // --keep: into NAME's vm.cfg (a name, not a number: a number is a slot,
    // which another machine may have at the next boot), out of any other's
    if (keep) {
        if ((p[0] >= '0' && p[0] <= '9') || !ustrcmp(p, "control")) { ufprintf(STDERR, "vm: forward --keep: a machine's name, not %s\n", p); return 1; }
        c = uatoi(q + 1);
        if (c <= 0 || c > 65535) return usage();
        uitoa(c, num);
        if (cfg_put(p, key, num)) { ufprintf(STDERR, "vm: no /vm/%s/vm.cfg\n", p); return 1; }
        fwd_unkeep(key, p);
        uprintf("vm: %s %d to %s port %d kept in /vm/%s/vm.cfg: vm up puts it back at each start\n", argv[k], port, p, c, p);
    }
    id = find(p);
    if (id < 0 && keep) { uprintf("vm: %s is not made now: forwarded when it starts\n", p); return 0; }
    if (id < 0) { ufprintf(STDERR, "vm: no machine %s\n", p); return 1; }
    if (keep) hv(C_FORWARD, proto + 256, port, 0, 0);       // the one it may have had to another
    if (hv(C_FORWARD, proto, port, id, uatoi(q + 1)) < 0) {
        ufprintf(STDERR, "vm: forward %s %d: no -- no router (the PC's own card), %s on a host-only network or none, a port the router uses (40000-59999), already forwarded, or no room\n", argv[k], port, p);
        return 1;
    }
    uprintf("vm: %s %d forwarded to %s port %d\n", argv[k], port, p, uatoi(q + 1));
    return 0;
}

// VALUE of the line KEY in INFO's text T, copied to OUT (or "?")
static void info_line(char *t, char *key, char *out, int max) {
    char *q;
    int n, k;
    n = ustrlen(key);
    q = t;
    while (*q) {
        if (!ustrncmp(q, key, n) && q[n] == ' ') {
            q = q + n + 1;
            k = 0;
            while (*q && *q != 10 && k < max - 1) { out[k] = *q; ++k; ++q; }
            out[k] = 0;
            return;
        }
        while (*q && *q != 10) ++q;
        if (*q) ++q;
    }
    ustrcpy(out, "?");
}

// /vm/NAME/vm.cfg's KEY line VALUE (the others kept), or none with VALUE
// 0: 0; 1 no such file
static int cfg_put(char *name, char *key, char *value) {
    char *out, *p, *q;
    int k, n, fd;
    upathjoin(path_buf, 256, "/vm", name);
    upathjoin(path_buf, 256, path_buf, "vm.cfg");
    if ((k = uslurp(path_buf, cfg, sizeof cfg - 1)) < 0) return 1;
    cfg[k] = 0;
    if (!(out = (char *)ualloc(sizeof cfg + 160))) return 1;
    n = ustrlen(key);
    p = cfg; q = out;
    while (*p) {
        if (!ustrncmp(p, key, n) && (p[n] == ' ' || p[n] == 9 || p[n] == 10)) { while (*p && *p != 10) ++p; if (*p) ++p; continue; }
        while (*p && *p != 10) { *q = *p; ++q; ++p; }
        if (*p) { *q = *p; ++q; ++p; }
    }
    *q = 0;
    if (q > out && q[-1] != 10) ustrcat(out, "\n");
    if (value) { ustrcat(out, key); ustrcat(out, " "); ustrcat(out, value); ustrcat(out, "\n"); }
    if ((fd = uopen(path_buf, O_WR + O_CREATE + O_TRUNCATE)) < 0) return 1;
    write(fd, out, ustrlen(out));
    uclose(fd);
    return 0;
}

// a root device's name as vm boot takes it: letters and digits, 1 to 15 (hd0p1)
static int root_ok(char *r) {
    int n;
    n = 0;
    while (r[n]) { if (n >= 15 || !((r[n] >= 'a' && r[n] <= 'z') || (r[n] >= '0' && r[n] <= '9'))) return 0; ++n; }
    return n > 0;
}
// /vm/NAME/vm.cfg made to boot from its disk (DISK 1: boot -, args --root
// ROOT and the rest as they were; the archive and the --root it had kept
// as "archive FILE" and "archiveroot DEV", - for none) or from its archive
// again (DISK 0: the one kept, else its system's, and the --root it had,
// or none), as Machines' Options' "Boots from" does: 0; 1 no such vm.cfg
static int boot_set(char *name, int disk, char *root) {
    char boot[128], keep[128], args[ARGW], out[ARGW], sys[40], kernel[128], had[32], cur[32], *p;
    int k, n, j;
    upathjoin(path_buf, 256, "/vm", name);
    upathjoin(path_buf, 256, path_buf, "vm.cfg");
    if ((k = uslurp(path_buf, cfg, sizeof cfg - 1)) <= 0) return 1;
    cfg[k] = 0;
    if (!cfg_get("boot", boot, 128)) ustrcpy(boot, "-");
    if (!disk && ustrcmp(boot, "-")) return 0;            // its archive's already: as it is
    if (!cfg_get("archive", keep, 128)) keep[0] = 0;
    if (!cfg_get("archiveroot", had, 32)) had[0] = 0;
    if (!cfg_get("args", args, ARGW)) ustrcpy(args, "--desktop --no-top");
    if (!cfg_get("system", sys, 40)) sys[0] = 0;
    if (!cfg_get("kernel", kernel, 128)) kernel[0] = 0;
    // the args: --root's word taken out (CUR, - none), every other kept
    ustrcpy(cur, "-");
    out[0] = 0;
    if (disk) { ustrcpy(out, "--root "); ustrcat(out, root); }
    else if (had[0] && ustrcmp(had, "-")) { ustrcpy(out, "--root "); ustrcat(out, had); }
    p = args;
    while (*p) {
        while (*p == ' ') ++p;
        if (!*p) break;
        k = 0; while (p[k] && p[k] != ' ') ++k;
        if (k == 6 && !ustrncmp(p, "--root", 6)) {
            p = p + k; while (*p == ' ') ++p;
            j = 0; while (*p && *p != ' ') { if (j < 31) { cur[j] = *p; ++j; } ++p; }
            if (j) cur[j] = 0;
            continue;
        }
        n = ustrlen(out);
        if (n + k + 2 < ARGW) {
            if (n) { out[n] = ' '; ++n; }
            while (k > 0) { out[n] = *p; ++n; ++p; --k; }
            out[n] = 0;
        }
        p = p + k;
    }
    if (cfg_put(name, "args", out)) return 1;
    if (disk) {
        if (ustrcmp(boot, "-")) {                         // from its archive: kept, for the way back
            if (cfg_put(name, "archive", boot) || cfg_put(name, "archiveroot", cur)) return 1;
        }
        return cfg_put(name, "boot", "-");
    }
    if (!keep[0]) {
        if (!ustrncmp(kernel, "host:", 5)) ustrcpy(keep, !ustrcmp(sys, "c4dos") ? "host:c4dos" : "host:c4ix");
        else sys_archive(sys, kernel_bits(kernel), keep);
    }
    return cfg_put(name, "boot", keep);
}
// the machines' own asks (BOOTDEV: c4si at an install's end in one, or
// vm boot in it), "NAME disk ROOT" or "NAME archive", into their vm.cfg,
// each said: at every vm run in the control, and Machines runs vm boots
// when it sees one
static void boots_take() {
    char t[64], *w, *r;
    int n, disk;
    while ((n = hv(C_BOOTDEV, (long)t, sizeof t, 0, 0)) > 0) {
        t[n] = 0;
        w = t; while (*w && *w != ' ') ++w;
        if (!*w) continue;
        *w = 0; ++w;
        r = w; while (*r && *r != ' ') ++r;
        if (*r) { *r = 0; ++r; }
        disk = !ustrcmp(w, "disk");
        if (disk && !root_ok(r)) r = "hd0p1";
        if (boot_set(t, disk, r)) ufprintf(STDERR, "vm: %s asked to boot from its %s, and has no /vm/%s/vm.cfg\n", t, w, t);
        else if (disk) ufprintf(STDERR, "vm: %s boots from its disk, --root %s (it asked): its vm.cfg says so\n", t, r);
        else ufprintf(STDERR, "vm: %s boots from its archive (it asked): its vm.cfg says so\n", t);
    }
}

// vm net: each machine's port on the switch -- inside, behind the
// router (nat, 10.4.0.N), on another of vm network's, on the PC's LAN (lan
// or bridge, its own MAC and address), or none; vm net NAME nat|none|NETWORK;
// vm net NAME lan [A.B.C.D/N[,GW[,DNS]]] (docs/c4pc-network.md, "Bridged"
// and "Networks"). A machine vm create made keeps it in its vm.cfg (net
// ...), for every vm up; one running has it at once
static int net(int argc, char **argv) {
    char nm[40], mode[96], mc[24], spec[96];
    int id, n, k, kept;
    if (argc == 2) {
        n = *(long *)R_COUNT;
        id = 0;
        while (id < n) {
            if ((!id || hv(C_STATE, id, 0, 0, 0) > 0) && hv(C_INFO, id, (long)fwd_buf, sizeof fwd_buf, 0) >= 0) {
                info_line(fwd_buf, "name", nm, sizeof nm);
                info_line(fwd_buf, "netmode", mode, sizeof mode);
                info_line(fwd_buf, "netmac", mc, sizeof mc);
                uprintf("%d %s: %s, MAC %s\n", id, id ? nm : "control", mode, mc);
            }
            ++id;
        }
        card_say();
        return 0;
    }
    if (argc < 4 || argc > 5) return usage();
    ustrcpy(spec, argv[3]);
    if (argc == 5) { ustrcat(spec, " "); if (ustrlen(spec) + ustrlen(argv[4]) < sizeof spec) ustrcat(spec, argv[4]); }
    nets_load();
    if (ustrcmp(argv[3], "nat") && ustrcmp(argv[3], "none") && ustrcmp(argv[3], "lan") && ustrcmp(argv[3], "bridge")) {
        if (argc == 5) return usage();
        if (net_index(argv[3]) < 0) { ufprintf(STDERR, "vm: no network %s (vm network lists them; vm network add makes one)\n", argv[3]); return 1; }
    }
    id = find(argv[2]);
    kept = 0;
    if (ustrcmp(argv[2], "control") && (argv[2][0] < '0' || argv[2][0] > '9')) kept = !cfg_put(argv[2], "net", spec);
    if (id < 0 && !kept) { ufprintf(STDERR, "vm: no machine %s (vm create makes one)\n", argv[2]); return 1; }
    if (id >= 0) {
        k = net_apply(id, spec);
        if (k == 0 - 2) return usage();
        if (k < 0) { ufprintf(STDERR, "vm: net %s %s: no -- the PC has no network card of its own (or c4pc --no-nic)\n", argv[2], spec); return 1; }
    }
    if (!ustrcmp(spec, "nat")) uprintf("vm: %s inside, behind the router (NAT)%s\n", argv[2], id < 0 ? ", from its next vm up" : "");
    else if (!ustrcmp(spec, "none")) uprintf("vm: %s unplugged: no network%s\n", argv[2], id < 0 ? ", from its next vm up" : "");
    else if (ustrcmp(argv[3], "lan") && ustrcmp(argv[3], "bridge")) uprintf("vm: %s on network %s%s\n", argv[2], spec, id < 0 ? ", from its next vm up" : "");
    else if (argc == 5) uprintf("vm: %s bridged onto the LAN, %s%s\n", argv[2], argv[4], id < 0 ? ", from its next vm up" : "");
    else uprintf("vm: %s bridged onto the LAN, waiting for an address%s\n", argv[2], id < 0 ? " from its next vm up" : "");
    return 0;
}

// C typed as a key at machine ID's screen (INPUT: down, then up), as the
// display gives it: its code (the page's keyCode), its character, shift
static int type_key(int id, int c) {
    int code, mods;
    mods = 0;
    if (c >= 'a' && c <= 'z') code = c - 32;
    else if (c >= 'A' && c <= 'Z') { code = c; mods = 1; }
    else if ((c >= '0' && c <= '9') || c == ' ') code = c;
    else if (c == 10) code = 13;
    else code = 0;
    if (hv(C_INPUT, id, 1, code | mods << 16, c) < 0) return 0 - 1;
    return hv(C_INPUT, id, 2, code | mods << 16, c);
}
// ---- vm ssh: a machine's SSH server, from here (docs/c4ix-ssh.md, S4) ----
//
// vm ssh NAME on [-s] | off | key | add | status runs sshd at machine NAME's
// console, as vm send types a line, and prints what it says there. vm send
// only types: the answer is on NAME's console, which the hypervisor keeps
// for vm log and the Machines app (C_LOG, A2 = ID + 1: its last 16 KB). So
// vm ssh types
//     echo vmssh-N ; sshd ... ; echo vmssh-N-end $?
// (N random, this run's), reads that log until the end's line is there,
// and prints what came between, a line at a time as "NAME: ...". sshd's
// status is vm ssh's. Nothing typed by vm send is echoed into the log (the
// hypervisor types as a keyboard does, and no terminal of anyone's echoes
// it), but the markers would be found past an echo too: the end's is
// looked for with its status after it.
//
// The key is always made inside NAME, by its sshd, from its own random
// numbers. The control machine gives NAME only public halves (add, and on
// first): the ed25519 lines in its own /root/.ssh/authorized_keys, and
// /root/.ssh/id_dropbear.pub (sshd client: its key for dbclient), each as
// `sshd add LINE`. So whoever logs in to the control machine with a key,
// and the control machine's own dbclient, can log in to NAME too -- which
// changes nothing: the control machine's root has every machine's disk.
// A line's comment goes too if it is plain (letters, digits, @._+=:,/-)
// and fits in the shell's 255 characters; otherwise only the key. A key's
// options (no-port-forwarding, S6) go with it, the line in single quotes;
// a key whose options have a ' or would not fit is left out, never given
// without them.
//
// No password is typed through here: on is sshd on -n, which, where root
// would have neither a password nor a key, says so and stops rather than
// ask at a console no one is at. Give NAME a key from here (vm ssh NAME
// add, after sshd client or a key in this machine's authorized_keys), or
// type at its own screen: vm attach NAME, then passwd or sshd on there.

enum { SSH_WAIT_MS = 300000, GLOGW = 16384, SSH_LINEW = 250 };
static char *glog_buf;
static char ssh_line[300];     // the line typed
static char ssh_args[300];     // sshd's words, for ssh_add's lines
static char ssh_mark[24];      // vmssh-N
static char ssh_endm[32];      // vmssh-N-end
static char ssh_out[400];      // a line of the answer as printed, "NAME: ..."
static char *hexd = "0123456789abcdef";

// guest ID's console as the hypervisor keeps it, its last bytes, into
// glog_buf, 0-ended: how many
static int guest_log(int id) {
    int n;
    n = hv(C_LOG, (long)glog_buf, GLOGW + 1, id + 1, 0);
    if (n < 0) n = 0;
    glog_buf[n] = 0;
    return n;
}

// S in T, from T on: where, or 0
static char *find_in(char *t, char *s) {
    int n;
    n = ustrlen(s);
    while (*t) { if (*t == *s && !ustrncmp(t, s, n)) return t; ++t; }
    return 0;
}

// a comment's word sshd add may be given through the shell: no glob, no
// $, no ; # | & < > or quotes
static int plain_word(char *p, char *e) {
    int c;
    if (p == e) return 0;
    while (p < e) {
        c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '@' || c == '.' || c == '_' ||
              c == '+' || c == '=' || c == ':' || c == ',' || c == '/' || c == '-')) return 0;
        ++p;
    }
    return 1;
}

// SSHD's words (e.g. "on -s -n") typed at machine ID's console, NAME's,
// and its answer printed: sshd's status, or -1 if no answer came
static int ssh_run(int id, char *name, char *sshd) {
    char r[8], *b, *e, *p, *q;
    int k, waited, shown, st, step;
    ugetrandom(r, 4);
    ustrcpy(ssh_mark, "vmssh-");
    k = 0;
    while (k < 4) { ssh_mark[6 + 2 * k] = hexd[(r[k] >> 4) & 15]; ssh_mark[7 + 2 * k] = hexd[r[k] & 15]; ++k; }
    ssh_mark[14] = 0;
    ustrcpy(ssh_endm, ssh_mark);
    ustrcat(ssh_endm, "-end ");
    p = ustpcpy(ssh_line, "echo ");
    p = ustpcpy(p, ssh_mark);
    p = ustpcpy(p, " ; sshd ");
    p = ustpcpy(p, sshd);
    p = ustpcpy(p, " ; echo ");
    p = ustpcpy(p, ssh_endm);
    p = ustpcpy(p, "$?\n");
    if (ustrlen(ssh_line) > 255) { ufprintf(STDERR, "vm: ssh: the line for %s is longer than its shell takes\n", name); return 0 - 1; }
    if (hv(C_SEND, id, (long)ssh_line, ustrlen(ssh_line), 0) < 0) { ufprintf(STDERR, "vm: ssh: %s is not running\n", name); return 0 - 1; }
    waited = 0;
    shown = 0;
    while (waited <= SSH_WAIT_MS) {
        step = waited < 2000 ? 100 : 250;
        umsleep(step);
        waited = waited + step;
        guest_log(id);
        // the begin's line, then the answer, then the end's with a status
        if (!(b = find_in(glog_buf, ssh_mark)) || b[14] != 10) continue;
        b = b + 15;
        e = find_in(b, ssh_endm);
        // the answer's whole lines so far, NAME's before each: a line in
        // one write, since on c4pc the hypervisor puts the guests' console
        // lines on the same serial line (hv.c, guest_byte), whole, between
        // any two of this machine's writes
        q = e ? e : b + ustrlen(b);
        p = b + shown;
        while (p < q) {
            k = 0;
            while (p + k < q && p[k] != 10) ++k;
            if (p + k == q && !e) break;
            st = ustpcpy(ssh_out, name) - ssh_out;
            ssh_out[st++] = ':'; ssh_out[st++] = ' ';
            step = k < (int)sizeof(ssh_out) - st - 1 ? k : (int)sizeof(ssh_out) - st - 1;
            memcpy(ssh_out + st, p, step);
            st = st + step;
            ssh_out[st++] = 10;
            write(STDOUT, ssh_out, st);
            p = p + k + (p + k < q);
        }
        shown = p - b;
        if (!e) continue;
        p = e + ustrlen(ssh_endm);
        q = p;
        if (*q == '-') ++q;
        while (*q >= '0' && *q <= '9') ++q;
        if (q == p || *q != 10) continue;
        st = uatoi(p);
        return st;
    }
    ufprintf(STDERR, "vm: ssh: no answer from %s in %d s: is it at C4IX's shell, with nothing running in front? (vm log %s,\n", name, SSH_WAIT_MS / 1000, name);
    ufprintf(STDERR, "  or the Machines app's Log tab, shows its console)\n");
    return 0 - 1;
}

// this machine's public keys (the ed25519 lines of its authorized_keys,
// then its own dbclient key's) each typed at ID as `sshd add LINE`: 0, or
// 1 if NAME's sshd refused one or never answered
static int ssh_add(int id, char *name, int *given) {
    char *buf, *p, *q, *c, *w, *e, *oe, *files[2];
    int f, n, k, bad;
    files[0] = "/root/.ssh/authorized_keys";
    files[1] = "/root/.ssh/id_dropbear.pub";
    *given = 0;
    bad = 0;
    if (!(buf = (char *)ualloc(GLOGW))) return 1;
    f = 0;
    while (f < 2) {
        if (uslurp(files[f], buf, GLOGW) > 0) {
            p = buf;
            while (*p) {
                // the line, P to E, 0-ended; Q the next
                e = p;
                while (*e && *e != 10) ++e;
                q = *e ? e + 1 : e;
                *e = 0;
                if (e > p && e[-1] == 13) e[-1] = 0;
                // the type and the key, and the options before them
                while (*p == ' ' || *p == 9) ++p;
                c = find_in(p, "ssh-ed25519 ");
                if (c && *p != '#') {
                    // add, the type, the key: up to its end; then the
                    // comment's words while they are plain and fit
                    w = c + 12;
                    while (*w && *w != ' ' && *w != 9) ++w;
                    if (w - c > 100) { ufprintf(STDERR, "vm: ssh: %s: a key's line too long, left out\n", files[f]); p = q; continue; }
                    // options (P to OE): the line in single quotes, as
                    // one word for sshd add (C4IX's sh takes quotes), no
                    // comment; never the key without them
                    oe = c;
                    while (oe > p && (oe[0 - 1] == ' ' || oe[0 - 1] == 9)) --oe;
                    if (oe > p) {
                        k = 0;
                        while (p + k < w && p[k] != 39) ++k;
                        if (p + k < w || (oe - p) + (w - c) + 8 > SSH_LINEW - 60) {
                            ufprintf(STDERR, "vm: ssh: %s: a key whose options cannot be typed at %s, left out (give it there: vm attach %s, sshd add)\n", files[f], name, name);
                            p = q;
                            continue;
                        }
                        ustrcpy(ssh_args, "add '");
                        n = ustrlen(ssh_args);
                        memcpy(ssh_args + n, p, oe - p);
                        n = n + (oe - p);
                        ssh_args[n++] = ' ';
                        memcpy(ssh_args + n, c, w - c);
                        n = n + (w - c);
                        ssh_args[n++] = 39;
                        ssh_args[n] = 0;
                        uprintf("vm: ssh: %s, with its options, to %s\n", f ? "this machine's key for dbclient (sshd client)" : "a key from this machine's authorized_keys", name);
                        if (ssh_run(id, name, ssh_args)) bad = 1;
                        else *given = *given + 1;
                        p = q;
                        continue;
                    }
                    ustrcpy(ssh_args, "add ");
                    n = ustrlen(ssh_args);
                    memcpy(ssh_args + n, c, w - c);
                    ssh_args[n + (w - c)] = 0;
                    while (*w) {
                        while (*w == ' ' || *w == 9) ++w;
                        c = w;
                        while (*w && *w != ' ' && *w != 9) ++w;
                        if (!plain_word(c, w) || ustrlen(ssh_args) + (w - c) + 1 > SSH_LINEW - 60) break;
                        n = ustrlen(ssh_args);
                        ssh_args[n] = ' ';
                        memcpy(ssh_args + n + 1, c, w - c);
                        ssh_args[n + 1 + (w - c)] = 0;
                    }
                    uprintf("vm: ssh: %s to %s\n", f ? "this machine's key for dbclient (sshd client)" : "a key from this machine's authorized_keys", name);
                    if (ssh_run(id, name, ssh_args)) bad = 1;
                    else *given = *given + 1;
                }
                p = q;
            }
        }
        ++f;
    }
    return bad;
}

static int ssh_usage() {
    ufprintf(STDERR, "usage: vm ssh NAME on [-s] | off | key | add [-u USER KEY] | status\n");
    ufprintf(STDERR, "  on [-s]  NAME's SSH server on (-s: keys only), this machine's public keys given to it first;\n");
    ufprintf(STDERR, "           its host key is made there. Never asks for a password: give root a key (add),\n");
    ufprintf(STDERR, "           or set one at its own screen (vm attach NAME, then passwd or sshd on)\n");
    ufprintf(STDERR, "  off      NAME's server off (its key kept)      key  NAME's host key's fingerprint\n");
    ufprintf(STDERR, "  add      this machine's public keys to NAME's root (authorized_keys, and sshd client's)\n");
    ufprintf(STDERR, "  add -u USER KEY   that ed25519 key to USER on NAME (its sshd add -u)\n");
    return 2;
}

static int ssh_cmd(int argc, char **argv) {
    char *name, *op, mode[96];
    int id, k, st, given, ks;
    if (argc < 3) return ssh_usage();
    name = argv[2];
    op = argc > 3 ? argv[3] : "status";
    if ((id = find(name)) < 0) { ufprintf(STDERR, "vm: no machine %s\n", name); return 1; }
    if (id == 0) { ufprintf(STDERR, "vm: ssh: %s is this machine: sshd %s, here (it is never on unless turned on)\n", name, op); return 1; }
    if (hv(C_STATE, id, 0, 0, 0) != S_RUN) { ufprintf(STDERR, "vm: ssh: %s is not running (vm up %s)\n", name, name); return 1; }
    if (!(glog_buf = (char *)ualloc(GLOGW + 1))) return 1;
    if (!ustrcmp(op, "status") || !ustrcmp(op, "key") || !ustrcmp(op, "off")) {
        if (argc > 4) return ssh_usage();
        st = ssh_run(id, name, ustrcmp(op, "status") ? op : "");
        return st < 0 ? 1 : st;
    }
    if (!ustrcmp(op, "add")) {
        if (argc > 4 && !ustrcmp(argv[4], "-u")) {
            // vm ssh NAME add -u USER KEY...: type `sshd add -u USER KEY` at
            // NAME, giving a key to a user there (plan-users.md U6)
            int n, j, wl;
            if (argc < 7) return ssh_usage();
            ustrcpy(ssh_args, "add -u ");
            n = ustrlen(ssh_args);
            for (j = 5; j < argc; ++j) {
                wl = ustrlen(argv[j]);
                if (n + wl + 2 >= (int)sizeof ssh_args || n + wl + 20 > SSH_LINEW) { ufprintf(STDERR, "vm: ssh: that add line is too long to type at %s\n", name); return 1; }
                if (j > 5) ssh_args[n++] = ' ';
                memcpy(ssh_args + n, argv[j], wl); n = n + wl;
            }
            ssh_args[n] = 0;
            st = ssh_run(id, name, ssh_args);
            return st < 0 ? 1 : st;
        }
        if (argc > 4) return ssh_usage();
        if (ssh_add(id, name, &given)) return 1;
        if (!given) { ufprintf(STDERR, "vm: ssh: this machine has no ed25519 public key to give (sshd add one here, or sshd client)\n"); return 1; }
        return 0;
    }
    if (ustrcmp(op, "on")) return ssh_usage();
    ks = 0;
    k = 4;
    while (k < argc) { if (!ustrcmp(argv[k], "-s")) ks = 1; else return ssh_usage(); ++k; }
    if (ssh_add(id, name, &given)) return 1;
    st = ssh_run(id, name, ks ? "on -s -n" : "on -n");
    if (st < 0) return 1;
    if (st) {
        ufprintf(STDERR, "vm: ssh: %s's server stays off%s\n", name, given ? "" :
            ": this machine has no key to give it (sshd client, or sshd add here), so give it one, or vm attach and set a password");
        return st;
    }
    // where it is reached
    if (hv(C_INFO, id, (long)fwd_buf, sizeof fwd_buf, 0) >= 0) {
        info_line(fwd_buf, "netmode", mode, sizeof mode);
        if (ustarts(mode, "nat "))
            uprintf("vm: %s is inside (%s): dbclient root@%s from here; from outside, vm forward tcp PORT %s:22\n", name, mode, mode + 4, name);
        else uprintf("vm: %s's network: %s (vm net)\n", name, mode);
    }
    return 0;
}

int main(int argc, char **argv) {
    char *img, *tar, *cmd, *p;
    int ilen, tlen, id, k, n, sectors;
    long *t;
    if (!uroot("vm", "run the hypervisor's machines")) return 1;
    if (__c4_info() & C4I_MMU) uioperm(UIOPERM_DEV);
    if (argc > 1 && !ustrcmp(argv[1], "mkdisk")) return argc == 4 || (argc == 5 && !ustrcmp(argv[4], "--sparse")) ? mkdisk_cmd(argv[2], uatoi(argv[3]), argc == 5) : usage();
    if (argc == 2 && !ustrcmp(argv[1], "pcdisk")) return pcdisk();
    if (argc == 5 && !ustrcmp(argv[1], "sparse")) return sparse_helper(uatoi(argv[2]), argv[3], argv[4]);
    if (argc == 3 && !ustrcmp(argv[1], "home")) return home_helper(argv[2]);
    // vmd: vm autostart, at the control machine's boot (GRUB's hypervisor entry: -e vmd)
    k = ustrlen(argv[0]);
    if (k >= 3 && !ustrcmp(argv[0] + k - 3, "vmd")) return there() ? autostart() : 0;
    if (k >= 7 && !ustrcmp(argv[0] + k - 7, "vmd.c4r")) return there() ? autostart() : 0;
    if (argc > 1 && !ustrcmp(argv[1], "create")) {
        // NAME MB [DISK_MB] [SYSTEM|ISO], then cpus=N, swap=MB, net=NET, bits=32|64, autostart, --full.
        // DISK_MB is all digits; not there, the system's default (create: -1).
        // A word that only starts with one (9front.iso) is SYSTEM|ISO's
        char *sys, *cnet;
        int cpus, swapmb, autos, a, bits, dmb;
        if (argc < 4) return usage();
        sys = 0; cpus = 1; swapmb = 0; autos = 0; cnet = 0; bits = 0; dmb = 0 - 1;
        a = 4;
        if (a < argc) {
            k = 0; while (argv[a][k] >= '0' && argv[a][k] <= '9') ++k;
            if (k > 0 && !argv[a][k]) { dmb = uatoi(argv[a]); ++a; }
        }
        if (a < argc && ustrncmp(argv[a], "cpus=", 5) && ustrncmp(argv[a], "swap=", 5) && ustrncmp(argv[a], "net=", 4) && ustrncmp(argv[a], "bits=", 5) && ustrcmp(argv[a], "autostart") && ustrcmp(argv[a], "--full")) { sys = argv[a]; ++a; }
        while (a < argc) {
            if (!ustrncmp(argv[a], "cpus=", 5)) cpus = uatoi(argv[a] + 5);
            else if (!ustrncmp(argv[a], "swap=", 5)) swapmb = uatoi(argv[a] + 5);
            else if (!ustrncmp(argv[a], "net=", 4) && argv[a][4]) cnet = argv[a] + 4;
            else if (!ustrcmp(argv[a], "bits=32") || !ustrcmp(argv[a], "bits=64")) bits = uatoi(argv[a] + 5);
            else if (!ustrcmp(argv[a], "autostart")) autos = 1;
            else if (!ustrcmp(argv[a], "--full")) create_full = 1;
            else return usage();
            ++a;
        }
        if (cpus < 1 || cpus > 8) { ufprintf(STDERR, "vm: cpus=1 to 8\n"); return 1; }
        if (create(argv[2], uatoi(argv[3]), dmb, sys, cpus, autos, cnet, bits)) return 1;
        return swapmb > 0 ? mkswap(argv[2], swapmb) : 0;
    }
    if (argc > 1 && !ustrcmp(argv[1], "images")) {
        if (argc > 2 && !ustrcmp(argv[2], "--all-words")) return vm_images_w(argc == 4 ? argv[3] : "/vm/images", hv_words());
        return argc == 3 ? vm_images(argv[2]) : images();
    }
    if (argc > 1 && !ustrcmp(argv[1], "mkswap")) return argc == 4 ? mkswap(argv[2], uatoi(argv[3])) : usage();
    // a guest's own: detach (c4pc's C4I_HVG)
    if (argc > 1 && !ustrcmp(argv[1], "detach") && (__c4_info() & 0x800000)) { hv(C_DETACH, 0, 0, 0, 0); return 0; }
    // a guest's own: how it starts from its next start (BOOTDEV; only its
    // own: the hypervisor takes the asker's)
    if (argc > 1 && !ustrcmp(argv[1], "boot") && (__c4_info() & 0x800000)) {
        if (argc < 3 || argc > 4 || (ustrcmp(argv[2], "disk") && ustrcmp(argv[2], "archive")) || (argc == 4 && (argv[2][0] != 'd' || !root_ok(argv[3])))) {
            ufprintf(STDERR, "usage: vm boot disk [ROOT] | vm boot archive   (this machine of the hypervisor's, from its next start: its disk, / on ROOT (hd0p1), or its boot archive)\n");
            return 2;
        }
        if (hv(C_BOOTDEV, argv[2][0] == 'd' ? 1 : 2, argc == 4 ? (long)argv[3] : 0, argc == 4 ? ustrlen(argv[3]) : 0, 0) < 0) {
            ufprintf(STDERR, "vm: boot: the hypervisor did not take it (an older c4pc): in the control's Machines, its Options, Boots from\n");
            return 1;
        }
        if (argv[2][0] == 'd') uprintf("vm: this machine boots from its disk (/ on %s) from its next start\n", argc == 4 ? argv[3] : "hd0p1");
        else uprintf("vm: this machine boots from its archive from its next start\n");
        return 0;
    }
    // vm help: the usage, on standard output (no hypervisor needed)
    if (argc == 2 && (!ustrcmp(argv[1], "help") || !ustrcmp(argv[1], "-h") || !ustrcmp(argv[1], "--help"))) { usage_to(STDOUT); return 0; }
    if (!there()) { ufprintf(STDERR, "vm: no hypervisor (c4pc --hv: GRUB's \"C4PC hypervisor\")\n"); return 1; }
    boots_take();
    if (argc < 2) return list();
    cmd = argv[1];
    if (!ustrcmp(cmd, "list") || !ustrcmp(cmd, "ls")) return argc == 2 ? list() : usage();
    if (!ustrcmp(cmd, "boots")) return 0;
    if (!ustrcmp(cmd, "boot")) {
        if (argc < 4 || argc > 5 || (ustrcmp(argv[3], "disk") && ustrcmp(argv[3], "archive")) || (argc == 5 && (argv[3][0] != 'd' || !root_ok(argv[4])))) return usage();
        if (boot_set(argv[2], argv[3][0] == 'd', argc == 5 ? argv[4] : "hd0p1")) { ufprintf(STDERR, "vm: no /vm/%s/vm.cfg\n", argv[2]); return 1; }
        uprintf("vm: %s boots from its %s from its next start (vm.cfg)\n", argv[2], argv[3]);
        return 0;
    }
    if (!ustrcmp(cmd, "detach")) { hv(C_DETACH, 0, 0, 0, 0); return 0; }
    if (!ustrcmp(cmd, "autostart")) return autostart();
    if (!ustrcmp(cmd, "log")) return argc == 2 ? show_log(0) : argc == 3 ? show_log(argv[2]) : usage();
    if (!ustrcmp(cmd, "trace")) return trace(argc, argv);
    if (!ustrcmp(cmd, "up")) return argc == 3 ? up(argv[2]) : usage();
    if (!ustrcmp(cmd, "helper")) return argc == 3 ? helper_cmd(argv[2]) : usage();
    if (!ustrcmp(cmd, "new")) {
        if (argc < 6) return usage();
        if (!(img = read_whole(argv[3], &ilen)) || !(tar = read_whole(argv[4], &tlen))) return 1;
        args_buf[0] = 0;
        k = 6;
        while (k < argc) { if (k > 6) ustrcat(args_buf, " "); if (ustrlen(args_buf) + ustrlen(argv[k]) + 2 < ARGW) ustrcat(args_buf, argv[k]); ++k; }
        if (!args_buf[0]) ustrcpy(args_buf, "--desktop --no-top");
        id = vm_new(argv[2], uatoi(argv[5]), 0, 0, args_buf, 0, 0, 0, img, ilen, tar, tlen);
        if (id < 0) { ufprintf(STDERR, "vm: the machine was not made (%d: no free slot, or no memory for its files)\n", id); return 1; }
        uprintf("vm %d: %s, %s MB (vm start %d)\n", id, argv[2], argv[5], id);
        return 0;
    }
    if (!ustrcmp(cmd, "forward")) return forward(argc, argv);
    if (!ustrcmp(cmd, "net")) return net(argc, argv);
    if (!ustrcmp(cmd, "network") || !ustrcmp(cmd, "networks")) return network(argc, argv);
    if (!ustrcmp(cmd, "ssh")) return ssh_cmd(argc, argv);
    if (!ustrcmp(cmd, "games") && argc == 2) return games(0);
    if (!ustrcmp(cmd, "games") && argc == 3 && !ustrcmp(argv[2], "--dos")) return games(1);
    if (argc < 3) return usage();
    if (!ustrcmp(cmd, "place") && argc == 3 && (!ustrcmp(argv[2], "auto") || !ustrcmp(argv[2], "off"))) {
        hv(C_PLACE, 0, argv[2][0] == 'a', 0, 0);
        uprintf("vm: placement %s\n", argv[2]);
        return 0;
    }
    if (!ustrcmp(cmd, "delete")) return delete(argv[2], argc > 3 && !ustrcmp(argv[3], "-y"));
    if (!ustrcmp(cmd, "rename")) return argc == 4 ? rename_machine(argv[2], argv[3]) : usage();
    if (!ustrcmp(cmd, "order")) return argc == 4 ? order_set(argv[2], argv[3]) : usage();
    // Machines takes the ask at its next second (VIEWREQ)
    if (!ustrcmp(cmd, "view")) {
        if (ustrlen(argv[2]) > 31 || hv(C_VIEWREQ, (long)argv[2], 1, 0, 0) < 0) { ufprintf(STDERR, "vm: view %s: no\n", argv[2]); return 1; }
        uprintf("vm: Machines shows %s\n", argv[2]);
        return 0;
    }
    if ((id = find(argv[2])) < 0) { ufprintf(STDERR, "vm: no machine %s\n", argv[2]); return 1; }
    if (!ustrcmp(cmd, "disk") || !ustrcmp(cmd, "cdrom")) {
        if (argc < 4) return usage();
        if (cmd[0] == 'c' && !ustrcmp(argv[3], "pc")) { k = hv(C_CDROM, id, 0, 0, 0); if (k < 0) { ufprintf(STDERR, "vm: no CD drive here\n"); return 1; } return 0; }
        if (!(t = extents(argv[3], &n, &sectors))) return 1;
        k = hv(cmd[0] == 'd' ? C_DISK : C_CDROM, id, (long)t, n, sectors);
        if (k >= 0 && cmd[0] == 'd') sp_start(id, mname(id, argv[2]), argv[3], t, n, sectors);
        if (k < 0) { ufprintf(STDERR, "vm: %d: the %s was not given (%d: running, no such machine, or a bad map)\n", id, cmd, k); return 1; }
        uprintf("vm %d: %s %s, %d MB in %d pieces\n", id, cmd[0] == 'd' ? "hd0" : "its CD", argv[3], sectors / 2048, n);
        return 0;
    }
    if (!ustrcmp(cmd, "keys")) {
        k = 3;
        while (k < argc) {
            if (k > 3 && type_key(id, ' ') < 0) break;
            p = argv[k];
            while (*p && type_key(id, *p) >= 0) ++p;
            if (*p) break;
            ++k;
        }
        if (k < argc || type_key(id, 10) < 0) { ufprintf(STDERR, "vm: keys %d: not running\n", id); return 1; }
        return 0;
    }
    if (!ustrcmp(cmd, "send")) {
        args_buf[0] = 0;
        k = 3;
        while (k < argc) { if (k > 3) ustrcat(args_buf, " "); if (ustrlen(args_buf) + ustrlen(argv[k]) + 3 < ARGW) ustrcat(args_buf, argv[k]); ++k; }
        ustrcat(args_buf, "\n");
        k = hv(C_SEND, id, (long)args_buf, ustrlen(args_buf), 0);
        if (k < 0) { ufprintf(STDERR, "vm: send %d: not running\n", id); return 1; }
        return 0;
    }
    if (!ustrcmp(cmd, "start")) k = hv(C_START, id, 0, 0, 0);
    else if (!ustrcmp(cmd, "stop")) k = hv(C_STOP, id, argc > 3 && !ustrcmp(argv[3], "-f"), 0, 0);
    else if (!ustrcmp(cmd, "attach")) k = hv(C_ATTACH, id, 0, 0, 0);
    else if (!ustrcmp(cmd, "pause")) k = hv(C_PAUSE, id, 0, 0, 0);
    // its sparse disk's helper started after the resume, if none is alive
    // (one started first could end a pause for the disk itself, and the
    // resume would then be refused)
    else if (!ustrcmp(cmd, "resume")) { k = hv(C_RESUME, id, 0, 0, 0); helper_resume(id, mname(id, argv[2])); }
    else if (!ustrcmp(cmd, "place")) {
        if (argc < 4) return usage();
        k = hv(C_PLACE, id, uatoi(argv[3]), 0, 0);
        if (k < 0) { ufprintf(STDERR, "vm: place %d: no -- not running, its CPUs on processors of their own, or %s is not 0 or one of the machines' processors free for it\n", id, argv[3]); return 1; }
        return 0;
    }
    else if (!ustrcmp(cmd, "info")) { show(id); helper_info(id, argv[2], disk_use(argv[2])); return 0; }
    else if (!ustrcmp(cmd, "tasks")) return tasks_show(id, argv[2]);
    else return usage();
    if (k == -2) { ufprintf(STDERR, "vm: %s %d: no: not memory enough for it now, and nothing else changed (vm trace says more)\n", cmd, id); return 1; }
    if (k < 0) { ufprintf(STDERR, "vm: %s %d: no (%d)\n", cmd, id, k); return 1; }
    return 0;
}
