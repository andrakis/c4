# Busybox on C4IX — what a source port needs

This is milestone M7 of the C4IX userland plan. Busybox is to be compiled from
source by c4lc, not run as the OpenRISC binary. The resulting `busybox.c4r`
links `/lib/libc.c4s` and runs as an ordinary C4IX task, and `/bin` gets its
applets.

This file is the tracker. It records what is missing today and sets the
order of the work: §7 lists the steps, each green before the next. Each gap
was measured against Busybox 1.37.0 built on helios with host gcc, in the
configuration below (§2.1).

Status (2026-10-22):
- the write-up is done and checked against the source;
- M7c, the kernel, is done (§4, §7): `vfork` and `execve` with an
  environment, `waitpid`, `lseek`, `fstat` and a fuller `stat`,
  `O_APPEND` and `O_EXCL`, `link` and `ftruncate`, with libc's wrappers.
  `src/c4ix/libc/tests/unixtest.c` tests them in `make test-libjs`;
- M7b, the compiler, is done (§7):
  - the preprocessor;
  - `(void)` and unnamed parameters;
  - `sizeof` of any expression and in constants;
  - function-pointer declarators and calls through any expression;
  - `goto`;
  - `enum` as a type anywhere;
  - static locals;
  - aggregate initializers, with `[i] =` and `.m =` designators, and
    `extern T x[]`;
  - another unit's functions in data (patch type -5, which c4rlink
    resolves);
  - `inline`, `restrict` and `__attribute__`, dropped before parsing;
  - struct assignment;
  - the P1 items: `__func__`, `__LINE__` and `__FILE__`, a global's
    address in an initializer, and local aggregate initializers (§7).
- The source is not vendored into the repository yet; that is M7e.
- 2026-11-21: nothing done on Busybox since. The games brought `sscanf`,
  `localtime` and `mktime` to libc (§5); M7d's other items, and M7e on,
  are as below.
- 2026-12-05: the first install is now the **network applets** (wget, nc,
  telnet, httpd, ping, nslookup), measured in §2.2, after N5 gave libc
  its sockets. They go beside C4IX's own tools, not in place of them. The
  14-applet configuration of §1 comes after. An MMU build, which forks,
  waits for fork (`docs/c4ix-mmu.md` §13).
- 2026-12-05: **the network applets are built and installed** (branch
  `c4pc-busybox`, worktree `~/git/c4-n5`): `/bin/busybox`, and
  `/usr/busybox/bin/{wget,nc,telnet,httpd,ping,nslookup}`, on the libjs
  images, the c4pc boot disk and the 64-bit disk. §2.3 says what it took;
  `src/tests/bbport/bbnet.sh` checks them over loopback in test-libjs (with
  and without the MMU) and test-c4ix-smp, and test-c4pc-outside and
  test-c4pc-net use them across machines and through the NAT.
- 2026-12-05: **section 9's open items** are closed: PIC calls through a
  function pointer, `#if` in `intmax_t`, `LONG_MAX` at 64 bits, and a real
  `alloca`.
- 2026-12-05: **an MMU build**, after C4IX's `fork` (`docs/c4ix-mmu.md`,
  "fork"): `/bin/busybox-mmu`, with its names in `/usr/busybox/mmu/bin`,
  built with `CONFIG_NOMMU` off. Where busybox re-executes itself, it
  forks; httpd serves about 85 times as many requests a second (section 9).
- 2026-12-05: **the full configuration** (§2.4, branch `c4pc-bb2`): section
  1's fourteen applets beside the network's six, in both builds. libc gained
  musl 1.2.5's regex, fnmatch and glob, wide characters, POSIX's `environ`
  and the file calls (§5). `src/tests/bbport/bbapps.sh` runs them under
  Busybox's own hush and compares with the host's Busybox, in test-libjs
  (busybox with the MMU and without, busybox-mmu) and test-c4ix-smp.

## 1. The target

- **Busybox 1.37.0**, the current stable release, licensed GPLv2. The
  vendored tree keeps its `LICENSE` and every file's own header.
  - Tarball: `https://busybox.net/downloads/busybox-1.37.0.tar.bz2`,
    2,565,764 bytes.
  - sha256 `3311dff32e746499f4df0d5df04d7eb396382d7e108bb9250e7b519b837043a4`,
    which matches the `.sha256` that busybox.net publishes beside it. That
    file comes from the same server, so the check proves the copy is intact,
    not that it is authentic. The GPG signature has not been checked.
- **Configuration:** `make allnoconfig`, then these 27 options set to `y`
  and `yes "" | make oldconfig`. The vendoring step commits the generated
  `.config` (§6).
  - `NOMMU`, `BUSYBOX`, `FEATURE_INSTALLER`
  - `SH_IS_HUSH`, `HUSH`, `SHELL_HUSH`
  - `HUSH_TICK`, `HUSH_IF`, `HUSH_LOOPS`, `HUSH_CASE`, `HUSH_ECHO`,
    `HUSH_EXPORT`, `HUSH_SET`, `HUSH_UNSET`
  - the applets `CAT`, `CP`, `ECHO`, `FALSE`, `HEAD`, `LS`, `MKDIR`, `MV`,
    `RM`, `TAIL`, `TRUE`, `WC` and `GREP`.

  There is no fork, so it is a **NOMMU** build: `CONFIG_NOMMU=y` sets
  `BB_MMU` to 0. That is the configuration Busybox ships for uClinux, and its
  shells, daemons and `vfork` paths are already written for it.
  `FEATURE_BUFFERS_USE_MALLOC` comes with `allnoconfig`.
- **Applets for the first install:** `sh` (hush; ash needs fork and is out),
  `echo`, `cat`, `ls`, `wc`, `true`, `false`, `mkdir`, `rm`, `cp`, `mv`,
  `head`, `tail` and `grep`.
- **Off:** everything that only adds surface:
  - line editing, job control and interactive hush;
  - long options;
  - users and groups (`FEATURE_LS_USERNAME`; on since 2026-12-09, for
    ftpd's LIST: section 10);
  - timestamps in `ls`;
  - SUID handling;
  - compressed usage text;
  - `sendfile`;
  - "NOFORK" applets;
  - LFS (large files).

## 2. How the gaps were measured

The compiler gaps come from `src/tests/bbport/`, a battery of 113 small
programs, one construct each, taken from what Busybox's source and its
`platform.h` use. gcc is the oracle: each probe is built with both, and c4lc
must print what gcc's build prints. To run it:

```
bash src/tests/bbport/run.sh            # all of them
bash src/tests/bbport/run.sh goto vla   # some of them
```

c4lc runs as `-O -conforming -P -I src/c4ix/libc/include`:
- `-P` is the preprocessor, which a Busybox build cannot do without.
- `-conforming` gives literals C's types. (It also chose C's escapes until
  2026-12-17, when they became C's without it too.)

**52 passed when this was written, 90 after M7b's first twelve steps,
and 97 after its P1 items (2026-10-20).** Every probe that still fails is
P2, apart from two that wait on libc's headers (`int_types_header`,
`setjmp`). `fn_arr_int` and `struct_init_fn` first kept a function in an
`int`, c4's old idiom, which gcc 14 and later reject; they now use typed
function pointers, as Busybox's tables do, so gcc can check them. It is a tracker and not a `make` gate yet. It
becomes one, in `make test-c4lc`, once it passes. The kernel and libc gaps
come from reading `src/c4ix/sys.c`, `vfs.c`, `loader.c` and `src/c4ix/libc`.

c4fc must match c4lc byte for byte (`make test-c4fc`). So every compiler item
below is done twice: in `src/c4sp/lisp/c4lc-*.lisp` and in `src/c4fc/*.f`. c4sc
is c4lc compiled, so it comes along by itself.

### 2.1 Checked against 1.37.0

The configuration in §1 was built on helios with gcc 15.2, out of tree
(`make O=…`). Then this was run:

```
python3 src/tests/bbport/bb-measure.py BUILD_DIR SRC_DIR
```

It reads the link map. What it found:

- **What links:** 67 units, 25,028 source lines before `#if`, and 64 KB of
  `-Os` x86-64 text. The stripped binary is 76 KB.
  - `shell/hush.c` is half of it: 12,365 lines and 25 KB.
  - Next come `libbb/xfuncs_printf.c`, `shell/shell_common.c`,
    `coreutils/ls.c` and `findutils/grep.c`, at 2–3 KB each.
- **What it imports:** 156 symbols, which become libc's list in §5.
  - c4rlink links whole units; it does not drop unused functions the way
    `--gc-sections` does. So every import of a linked unit must resolve, even
    those of functions that never run. `xfuncs_printf.c`, for one, brings in
    `socket`, `bind`, `listen`, `sendto` and `mmap`.
- **How often each construct appears** in the 67 units. This sets the
  priorities in §3:

| construct | uses | most in |
|---|---|---|
| `goto` | 195 | hush 112, appletlib 11, mv 10 |
| `(void)` parameter lists | 53, plus 57 in headers | everywhere |
| `__VA_ARGS__` | 22, plus 1,195 in headers | the generated `autoconf.h` alone defines one `IF_X(...)` per option |
| `defined(X)` | 22, plus 85 in headers | |
| `sizeof(*p)`, `sizeof x` | 24 | hush 16 |
| `static` locals | 19 | |
| 2-D arrays | **0 declarations.** The 19 the pattern found are `argv[i][j]`, indexing through a pointer to pointer, which c4 already does. | |
| `[i] =` designators | 18 | all in hush |
| function-pointer declarators | 13, plus 36 in headers | signals, recursive_action, `applet_main[]` |
| struct assignment | 3 | the pattern matched 9, of which 3 copy structs: libbb/time.c `*ptm = *lt;`, xfuncs.c `*newterm = *oldterm;`, hush `*ctx = *old;` |
| `inline` | 7, plus 46 in headers | |
| `alloca` | 5 | hush 2, getopt32 2, copyfd 1 |
| `setjmp`/`longjmp` | 2 | `vfork_daemon_rexec.c`, which links because of `prctl`, so it must resolve |
| `typedef enum` | 2 | hush |
| bitfields, `.x =` designators, statement expressions, case ranges, `typeof`, compound literals, `for (int …)` | **0** | |

  `asm` appears only in headers, as `barrier()`.
### 2.2 The network config (2026-12-05)

`src/tests/bbport/bbnet-config.sh` made it, from `allnoconfig`. It is now
`bb-config.sh`, with the fourteen applets too (§2.4):

- **On:**
  - `NOMMU`, `BUSYBOX`, `FEATURE_INSTALLER`, `LONG_OPTS`, `SHOW_USAGE`;
  - the applets `WGET`, `NC`, `TELNET`, `HTTPD`, `PING` and `NSLOOKUP`;
  - `FEATURE_FANCY_PING`, `NC_SERVER`, `NC_EXTRA`, telnet's `TTYPE` and
    `WIDTH`;
  - wget's long options, status bar, timeout and authentication;
  - httpd's ranges, `ETag`, `Last-Modified` and `Date`.
- **`SH_IS_NONE`.** `allnoconfig` names ash as `sh`, and oldconfig then
  settles on hush, which links all 12,365 lines of it.
- **Off:**
  - wget's https and ftp;
  - httpd's auth, CGI, proxy, gzip, setuid and IP lists;
  - the big nslookup, IPv6, and nc's 1.10 clone.

That is 31 options. It stays NOMMU: an MMU build forks, and C4IX has no
fork.

Built with gcc 15.2 out of tree, `bb-measure.py` says:

- **What links:** 49 units, 15,448 source lines, and 44 KB of `-Os` x86-64
  text. The stripped binary is 55 KB.
  - `networking/httpd.c` and `wget.c` are about 5 KB each.
  - Next come `libbb/xfuncs_printf.c`, `ping.c`, `appletlib.c` and
    `telnet.c`, at 2–3 KB each.
- **What it imports:** 155 symbols. `bb-measure.py` now checks them
  against all of libc's headers, N5's included. What libc lacks:
  - **glibc artifacts:** the `__*_chk` wrappers, `__isoc23_*`,
    `__errno_location`, `__stack_chk_fail` and `_GLOBAL_OFFSET_TABLE_`.
    C4IX's headers never produce them, but four of their plain names are
    missing: `vasprintf`, `mempcpy`, `strtoll` and `strtoull`.
  - **stdio's `*_unlocked`:** macros.
  - **signals:** `signal`, `sigaction`, the `sig*set` functions,
    `sigprocmask`, `sigsuspend`, `kill`, `raise`, `alarm`, `setitimer`.
  - **time:** `strftime`, `gmtime_r`, `nanosleep`, `settimeofday`.
  - **terminal:** `tcgetattr`, `tcsetattr`, `cfmakeraw`, `ttyname_r`.
  - **process and files:** `execvp`, `setsid`, `chroot`, `fchdir`,
    `readlink`, `realpath`, `mkstemp`, `symlink`.
  - **identity:** `geteuid`, `getegid`, `setuid`, `setgid`, `seteuid`,
    `setegid`.
  - **strings and options:** `strcasestr`, `strchrnul`, `getopt_long`.
  - **the rest:** `mmap`, `mallopt`, `prctl`, `if_nametoindex`.
  - **nslookup's resolver state:** `res_init` and `_res` (glibc's
    `__res_init` and `__res_state`). The small nslookup prints the server
    from `_res.nsaddr_list[0]`, and sets it for `nslookup HOST SERVER`.
- **Constructs the compiler lacks** (P2), in what links: one bitfield and
  one `typeof`. The `typeof` became a patch (§6); the bitfield needed none,
  as c4lc has bit-fields.
  - The bitfield is in ping.c's own `struct iphdr` (`ihl:4`).
    nslookup.c's other 25 are in its big version, which is off.
  - The `typeof` is in `libbb/duration.c`.
  - The four 2-D array matches are `argv[i][j]`, which c4 already does.

### 2.3 Built by c4lc (2026-12-05)

What it took, beyond the measured list (§2.2):

- **The compiler**, c4lc (c4fc where it has the feature: test-c4fc holds
  the two to the same preprocessor output):
  - `long long` literals in constant expressions (`BB_FATAL_SIGS`);
  - `offsetof` in constants: `&((T *)0)->m`, chains of `.` and `->`;
  - chains of `##`, and an empty operand of `##`;
  - blue paint that lasts: a macro's own name in its expansion is never
    expanded again, however it is reached (ping.c's `hostname`);
  - `#if` with a `long long` literal at 32 bits (`#if ULONG_MAX ==
    ULLONG_MAX`, xatonum.h);
  - an empty macro argument is an argument: applets.h's nested `IF_`
    macros left `__VA_ARGS__` in the expansion;
  - a word-sized local initialized from a `long long` at 32 bits gets its
    low word, not the long long's address (ping's average round trip).
- **The patches,** four (§6): `platform.h`'s block, `typeof`, statement
  expressions, and two variable-length arrays.
- **libc,** besides B3's list (§5): a socket's options follow `dup`,
  `dup2` and `F_DUPFD` (ping moves its raw socket to fd 0); `res_init`'s
  127.0.0.1 when no DNS server is set (nslookup printed "(null)");
  `read`'s `EAGAIN` with `O_NONBLOCK`, and stdio reading through `read`
  (wget reads its socket non-blocking through `fread`); `LLONG_MAX`,
  `LLONG_MIN`, `ULLONG_MAX`; a few socket option names.

The result: 50 units (49 linked by gcc, and `applets.c`). `busybox.c4r`
is 212,045 bytes at 32 bits (`-O`, `-g`) and 387,521 at 64; gcc's
stripped x86-64 binary is 55 KB. `tools/bb-build.sh` compiles the 50 in
about 45 s with four at once. The applets' `--help` texts are the host
build's, line for line.

### 2.4 The full configuration (2026-12-05)

`src/tests/bbport/bb-config.sh` adds section 1's applets to §2.2's: `HUSH`
(with `HUSH_TICK`, `_IF`, `_LOOPS`, `_CASE`, `_ECHO`, `_EXPORT`, `_SET`,
`_UNSET` and `_TEST`; no job control, history, functions or arithmetic),
`CAT`, `CP`, `ECHO`, `FALSE`, `HEAD`, `LS` (file types, `-R`, sorting,
times; no colours or user names), `MKDIR`, `MV`, `RM`, `TAIL`, `TRUE`,
`WC` and `GREP`. `SH_IS_NONE`: hush is named hush, and C4IX's `/bin/sh` is
its own. `MMU=1` makes the same with `NOMMU` off.

Both link the same 89 units: 548 KB (busybox) and 532 KB (busybox-mmu)
at 32 bits. What the step took:
- **libc** (§5): musl's regex, fnmatch and glob; wide characters;
  `environ`; mode macros, `getgroups`, `getrlimit`, `times`, `uname`,
  `ctime`, `strcoll`, `putenv`, errno's other names; and `readdir` from a
  snapshot, without which `rm -r` skipped entries.
- **The compilers** (c4lc and c4fc alike): `L'x'`, and a char array's
  string in braces (musl's).
- **The build:** `tools/bb-build.sh` gives every unit `autoconf.h` first,
  as Kbuild's `-include` does. hush tests `ENABLE_HUSH_CASE` before it
  has included it.
- **Patches 0005-0007** (§6).

### 2.5 Links (2026-12-13)

C4IX has symbolic links now (docs/c4ix-files.md, plan-basics F1), and
`bb-config.sh` adds `LN`, `READLINK` (with `FEATURE_READLINK_FOLLOW`, `-f`)
and `REALPATH`, in both builds. They brought in four units, ln.c,
readlink.c, realpath.c and libbb's isdirectory.c, and no patch.
test-c4ix-links runs `busybox ln -s`, `readlink`, `realpath` and `ls -l`
on a disk.

### 2.6 Times, modes and FIFOs (2026-12-13)

The basics plan's next steps add applets as C4IX gains what they need,
again with no patch:
- **F2, file times:** `TOUCH` (with `-d`, `-r` and `-t`) and `STAT` (with
  `-c`'s formats). C4IX keeps a file's modify, access and change times, and
  libc's `utimensat` family sets them. test-c4ix-times runs `busybox touch`
  and `busybox stat -c`.
- **F3, modes and owners:** `CHMOD`, `CHOWN` and `CHGRP`. C4IX stores and
  reports modes and owners; it does not yet check them (plan U).
  test-c4ix-modes runs all three.
- **F6, FIFOs:** `MKFIFO`. test-c4ix-fifo makes one with `busybox mkfifo`
  and reads it with `busybox cat`.
- **F7, file locks:** `FLOCK`. C4IX has `flock` and POSIX's record locks
  (`fcntl`'s `F_SETLK`, `F_SETLKW`, `F_GETLK`). test-c4ix-locks runs
  `busybox flock -n` against a lock another program holds.
- **F8, /proc/N:** `PS` (with `FEATURE_PS_WIDE`: `-w`, and its heading, which Busybox
  prints only with one of ps's options on), `PIDOF`, `PGREP` and `PKILL`, which read each
  task's `/proc/N/stat`, `status`, `cmdline` and `exe`. C4IX's own `ps`
  keeps `/bin/ps`; Busybox's is `busybox ps`. test-c4ix-procpid runs all four.

### 2.7 Users (2026-12-16)

plan-users' U4 (docs/c4ix-users.md) adds `ID`, `WHOAMI`, `GROUPS`, `LOGIN`, `ADDUSER`, `DELUSER`,
`ADDGROUP`, `DELGROUP` and `CHPASSWD`, and a **third build, `busybox-suid`** (`SUID=1
bb-config.sh`; `suid` to `bb-build.sh`; `suid` and `gensuid` in `FILES`): `SU` and `PASSWD` alone
with `FEATURE_SUID`, the one program in C4IX that is setuid root. Patches 0010 and 0011 (section
6). test-c4ix-users runs them all.

### 2.8 ash and configure's tools (2026-12-20)

For `./configure` on C4IX itself (helios `~/gate/plans/configure-investigation.md`):
the MMU build (`MMU=1 bb-config.sh`) adds `ASH` and the tools configure scripts call:
`SED AWK TR SORT UNIQ EXPR CMP DIFF CUT BASENAME DIRNAME UNAME MKTEMP PRINTF ENV SLEEP TEE
FIND XARGS INSTALL OD RMDIR COMM EGREP FGREP`, their units `mmu` in `FILES`.
ash forks, so it is in the MMU build alone, and it has math at 64 bits, aliases, getopts,
`command` and `echo`/`printf`/`test` built in. Job control, mail, the line
editor and history are left out: ash is for scripts here, and C4IX's own `sh`
stays `/bin/sh` and the login shell.

- `/bin/ash` and `/bin/ksh` are links to `/bin/busybox-mmu` (`ksh` because
  autoconf looks for one: patch `0015`). The tools are named only in
  `/usr/busybox/mmu/bin` (the manifest's `BUSYBOX_MMU`), and those C4IX
  has none of its own for in `/usr/bin` too (below); a configure run puts
  `/usr/busybox/mmu/bin` first.
- libc gained `mktemp`, `setbuf`, `WCOREDUMP`, a `getcwd(NULL, n)` that
  allocates (ash's first `pwd` had been empty, and configure stopped:
  "working directory cannot be determined"), and a working `setjmp` and
  `longjmp` (§5), since every `exit`, subshell and error of ash's
  longjmps.
- Patches `0015`-`0024` (§6). `0023` and `0024` were c4lc at 64 bits, whose
  `unsigned` wraps at 32 bits while its `int` is a word: an `unsigned` made
  an `int` there was never below 0, and `diff` of two files that differ
  hung. c4lc gives C's answer now (c4lc-design 14.27, 2026-12-20), and the
  two are gone.
- `make test-c4ix-ash` (test-c4pc runs it too) runs one script of what
  configure asks for, under ash on C4IX and the host's `sh` here, and wants
  the same lines, at 32 and 64 bits.
- **`ar`** too (configure's step 2, the same day), with `FEATURE_AR_CREATE`
  and long names, for the archives (`.a`) a package's Makefile builds;
  `c99`, `cc` driven as gcc is (`src/c4ix/user/cc.c`), links their members.
  Patch `0025` lets it take GNU ar's `u` and `s` (automake's `ARFLAGS` are
  `cru`), which do nothing. No `ranlib`: configure sets `RANLIB=:` when
  there is none. `make test-c4ix-c99` builds an archive with it.

## 3. The compiler

Priorities:
- **P0:** libbb or hush cannot compile without it, or the use is everywhere,
  too common to patch around.
- **P1:** some applets need it, and a local patch is possible but should not
  be needed.
- **P2:** a GNU extension that a config choice or a one-line patch avoids.
  Those patches stay in `third_party/busybox/patches/`, and each one is
  listed in §6.

### 3.1 Declarations and types

| probe | construct | today | P | why Busybox needs it |
|---|---|---|---|---|
| `void_params` | `int f(void)`; unnamed parameters, `int f(int, char *)` | **DONE** (M7b) | P0 | It is the declaration of nearly every function in libbb. |
| `fnptr_decl`, `fnptr_param`, `fnptr_typedef`, `cast_fnptr` | `int (*fp)(int)`, function-pointer parameters, typedefs and casts | **DONE** (M7b), with calls through any expression; `fnptr_typedef` now waits only on initializers | P0 | applet mains, `recursive_action` callbacks, `qsort` comparators, hush's builtin table |
| `fn_returning_fnptr` | `int (*pick(void))(void)` | CFAIL | P2 | none in this configuration |
| `applet_table`, `array_of_ptr_to_fn_in_struct_member_call` | a struct member that is a function pointer | **DONE** (M7b); both probes now wait only on aggregate initializers | P0 | hush's `struct built_in_command`, libbb's `llist`/action structs |
| `typedef_enum`, `enum_typedef`, `enum_var`, `enum_local_decl` | `typedef enum {…} t;`, `enum e v;` inside a function | **DONE** (M7b): `enum` is a type specifier anywhere | P0 | Option bitmasks (`OPT_x`), hush's parse states |
| `static_local` | a `static` local | **DONE** (M7b): a global named `FUNCTION.NAME` | P0 | Common in libbb: buffers, one-time state |
| `inline_only` | `inline` / `static inline` | **DONE** (M7b): dropped before parsing | P0 | `platform.h`'s `ALWAYS_INLINE`, many small helpers in headers |
| `attribute` | `__attribute__((…))` anywhere | **DONE** (M7b): every one but constructor and destructor is dropped before parsing (c4lc's `p:untag`, c4fc's `UNTAG`) | P0 | `NORETURN`, `FAST_FUNC`, `ALIGN1`, `PACKED`, `UNUSED_PARAM` on almost every prototype |
| `attr_macro_away` | `#define __attribute__(x)` | CFAIL: the lexer reserves the name | P2: nothing needs it now that the filter drops them |
| `restrict_` | `restrict`, `__restrict`, `__extension__` | **DONE** (M7b), with the same filter | P1 | a few libbb prototypes |
| `array2d`, `array2d_init` | `int g[3][4]`, `char t[][8] = {…}` | CFAIL | P2 | no declaration in this configuration's units (§2.1) |
| `struct_copy` | `a = b` for structs | **DONE** (M7b): an `MCPY` of the size, which needs no libc | P0 | libbb's `*ptm = *lt;`, hush's `*ctx = *old;` |
| `c4lc_alloca` | `alloca(n)` | **DONE** (O4, section 9): `__builtin_alloca`, by libc's `alloca.h` | P1 | 5 uses: hush, getopt32, copyfd. It started as `malloc` in the `platform.h` block, a small leak per call. |
| `bitfield` | `unsigned a : 3;` | CFAIL | P2 | 0 uses in this configuration |
| `struct_byval` | struct parameters and returns by value | CFAIL: "must be pointers" | P2 | rare. Patch it, or lower it to hidden pointers. |
| `for_decl` | `for (int i = …)` | CFAIL | P2 | 0 uses |
| `vla` | `char b[n]` | CFAIL | P2 | `FEATURE_BUFFERS_USE_MALLOC=y` avoids most uses; the rest get patched |
| `typeof_` | `typeof(x)` | CFAIL | P2 | 0 uses |
| `long_long` | `long long` | the word at 64 bits; two words on a 32-bit target since M8 (c4lc-design.md §14.7) | — | With LFS off, `off_t` fits in a word. `%lld` prints a word; on a 32-bit host it does not read a two-word argument yet. |

### 3.2 Initializers

| probe | construct | today | P |
|---|---|---|---|
| `strptr_arr`, `const_strptr_arr`, `const_arr` | `char *w[] = {"a", "b"}` | **DONE** (M7b) | P0 |
| `fn_arr_int` | an array of function addresses | **DONE** (M7b), for functions the unit defines | P0: the generated `applet_main[]` is exactly this |
| `struct_global_init`, `struct_arr_init_ints`, `struct_init_str`, `struct_init_fn`, `nested_struct_init` | struct and array-of-struct initializers with numbers, strings and function addresses | **DONE** (M7b), with brace elision | P0: every option, builtin and keyword table |
| `designated` | `[3] = 2`; `.x = 1` | **DONE** (M7b), both | P0 for `[i] =` (18 uses, all in hush); P2 for `.x =` (0 uses) |
| `extern_arr` | `extern const char t[];` without a size | **DONE** (M7b) | P0: `bb_msg_*`, `applet_names`, `bb_common_bufsiz1` are all declared this way |
| `c4lc_m7ext_*.c` | the address of a function in **another unit** inside data | **DONE** (M7b): patch type -5 (`C4R_PTYPE_DSYM`, a data byte offset and a symbol id) in the object, which c4rlink resolves to -3 or -4. A shared library's symbol in a program's data stays -5, and C4IX's loader writes its address (`link_dsyms`, 2026-12-28) | P0 for the link: `applet_main[]` sits in appletlib.c and names mains defined in each applet's file |
| `global_addr_var`, `global_ptr_init` | `int *p = &x;` and `char *p = buf;` in a global, a table or a struct, also of another unit's data | **DONE** (M7b): a data-to-data patch, or type -5 for extern data | P1 |
| `local_struct_init` | `struct pt p = {3, 4};` in a function, with any expressions, strings, nesting and designators | **DONE** (M7b): `MSET` zeroes the local, then each value is stored as the declaration runs; with enough constants they are copied from a template in the data instead (c4lc-design 14.14) | P1 |
| `compound_lit` | `(struct pt){3, 4}` | CFAIL | P2: 0 uses |

These were one piece of work, done in M7b: a general constant initializer
for data (c4lc-gen's `g:globalaggr`, c4fc's `AGG-*`).
- The initializer is a tree of numbers, strings, function names, braces
  and designators.
- It is walked against the type twice. The first walk places every string
  a pointer takes, before the global, as `char *s = "..."` always has.
- The second walk writes each value at its offset in the zeroed storage.
  A string pointer becomes a `-4` data-to-data patch where it lies, and a
  function address a `-3` data-to-code patch.
- A brace list of plain numbers keeps the old path, and its bytes are the
  same either way.

Getting c4fc to the same bytes found three old c4fc bugs, now fixed:
- **Unions were laid out as structs:** `x.c` of `union { int i; char c; }`
  was at 8, and `sizeof` was 16.
- **`extern T x[];` made an object of its own.** A later initialised
  definition made a second one, so code between the two read the wrong
  one.
- **String bytes were word-aligned:** a global initializer's string bytes
  were aligned to a word, where c4lc packs them after the previous
  global.

### 3.3 Expressions and statements

| probe | construct | today | P |
|---|---|---|---|
| `goto`, `label_only` | labels and `goto` | **DONE** (M7b) | P0: hush and libbb use `goto` for error exits throughout |
| `sizeof_var`, `long_long` | `sizeof(scalar variable)` | **DONE** (M7b) | P0 |
| `sizeof_expr`, `sizeof_deref`, `ptr_to_globals` | `sizeof x`, `sizeof(*p)`, `sizeof(G)` | **DONE** (M7b) | P0: `xzalloc(sizeof(*p))` is libbb's idiom, and `G` is `(*ptr_to_globals)` |
| (in `c4lc_m7.c`) | `sizeof(type)`, `sizeof("…")`, comparisons, `&&`, `\|\|` and `?:` in constant expressions | **DONE** (M7b) | P0: libbb.h's `char x[sizeof(off_t) == sizeof(uoff_t) ? 1 : -1]` |
| `offsetof` | `offsetof(T, m)` | **DONE** (M7b) as an expression: libc.h defines it | P0 |
| `neg_array_assert` | the size of a *struct* in a constant | CFAIL in c4lc, whose parser cannot lay out a struct; c4fc can | P2: no unit of this configuration does it |
| `func_name`, `line_macros` | `__func__`, `__LINE__`, `__FILE__` | **DONE** (M7b). Lines are logical: a backslash-newline does not advance them, so after one `__LINE__` is short of gcc's | P1 |
| `builtin_expect` | `__builtin_expect` | CFAIL | P2: `likely()`/`unlikely()` can be defined away in `platform.h` |
| `statement_expr` | `({ … })` | CFAIL | P2: 0 uses outside headers |
| `case_range` | `case 'a' ... 'z':` | CFAIL | P2: 0 uses |

Already right (52 probes):
- unions, flexible array members, multi-declarators, `char`/`short`/unsigned
  arithmetic;
- `const`/`volatile` locals, `do`/`continue`, switch fall-through, the comma
  and `?:` operators;
- string concatenation, `void *` arithmetic, pointer-to-pointer, arrays of
  structs and their pointer arithmetic;
- character escapes.

A function value is already a word that any `int` can hold and call
(`int f; f = twice; f(21)` works). So function-pointer declarators are
parsing work; code generation needs nothing new.

### 3.4 The preprocessor

| probe | construct | today | P |
|---|---|---|---|
| `if_defined`, `if_defined_only` | `#if defined(X)` | **DONE** (M7b). It was always false. | P0 |
| (in `c4lc_pp.c`) | `#if 1` / `#elif 1` / `#else` | **DONE** (M7b). The `#else` arm ran as well. | P0: a silent miscompile |
| `va_macro`, `ifdef_func_macro` | `#define F(...) __VA_ARGS__`, `args...`, `, ##args` | **DONE** (M7b) | P0: the generated `autoconf.h` defines every `IF_FEATURE_X(...)` this way |
| (in `c4lc_pp.c`) | a macro that expands to a call of its own name | **DONE** (M7b), blue paint. It looped before. | P0: hush's `msg_and_die_if_script` |
| `include_quote` | `#include "x.h"` relative to the including file | **DONE** (M7b) | P1 |
| — | `#__VA_ARGS__` with commas | spaced as `a , b`, where gcc gives `a, b` | P2: both preprocessors join with single spaces |
| `int_types_header`, `setjmp` | `<stdint.h>`, `<inttypes.h>`, `<setjmp.h>` from libc's headers | missing from `src/c4ix/libc/include` (`include/stdint.h` exists, from M4) | P0 for `stdint.h`, a libc item |

Already right: `#pragma` (ignored), `#error`/`#warning` in skipped code,
`#elif`, `!`, `&&`, arithmetic in `#if`, an undefined name as 0, `#undef`,
nested function-like macros, `#` and `##`, and line continuations.

## 4. The kernel

C4IX had 29 syscalls (`src/c4ix/include/c4ix_user.h`) when this was
written, and 32 by M7c. Busybox's NOMMU build needs these as well. M7c
added eight, `SYS_VFORK` to `SYS_ENVIRON` (232–239), for the rows marked
done; docs/c4ix-design.md §6 has the design:

| need | before M7c | now |
|---|---|---|
| **`vfork` + `execve`** | `SYS_SPAWN(path, argc, argv)` only; no way to run code in the child between creating it and starting the program | **DONE**, §4.1. P0: hush runs every pipeline and redirection through this pattern, and re-execs itself for subshells |
| **an environment for children** | none; libc's starts empty | **DONE**: `execve`'s `envp` is copied into the task the way `SYS_SPAWN` copies argv, a spawned child gets its spawner's, and libc's `getenv` reads it in (`SYS_ENVIRON`). libc's `environ` is M7d's. P0: `export` |
| **`lseek`** | the open file has a `pos`, but there is no syscall; libc returns `ESPIPE` | **DONE**: `SYS_LSEEK` for RAM files and lazy disk files, past the end too. P0: `tail`, `head -c`, `cp`'s holes |
| **`fstat` and a fuller `stat`** | `stat(path)` gives type, size, program flag and mtime | **DONE**: `SYS_FSTAT`, and `SYS_STAT` writes as many words as asked: `st_ino` (the vnode's number), `st_dev`, `st_nlink` and a mode, made up: 0755 for directories and programs, 0644 otherwise; uid/gid are 0. P0 |
| **`O_APPEND`, `O_EXCL`** | libc emulates `O_APPEND` by rewriting the file | **DONE**: real flags in `sys_open`. P1 |
| **`waitpid` with `WNOHANG` and a status** | `SYS_WAIT` blocks and returns the exit code | **DONE**: `SYS_WAITPID`, a child or any, with `WNOHANG`; libc encodes `(code & 255) << 8`, or the signal number for a `kill`ed task. P0 for hush |
| **`getppid`** | the parent is in `SYS_TASKINFO`'s record | libc only (M7d). P1 |
| **links** | none | **DONE**: `SYS_LINK`, a second name for the same vnode, so `busybox --install` can make `/bin/ls`. §5 |
| **signals** | `SYS_KILL` cancels a task; there are no handlers | `signal`/`sigaction`/`sigprocmask` as libc stubs that record handlers and never deliver. With job control and interactive hush off, nothing waits on a signal. P1 |
| **termios, `ioctl(TIOCGWINSZ)`** | none | stubs: `ENOTTY` and an 80×25 terminal. P2 with line editing off |
| `chmod`, `fchmod`, `chown`, `umask`, `utime` | none | succeed and do nothing (the VFS has no owners or modes), except `utime`, which can set the vnode's mtime. P1 (`cp -p`). (2026-12-13: stored and reported, §2.6) |
| `readlink`, `symlink`, `lstat` | none | `lstat` is `stat`; `readlink` fails with `EINVAL`; `symlink` fails with `EPERM`. P1. (2026-12-13: real symbolic links, docs/c4ix-files.md) |
| `ftruncate`, `rmdir` | `O_TRUNC`; `rmdir` is `unlink` | **DONE**: `SYS_FTRUNCATE(fd, len)`, and libc's `truncate` over it. `unlink` already refused a non-empty directory. P1 |
| 64 fds per task (`FD_MAX`; 16 until 2026-10-29) | | Enough for the first install; hush keeps a few saved fds per redirection. |

### 4.1 vfork and exec

On a machine without an MMU, `vfork` means the child borrows the parent's
memory and stack until it calls `execve` or `_exit`, and the parent waits
until it does. C4IX already runs every task in one address space, so this is
the natural model. As built in M7c (`sched_vfork`, `sys_execve`):

- `SYS_VFORK` makes a task that shares the parent's image, heap and library
  data, and gets a copy of the fd table, close-on-exec descriptors too.
  The parent is parked in `TS_VFORK` until the child execs or exits. Then
  the parent's vfork returns the child's id. The child's allocations are
  the parent's: the kernel's allocator follows vfparent to the parent's
  heap (umem_alloc, task_ualloc), as it does for a thread's
  (docs/c4ix-threads.md, which builds threads on this).
- **Not the parent's stack, after all.** The plan was for the child to run
  on the parent's stack, below the `vfork` frame, as on a register
  machine. On this stack machine the caller F keeps its expression
  temporaries there: in `pid = vfork()`, the address of `pid` was pushed
  before the call. The child's first call would overwrite them, and
  `vfork`'s return address. So the child gets a stack of its own, and the
  trap returns it from `vfork` straight into F: pc is `vfork`'s return
  address, bp is F's frame in the parent's stack, and sp is in the new
  stack, over a copy of what lay between `vfork`'s frame and F's. F's
  locals are still the parent's own, which Busybox's `spawn()` relies on
  (the child's `failed = errno`), and the parent's stack below F is never
  touched.
- So libc's `vfork` executes the syscall itself, through no helper: the
  kernel takes the frame that executed it to be `vfork`'s. The usual rule
  holds, and Busybox's NOMMU code keeps it: the child must not return from
  the function that called `vfork`.
- `SYS_EXECVE(path, argv, envp)` loads a new image for the calling task: a
  fresh stack, the same fds minus close-on-exec, and the same id. If the
  task was a vfork child, it then releases the parent. A failed exec
  changes nothing.
- The child's image is borrowed, so its `_exit` frees nothing of the
  parent's. A parent killed meanwhile takes the child with it.

Libraries under D2 need nothing new. A vfork child shares the parent's libc
data, which is what vfork means, and `loader_switch` already repoints it
for whichever task runs.

`spawn` stays: it is what C4IX's own programs use, and libc's `posix_spawn`
can be built on it.

### 4.2 For the network applets (2026-12-05)

- **`SYS_ALARM` (271), `(ms, interval_ms)`:** a timer per task, checked
  by the scheduler beside the sleep deadlines, that sends SIGALRM, and
  again every `interval_ms` (setitimer's `ITIMER_REAL`). It returns the ms
  that were left. SIGALRM with no handler is ignored: still only SIGINT,
  SIGTERM and SIGKILL end a task, unlike POSIX.
- **`/dev/null`:** reads end at once, writes are swallowed.
- **`/proc/self/exe`** (and `/proc/<pid>/exe`): each task keeps the path
  of the image it was spawned or exec'd from, and `open`, `execve` and
  `readlink` (`SYS_READLINK`, 272) of it give that image. Busybox's NOMMU
  `re_exec` runs itself so: httpd for each connection, and daemonizing.
- **A signal a task sends itself without the MMU** (`raise`, `kill` of
  its own pid) is delivered in the same trap, whose frame is on the task's
  own stack. The handler's frame now goes `CK_DELIVER_GAP` words below the
  delivering function's, where it used to overwrite it.

`unixtest` has a line for each, with and without the MMU.

## 5. libc

`/lib/libc.c4s` has about 140 functions (`src/c4ix/libc/README.md`). The
configured build imports 156 symbols (§2.1). 99 are not in `libc.h`:

- **24 are artifacts of glibc's headers,** and C4IX's headers never produce
  them:
  - the `_FORTIFY_SOURCE` `__*_chk` wrappers;
  - C23's `__isoc23_strtol` and the rest;
  - `__errno_location` and `__stack_chk_fail`.

  Their plain names, however, are real needs:
  - `vasprintf`, `mempcpy`, `strtoll`, `strtoull`, which are missing
    (`sscanf` came with Doom, 2026-10-23);
  - `dprintf`, `memmove`, `vsnprintf`, which are already in libc.
- **Five `*_unlocked` stdio names and `major`/`minor`** are macros over
  libc's existing functions in the headers.
- **The rest, about 75, are real.** These are to be implemented (M7d).
  Of them, `vfork`, `execv`, `execve`, `wait`, `waitpid`, `fstat`,
  `lstat` and `link` exist (M7c), and `localtime` and `mktime`
  (OpenTyrian's, 2026-10-23):
  - **strings:** `stpcpy`, `strchrnul`, `strsep`, `strcasestr`, `putenv`,
    `realpath`, `mkstemp`;
  - **time:** `gettimeofday`, `localtime`, `mktime`, `strftime`;
  - **process:**
    - `vfork`, `execv`, `execve`, `execvp`, `wait`, `waitpid` and its `W*`
      macros;
    - `environ`, `getppid`, `setsid`, `raise`;
  - **files:** `fstat`, `lstat`, `fcntl` (`F_GETFD`/`F_SETFD` over
    `SYS_CLOEXEC`, and `F_DUPFD`), `link`, `utimes`, `poll` (pipes and the
    console, over `SYS_AVAIL`);
  - **patterns:** `fnmatch`, `glob`, `globfree`, `regcomp`, `regexec`,
    `regerror` (below).
- **Stubs**, to be written, which succeed or fail with an honest errno:
  - **signals:** `signal`, `sigaction`, `sigprocmask`, `sigsuspend` and the
    six `sig*set` functions. They record the handlers and never deliver.
  - **identity:** `geteuid`, `getegid` (0); `setuid`, `setgid`, `seteuid`,
    `setegid`, `chroot`.
  - **metadata:** `chmod`, `chown`, `lchown`, `umask`, `mknod`,
    `readlink`, `symlink`, `fchdir`.
  - **terminal:** `ioctl`, `tcgetattr`, `tcsetattr`, `ttyname_r`.
  - **resources:** `getrlimit`/`setrlimit`, `settimeofday`, `mallopt`,
    `prctl`, `mmap`.
  - **network:** `socket`, `bind`, `listen`, `sendto`. Real since N5
    (below).

  None of these runs in the configured applets. They are there because
  c4rlink links whole units.

**Since N5 (2026-12-05, docs/c4pc-network.md):** BSD's sockets and
`netdb.h` are real, not stubs. So are `fcntl` (`F_GETFL`/`F_SETFL`,
`F_GETFD`/`F_SETFD`, `F_DUPFD`, over the kernel's SYS_FCNTL), `poll`,
`select`, `gettimeofday`, and `ioctl` for `FIONBIO` and `FIONREAD` (any
other request is `ENOTTY`, the terminal's included). `poll.h`,
`sys/ioctl.h`, `sys/select.h`, `sys/time.h` and the socket headers exist.

**Since B3 (2026-12-05), for the network applets:** `src/c4ix/libc/posix.c`
has real signals (`sigaction`, `signal`, `kill`, `raise`, `alarm`,
`setitimer`, `sigprocmask` and `sigsuspend`, `pause`, `nanosleep`; a
handler runs as C4KE's are, on the task's stack, and a blocked call goes
on afterwards, as `SA_RESTART` has it -- since 2026-12-09, a read a
handler without `SA_RESTART` interrupts gives -1 and `EINTR` instead, so
Ctrl-C ends `passwd`), termios over the console's raw mode (and, since
2026-12-09, its lines not echoed: `passwd`'s password; `getpass`), `execvp`, `getppid`, `readlink`, `realpath`, `mkstemp`, `strftime`,
`gmtime_r`/`localtime_r`, and honest stubs for identities, `chroot`,
`symlink`, `mmap` (`MAP_FAILED`) and `setjmp`/`longjmp` (`longjmp`
aborts). string.c, stdlib.c and stdio.c gained `strchrnul`, `stpcpy`,
`mempcpy`, `strsep`, `strcasestr`, `strtoll`, `strtoull`, `vasprintf`;
unix.c `getopt_long`; netdb.c `_res` and `res_init`. The headers are
`signal.h`, `termios.h`, `setjmp.h`, `stdint.h`, `inttypes.h`, `paths.h`,
`libgen.h`, `pwd.h`, `grp.h`, `resolv.h`, `arpa/telnet.h`, `net/if.h`,
`netinet/ip.h`, `netinet/ip_icmp.h` and a few more. B5's fixes are in
§2.3. What was left of this section, hush's and grep's `fnmatch`, `glob` and
`regcomp`, is musl's now (below, 2026-12-05).

Not needed after all: `memrchr`, `strverscmp`, `strsignal`, and
`basename`/`dirname` (libbb has its own `bb_basename`).

- **Patterns:**
  - `fnmatch` and `glob`, for hush's globbing.
  - **`regcomp`/`regexec`**, for `grep`. This is the largest piece. The
    candidates are musl's TRE-based regex (MIT, about 3,500 lines) or a
    small Thompson-NFA BRE/ERE. Either one is also a good workout for
    c4lc's §3 features. **Done (2026-12-05):** musl 1.2.5's
    `src/regex`, in `src/c4ix/libc/musl/` (its README), as libc's units
    `regcomp`, `regexec`, `tremem` and `fnmatch` (which has glob). They
    see `size_t` unsigned, as musl does: musl's `(size_t)-1` is "no
    limit", and libc's own `size_t` is an `int`. `wchar.c` gives them
    wide characters in the C locale, a byte each.
    `src/c4ix/libc/tests/regextest.c` matches glibc's answers, but for one
    error code POSIX leaves open.
- **Headers:**
  - `stdint.h`, `inttypes.h` (`PRIu64` and the rest map to word formats),
    `setjmp.h`, `signal.h`, `sys/wait.h`, `sys/ioctl.h`, `termios.h`,
    `poll.h`, `paths.h`, `libgen.h`, `fnmatch.h`, `glob.h`, `regex.h`.
  - Each one declares only what exists. A use of anything else must fail at
    link time, not misbehave at run time.
- (`games/quake/source/qg-jmp.c` is a working `setjmp` and `longjmp` for the VM, by two
  `LEV`s, for whatever comes to need them in libc.)
- **`setjmp`/`longjmp`:** they must link, because `vfork_daemon_rexec.c` is
  linked, and it is linked because of `prctl`. They need not work with
  NOFORK applets off, since `die_jmp` is used only there.
  - A stub that aborts with a message is enough for M7f.
  - A real one is a trap that restores pc, sp and bp, so it is a kernel item
    too.
  - **Done without the kernel (2026-12-20, §2.8):** libc's are qg-jmp.c's
    two LEVs, for ash, whose every `exit`, subshell and error longjmps.
    `setjmp` works only as a whole condition (`include/setjmp.h`), so
    `0016` and `0022` rewrite ash's and test's `x = setjmp(b)`.

## 6. The build

- **Vendoring:** a script, `tools/bb-vendor.sh`, unpacks the pinned tarball
  and checks its sha256. It copies into `third_party/busybox/` only the files
  the configuration compiles, plus `LICENSE`, `README` and `AUTHORS`. That is
  the 67 `.c` files of §2.1 and the headers they include, so the 20 MB
  unpacked tree is not committed for 14 applets.
  - The generated headers are committed beside them: `autoconf.h`,
    `applets.h`, `applet_tables.h`, `bbconfigopts.h`, `common_bufsiz.h`,
    `NUM_APPLETS.h` and `usage.h`. Building never runs Kconfig.
  - The `.config` is committed too, so they can be regenerated on a host
    with gcc.
- **Patches:** `third_party/busybox/patches/NNNN-*.patch`, applied by the
  vendor script, each with a line in this file's table below. The goal is
  only P2 items. A P0 or P1 item gets fixed in the compiler, the kernel or
  libc instead.
- **`platform.h`:** an `#ifdef __c4__` block (the preprocessor already
  predefines `__c4_inttypes__`; c4lc gains `__c4__`).
  - It defines `FAST_FUNC`, `ALIGN1`, `barrier()` (an `asm` statement in
    Busybox), `likely`/`unlikely` and the byte-order macros.
  - It undefines the gcc-only paths.
- **Host build:** a Makefile target, `busybox.c4r`, mirrors Busybox's
  Kbuild list.
  - Each unit is compiled with `c4lc -O -conforming -fno-builtin -c -P -I
    third_party/busybox/include -I src/c4ix/libc/include`.
  - The link is `c4rlink *.c4o -l libc.c4s -o busybox.c4r`.
  - `build-images.sh` ships the result, and the manifest lists it.
- **In-machine build:** a `BUILD.B4K`, so b4ke can rebuild it inside C4IX
  with c4sc. That is a stretch goal: today's in-machine rebuild of about 30
  images takes 250–400 s, and Busybox is larger than all of them together.

### Patches

| patch | why |
|---|---|
| `0001-platform-c4lc` | `platform.h`'s `__c4__` block: `autoconf.h` included, `__attribute__` dropped, the `HAVE_` features libc lacks undefined, and, until O4 (section 9), `alloca` as `malloc` |
| `0002-duration-no-typeof` | `libbb/duration.c`'s `typeof` |
| `0003-no-statement-expressions` | `({ ... })`: `APPLET_INSTALL_LOC` as a conditional; `isblank`, `iscntrl`, `isspace` as static functions; `xvfork()` as `bb_c4_xvfork(vfork())` (a C4IX vfork child has a stack of its own and returns from vfork into the caller, so the call is safe); `barrier()` as nothing |
| `0004-no-vla-c4lc` | the variable-length arrays in `libbb/progress.c` (a fixed 1000 bytes) and `httpd.c` (`xmalloc`) |
| `0005-hush-label-before-case` | hush's goto label `case_SPECIAL_VAR_SYMBOL` just before a case label: the two swapped, which mark the same place. c4lc and c4fc take a case label only as the switch's own statement |
| `0006-environ-macro` | `libbb.h` declares `environ` only where it is no macro. libc's was one, `(*__c4ix_environ())`, until the editors' E2 (2026-12-11) made it a variable, which the loader hands programs as it does `stdin`: the guard is harmless since |
| `0007-hush-nofork-if` | hush's NOFORK branch under `#if`, not `if`: its condition is a constant 0, and c4lc and c4fc fold no constant condition in a function that has labels, so `run_nofork_applet`, not built, was called |
| `0008-procps-fn-param` | `libbb/procps.c`'s `get_cached` takes a parameter of function type, `char* x2x_utoa(uid_t id)`, which C adjusts to a pointer; c4lc and c4fc take only the pointer declarator, `(*x2x_utoa)(uid_t id)`. The unit came with `FEATURE_LS_USERNAME` (2026-12-09, section 10) |
| `0009-ps-no-vla` | `procps/ps.c`'s variable-length line, allocated (plan-basics F8) |
| `0010-adduser-home-0700` | a home is 0700, not 02755, and a directory that is there already is left alone (plan-users' U4) |
| `0011-users-want-the-mmu` | without the MMU, `su` and `login` to anyone but root refuse, and `id` says "(no memory protection)" (U4) |
| `0012-login-no-elvis` | `login.c`: GNU C's `?:`, and a call of `run_login_script`, not built, under a constant condition |
| `0013-utoa-any-word` | `utoa` picks its first power of ten by `UINT_MAX`, which libc gives as 32 bits where `unsigned` is 64: it was never set there, and `adduser` made a group 563 for user 1000 |
| `0015-ksh-is-ash` | the name `ksh` runs ash (configure-investigation decision 1): `find_applet_by_name` maps it, since ash is no `ksh` applet in 1.37.0 |
| `0016-ash-c4lc` | `ash.c`: four `?:` spelled out, `cvtnum`'s variable-length buffer given its largest size, and six `x = setjmp(b)` made `x = 0; if (setjmp(b)) x = 1;` (every longjmp of ash's gives 1; §5's setjmp) |
| `0017-xargs-no-statement-expression` | `xargs.c`'s `ISSPACE` as a static function |
| `0018-find-no-vla` | `find.c` takes its `alloca` path, as `USE_PORTABLE_CODE` has it, not a variable-length array |
| `0019-awk-rand-15-bits` | awk's `rand()` builds its 53 bits from four of libc's 15-bit `rand`s; it had a case for 31 bits only |
| `0020-sort-month-no-strptime` | `sort -M` reads the month by a `strncasecmp` over the twelve names, not `strptime` (libc has none) |
| `0021-sed-clean-up-if` | `sed.c` registers `sed_free_and_close_stuff` with `atexit` only where it is built (`FEATURE_CLEAN_UP`) |
| `0022-test-setjmp-condition` | `test.c`'s `res = setjmp(leaving)` made a condition, as in `0016` |
| `0025-ar-u-and-s` | `ar` takes GNU ar's `u` and `s` and does nothing with them: automake's `ARFLAGS` are `cru`, and `ar rcs` is common. C4IX has no archive index, and `c99` links members as ld does without one |
| `0027-login-raw-username` | `login` reads the user name with a raw `read(0)`, as the password is read: stdio for the name, then a raw read for the password, left the read blocked on the console (plan-users U7). Until 2026-12-27 an edit in the vendored tree, which a re-vendor dropped |
| `0028-uptime-sysinfo-c4ix` | `uptime` includes `<sys/sysinfo.h>` on C4IX as on Linux: libc's `sysinfo` reads `/proc/uptime`, `/proc/loadavg` and `/proc/meminfo` |
| `0029-timeout-parent-id` | `timeout` under NOMMU: the id of the task to end taken before the vfork (not `getppid()` in the vfork child, which named another task), and the re-exec'd grandchild given `TIMEOUT [OPTIONS] -pN SECS PROG`, a list of its own. Upstream's puts `-pN` in PROG's place, after `getopt32`'s `+` has stopped at SECS, so it was taken for the program and nothing was timed |
| `0030-less-keys-desktop-terminal` | `less`'s keys where the terminal is no pty: C4IX's libc names any such terminal `/dev/tty` (the console, the desktop Terminal's pipes, which have no `/dev/tty` of their own), so there they are a `dup` of stdin when stdin is that terminal (`less FILE` puts the file on fd 0) |
| `0031-less-lineno-word` | `less` keeps each line's number in the `sizeof(uint32_t)` bytes before it, not 4: C4IX's `uint32_t` is a word, 8 bytes at 64 bits, and the store wrote over the line's first 4 bytes, so every line showed empty |
| `0026-ar-size-limit-unsigned` | `ar`'s size limit `MAX10CHARS`, `UINT_MAX-1` in an enum, compared as a `long long` literal (4294967294 at 32 bits): an enum constant is an `int` (C99 6.7.2.2), so it was -2, and with plan-2gb A4's 8-byte `off_t` at 32 bits every member was "bigger than ar can handle" (gcc makes the constant unsigned) |
| `0033-time-elvis` | `time`'s default format, `getenv("TIME") ? : default_format`, written out: c4lc does not take gcc's `?:` with its middle left out ("bad expression"; C99 has no such form). plan-shtools, 2026-12-31 |
| `0034-platform-le32-c4lc` | `get_unaligned_le32`, `get_unaligned_be32`, `get_le32` and `move_from_unaligned32` put the four bytes together, in functions: they were gcc statement expressions (unxz's `xz_dec_stream.c`: "bad expression"), and C4IX's `uint32_t` is a word, 8 bytes at 64 bits, which their 4-byte `memcpy` filled only half of (gunzip's trailer, `od` and `hexdump`); and `bb_bswap_64` is libc's `bswap_64` at 32 bits too (`sha512sum`): `bb_bswap_64.c` is no unit the 64-bit host builds link. plan-shtools, 2026-12-31 |
| `0035-dd-bs-max-signed-size` | `dd`'s largest block is `LONG_MAX`: C4IX's `size_t` is signed, so `((size_t)-1L)/2` was 0 and every `bs=` was "not in 1..0 range". plan-shtools, 2026-12-31 |
| `0036-unzip-headers-c4lc` | `unzip`'s local, central-directory and end-of-directory headers filled field by field from the bytes read (`FIX_ENDIANNESS_*`): c4lc has no packed structs, so the fields were not at their bytes' offsets, and `uint32_t` is 8 bytes at 64 bits; the central directory's fields copied into the local header's one by one; the `BUG` size checks left out. plan-shtools, 2026-12-31 |

The re-vendor of 2026-12-31 (plan-shtools, the user's three groups) added,
to both builds: `pwd`, `kill`, `killall` and `test` (with `[` and `[[`),
which `c4ix-sh` has only as builtins, and a builtin is not what a program
can run (perl's `` `pwd` `` and `Cwd`'s `/bin/pwd`, `find -exec test`,
`xargs kill`): those three and `[` are in `/bin`. In `/usr/bin`: `dd`, `du`,
`cksum`, `sum`, `md5sum`, `sha1sum`, `sha256sum`, `sha512sum`, `base64`,
`nohup`, `tty`, `yes`, `nproc`, `printenv`, `which`, `time`, `truncate`,
`link`, `unlink`, `tac`, `rev`, `fold`, `paste`, `nl`, `expand`, `unexpand`,
`split`, `strings`, `hexdump`, `xxd`, `watch`, `cal`, `factor`, `tsort`,
`usleep`, `logname`, `shuf`, and `gzip`, `zcat`, `bzip2`, `bunzip2`, `bzcat`,
`unxz`, `xzcat`, `unzip`, `cpio` and `patch`. `gunzip` stays C4IX's
`/bin/gunzip` (Busybox's is in `/usr/busybox/bin`). Busybox has no `join` or
`pathchk`. `test-c4ix-shtools` runs each on fixed inputs at 32 and 64 bits
(`src/c4ix/tests/shtools.sh`, by `/bin/ash`; `shtools.xz` and `shtools.zip`
are its data, which nothing in C4IX makes).

At 64 bits with ILP64, c4lc's default (`int` a word: plan-lp64), `md5sum`,
`sha1sum`, `sha256sum`, `gzip` and `zcat` (and Busybox's own `gunzip`) are
wrong: their hashes and crc are 32-bit arithmetic that has to wrap. So the
default 64-bit disk leaves their names out (`src/c4pc/busybox-ilp64-off.txt`,
read by `src/c4pc/disk64.sh` and `test-c4ix-shtools`, which checks that
they are absent there); with `PORTS_LP64=1`, Busybox LP64, they are in and
right (`make PORTS_LP64=1 test-c4ix-shtools`). Put them back -- take the
file away -- when LP64 is the 64-bit disk's default.

The re-vendor of 2026-12-27 (plan-shell D11) added `timeout`, `seq`, `less`,
`uptime`, `reset`, `clear` and `stty` to both builds (`src/tests/bbport/bb-config.sh`),
in `/usr/bin` from the NOMMU one, with `/usr/bin/more` a script that runs
`less` (Busybox names an applet by its name, so a link would not do).
`reset` runs `stty sane` through Busybox's own `stty` (`stty_main`);
`/bin/stty` stays C4IX's. allnoconfig had left `FEATURE_LESS_MAXLINES` at 0,
and `less` kept one line: `bb-config.sh` sets Busybox's default. C4IX's
`termios.h` gained `FLUSHO`, and its `V*` indexes are `#define`s now, for
`stty`'s `#if VSWTCH == VSUSP`. The MMU build's `timeout` cannot run on
C4IX (it forks in a vfork child); `/usr/bin/timeout` is the NOMMU build's,
with the MMU or without. On the desktop Terminal, `less FILE` pages, and
`cmd | less` cannot take keys (no `/dev/tty` there). For `less` there,
libc's `tcsetattr` on a terminal that is no pty writes its mode escape to
stdout when the descriptor itself cannot be written (a `dup` of the
Terminal's keys), as it did for fd 0.

`0023-isqrt-below-zero` and `0024-diff-unsigned-to-int` (2026-12-20) were
`isqrt`'s `(int)shift >= 0` and `diff.c`'s `c[j] = -serial` and
`line_compar`'s differences of two `unsigned`s, each wrong at 64 bits until
c4lc made an `unsigned` an `int` as C does (c4lc-design 14.27): removed
the same day, diff as upstream has it. `0025` keeps its number, so no
number means two patches.

`0014-difference-below-zero` went too (2026-12-23): each of its `(int32_t)`
casts is an `unsigned int` made an `int` (`tail`'s `nwrite -= count - seen`,
`process_escape_sequence`'s `(int)d`, `progress`'s `(int)elapsed`, `ftpd`'s
`(int)(monotonic_sec() - end_time)`, `ping`'s `(int)n`, `read -t`'s
`timeout = end_ms - ...`), which c4lc now gives C's answer at 64 bits.
Re-vendored without it; test-c4ix-tail holds `tail -c +N`, `ftpd -t 1`,
`ping -w 2` and `echo -e '\x4@'` at 32 and 64 bits.

`make test-c4ix-tail` (2026-12-17; test-c4pc runs it too) holds `tail` against
the host's at 32 and 64 bits: 90 answers, of files and of pipes; `ftpd
-t 1` through a transfer of some seconds; and `ping -w 2`. At 64 bits
20 of the 90 had been wrong: `-c +N` (patch `0014`'s, since gone), and every `tail` by lines of a
file, or by more bytes than it has (libc's `off_t` was an `int`:
src/c4ix/libc/README.md).

**As built (2026-12-05):** `tools/bb-build.sh BITS LIBC OUT OBJDIR
[CONFIG]` is the host build. CONFIG is `nommu` (the default), `mmu` or `suid`;
each has its generated headers, in `gen/`, `gen-mmu/` and `gen-suid/` (out of
`include/`, since `platform.h` includes `autoconf.h` beside itself), and
`FILES` says which units are whose (`unit`, `nommu`, `mmu`, `suid`). It compiles
every unit with c4lc (`-O -conforming -fno-builtin -funsigned-char -D
__c4__`, at 32 bits by c4sc-host32 or 64 by c4sc-host), each through a
wrapper that includes `autoconf.h` first, and links them against a
`libc.c4s`.
It compiles again only when the vendored tree, libc's headers or the
compiler changed, and links again when libc did. build-images.sh calls it
for the images (objects in `images/build-busybox`), `src/c4pc/disk64.sh`
for the 64-bit disk, and the Makefile for the c4pc boot disk, against
that tree's libc.

The program is `/bin/busybox` (`c4ix-busybox.c4r`, in `BIN_ALL`), and
`/bin/busybox-mmu` beside it. Their applets' names are links in
`/usr/busybox/bin` and `/usr/busybox/mmu/bin`, from the manifest's
`BUSYBOX` list (all twenty), not `busybox --install`, and off the default
PATH: C4IX's own `ls`, `cat`, `ping`, `nc` and the rest keep their names
in `/bin`. `PATH=/usr/busybox/bin:$PATH` puts Busybox's first. A few are
in `/bin` too, where C4IX has none of its own: `ash` and `ksh`, and since
2026-12-20 `install` (busybox-mmu's, as on Linux: `install -m MODE FILE
DIR`, `install -d DIR`), whose name was the installer's, `c4si` now
(docs/c4ix-install.md).

Since 2026-12-26 (plan-shell D11), `/usr/bin`, on the default PATH after
`/bin`, has the names C4IX has no program of its own for, so a script
finds `grep`, `head`, `tail`, `sed`, `awk`, `sort`, `sleep`, `xargs` and
the rest without naming these folders: the manifest's `USR_BIN`, links to
`/bin/busybox` (the NOMMU build, which runs with the MMU or without), and
`USR_BIN_MMU`, what only `/bin/busybox-mmu` has (`awk`, `sed`, `sort`,
`find` ...). Those run with no MMU too: busybox-mmu needs the MMU only
where an applet forks (`ash`), and none of these do; `xargs` and `find
-exec` start their programs without forking. `/bin`'s names stay C4IX's:
a name in `/bin` (C4IX's `ls`, `cat`, `wc`, `mkdir` ...) or a USERS link
is not in `/usr/bin` again, nor are the servers (`ftpd`, `tcpsvd`,
`udpsvd`) or `hush`. Busybox 1.37's MMU build here has no `timeout` or
`seq`.

The in-machine build is not there: the whole tree (init `--dev`; the
`src` package) carries `src`, `docs` and `include`, not
`third_party`.

## 7. Order of work

Each step lands with tests, and the next starts only when they are green.

1. **M7b, compiler (c4lc and c4fc, byte-identical).** The order follows the
   priority tables above:
   1. ~~`defined(X)`~~: done, with `#elif` and quoted includes;
   2. ~~variadic macros~~: done, with blue paint;
   3. ~~`(void)` parameter lists~~: done, with unnamed parameters;
   4. ~~`sizeof` on any expression and in constant expressions~~: done,
      with comparisons, `&&`, `||` and `?:` in constants;
   5. ~~function-pointer declarators~~: done, with calls through any
      expression;
   6. ~~`goto`~~: done;
   7. ~~enum declarations~~: done, `enum` anywhere a type goes;
   8. ~~`static` locals~~: done;
   9. ~~aggregate initializers, with `[i] =` designators, and `extern T
      x[]`~~: done, for functions the unit defines. Addresses of another
      unit's functions in data need a c4rlink change, next;
   10. ~~another unit's function in data~~: done, patch type -5;
   11. ~~`inline` and `__attribute__`~~: done, dropped before parsing;
   12. ~~struct assignment~~: done. 2-D arrays proved to be P2;
   13. ~~the P1 items~~: done -- `__func__`, `__LINE__` and `__FILE__`; a
       global's address in an initializer, also another unit's data; and
       local aggregate initializers. What the compiler still lacks is P2.
       `alloca` was left to `platform.h` (§3.1), and is real now
       (section 9, O4).

   Each turns its probes PASS, and gets gcc-checked tests in
   `src/tests/c4lc_*.c` like M4's. `run.sh` joins `make test-c4lc` when it
   reaches 113 of 113, or with the P2 probes listed as expected failures.

   **c4fc** gets each item wherever its grammar reaches, and builds the
   same image as c4lc, plain and `-O`, which is all `test-c4fc` holds it
   to. Its `-minline` is a different inliner by design, and its images
   differ for every file.

   c4fc has no `typedef` at all, despite its README's old claim, so what
   needs one is c4lc's alone for now. Its parser stops at `typedef` with
   "a declaration was expected". Giving c4fc typedefs is a piece of work
   of its own.
2. **M7c, kernel:** done (2026-10-22).
   1. ~~`vfork`/`execve` with an environment~~: done, with a stack of the
      child's own (§4.1);
   2. ~~`lseek`~~: done;
   3. ~~`fstat` and the fuller stat~~: done;
   4. ~~`waitpid`~~: done;
   5. ~~`O_APPEND`/`O_EXCL`, `link`, `truncate`~~: done.

   `unixtest` (`src/c4ix/libc/tests/unixtest.c`) is the C4IX test program
   in the `test-libjs` legs, the way `pictest` pins D2: its output is
   `unixtest.txt`, line by line. It includes the risk §8 names, a vfork
   child that writes to a redirected fd and then execs. libctest has a
   line for each wrapper.
3. **M7d, libc:** §5's list, each with a line in `libctest`. `regcomp` gets
   its own test against host `grep -E` on fixed inputs.
4. **M7e, vendor** Busybox 1.37.0.
   - Fetched on helios on 2026-10-20 (`~/bbfetch`, outside the repository),
     configured, built with gcc and measured (§2.1).
   - What is left:
     - `tools/bb-vendor.sh`;
     - commit `.config` and the generated headers;
     - start the patch table.
5. **M7f, compile, link and run.** Do this with c4lc on helios first, under
   `node libjs/cli.js`, then in C4IX's shell. Fix what each applet hits, and
   diff every applet's output against host Busybox's on fixed inputs.
6. **M7g, install:**
   - ship `busybox.c4r` and `busybox --install /bin`, using `link`;
   - the shell's `/bin` lookup then finds the applets;
   - Busybox already dispatches on `basename(argv[0])`;
   - add the `BUILD.B4K`.

**The network scope (2026-12-05):** for the six network applets, M7d's
share is done (§5), and so are M7e (`tools/bb-vendor.sh`, §6), M7f (§2.3;
`bbnet.sh`) and M7g (`/bin/busybox` and `/usr/busybox/bin`, as above). The
14-applet configuration still needs `fnmatch`, `glob` and `regcomp`, and
hush.

## 8. Risks

- **Image size is not a risk after all.** C4IX caps an image at 4 MB
  (`C4R_BUF_MAX`, `loader.c`; 16 MB since Duke Nukem 3D's, 2026-11-10;
  256 MB since PostgreSQL's, 2026-12-28).
  - The measured build is 64 KB of x86-64 text in whole units (§2.1).
  - `c4m.c` gives the ratio: it is 35.8 KB of x86-32 text from gcc, and a
    113 KB `.c4r` from 32-bit c4lc `-O`, symbols included. That is about
    3.2×.
  - So `busybox.c4r` should be roughly 0.2–0.4 MB. The earlier estimate of
    100 bytes per source line counted the desktop with libc4ix linked in.
  - To be measured at M7f.
  - The remedies stay noted in case: size the loader's buffer from `stat`,
    strip the symbols a dynamic image does not need, and let c4rlink drop
    unreferenced functions. The last would also remove most of §5's stubs.
  - c4rlink drops unreached functions now (2026-10-27, docs/c4dos-design.md
    "Linking a bare program"), Busybox's too, `-l` or not. But it does so
    after symbols are resolved, so a removed function's imports must
    still resolve: the stubs stay.
- **Compile time on the host** is a few minutes: c4lc compiles the 275 KB
  `c4sp.c` in about 9 s natively. Inside C4IX it is an hour-scale job.
- **vfork was the one deep kernel change.** It touched the scheduler's
  trap-context path, and the stack turned out to be the hard part
  (§4.1). Its tests include a vfork child that writes to a redirected fd
  and then execs, and one that calls deep before it exits.
- **c4fc parity doubles the compiler work.** The byte-identity rule stays,
  since it is what has kept three compilers honest. If it ever blocks
  progress, the fallback is to land a feature in c4lc first and in c4fc
  right after, never more than one feature apart.
- **`test-c4ke-mbox`** fails about one run in two on this branch and on a
  disk without it. It is C4KE's own flake (`docs/c4ix-desktop.md`), and
  unrelated to this work. *Fixed 2026-10-24:* a PIT tick between C4KE's
  re-arm and its TLEV; c4bb and libjs hold the PIT inside a handler now.

## 9. Open items (2026-12-05)

- **`#if` and wide constants.** Closed (O2). c4lc's `#if` was signed
  only, a `long long` literal wider than a word compared as beyond every
  word on its sign's side, and c4fc's kept a literal's low word. Both now
  work in `intmax_t` and `uintmax_t` as C asks: 64 bits whatever the
  word, held as four 16-bit limbs, unsigned where an operand is (a `u`
  suffix, or a literal past `INTMAX_MAX`), with the usual conversions,
  and with all of C's operators -- `~ % << >> & | ^ ?:` and unary `+`
  were missing. A literal is read again from its spelling, so c4fc's
  lexer needs no high word. An arm that is not evaluated (`0 && 1 / 0`)
  may divide by zero; one that is, is an error. `src/tests/c4lc_ppif.c`
  is 89 checks, each an `#if` gcc agrees with, run by test-c4lc at 64
  and 32 bits and by test-c4fc against c4lc's image.
- **`LONG_MAX` and `ULONG_MAX` were 32-bit at 64 bits.** Closed (O3).
  `long` is the word in c4lc and c4fc, and both now predefine
  `__c4_word__` (4 or 8), by which libc.h gives `LONG_MAX`, `LONG_MIN`
  and `ULONG_MAX` 64-bit values at 64 bits. libctest checks them against
  `(unsigned long)-1` and `sizeof(long)`. `INT_MAX` and `UINT_MAX` stay
  32-bit, though `int` is the word at 64 bits too: a follow-up.
- **`alloca` was `malloc`** (patch 0001), never freed. Closed (O4).
  c4lc and c4fc have `__builtin_alloca(n)`, and libc's `alloca.h` (which
  `stdlib.h` includes, as glibc's does) makes `alloca` that. The block
  is in the caller's frame, rounded up to words, and goes with its
  return. A function that calls it gets two more frame words after its
  locals: S, the frame's bottom so far (the prologue sets it to the
  ENT's), and T, the words being added. No opcode reads sp, so sp is
  moved by how much, with `__c4_adjust`'s `_ADJ`; for that the stack
  must hold nothing of the expression around the call. So the
  allocation is code of its own ahead of its statement (an expression
  statement, a `for`'s first or third clause, a local's initializer),
  its size worked out first, and the call is then just S. A statement
  may have one, found through plain expression nodes: an argument, an
  assignment's side, a cast, an operand -- Busybox has `x = alloca(n)`
  and `strcpy(alloca(n), s)`. Under `?:`, `&&`, `||` or a comma, where
  it might not be evaluated, or a second one, is a compile error. Nothing
  is spliced into such a function, in either compiler. A tail call
  (`-O`) from one into another works: S moves down from where it is,
  whatever sp holds below. Code that enters a function past its ENT and
  prologue (C4KE's custom opcodes) must not use it.
  `src/tests/c4lc_alloca.c` (recursion, a loop, every allowed form, a
  thousand calls, a tail call) runs in test-c4lc at 64 and 32 bits,
  plain and `-O`, and test-c4fc compares c4fc's images.
- **A call through a function pointer in the PIC libc.** Closed (O1).
  A global function pointer that net.c set and unix.c called (the first
  form of the dup fix) jumped to address 4. Under `-fpic` a global's
  address is an offset from `__c4_dbase`, which `g:picify` adds to an
  IMM's operand only; a `JSRI` of the global kept the bare offset and
  called whatever word was there. c4lc now loads the pointer through an
  IMM and calls it as a call through an expression does (return address
  pushed, `JMPA`). c4fc has no `-fpic`. `src/tests/picfp/picfp.sh`
  (`[--mmu]`) builds a two-unit `-fpic` library that calls through a
  global, a static, an array element and an extern pointer, and runs a
  program using it in C4IX.
- **nc against nc.** Busybox's nc ends when the other side closes, as nc
  1.10 does, and a background job's stdin in C4IX's shell is at its end
  from the start. So `busybox nc -l PORT > file &` closes its sending half
  at once, and a Busybox client sending to it stops there. C4IX's own nc
  waits while its stdin is the console. bbnet.sh pairs them so.
- **httpd re-execs `busybox.c4r` for each connection** (NOMMU): correct,
  a load of the whole image per request. **Measured (O5, 2026-12-05):**
  `hload -n 20 -c 4` of a 25-byte page, under libjs at its 20 MHz, after
  the root archive's unpack:

  | httpd | requests a second | a request's total, median |
  |---|---|---|
  | busybox, re-exec per connection, with the MMU | 0.43 | 6.8 s |
  | busybox, re-exec, without the MMU | 0.45 | 6.7 s |
  | busybox-mmu, fork per connection | 36.5 | 94 ms |

  The image is 548 KB, and loading it is nearly all of a re-exec's time.
  At first, after about 29 connections in quick succession, C4IX reset
  the rest. The cause was not the sockets (TIME_WAIT's are taken back
  when they are needed). httpd ignores SIGCHLD and never waits for its
  children, one per connection. C4IX kept each one as a zombie with all
  its memory until the 64 MB machine was full, and then the next child
  would not load (`loader: out of memory`). C4IX now honours SIGCHLD
  ignored, so a child that ends is released at once
  (`SYS_NOCLDWAIT`, docs/internals.md). bbnet.sh `--fork` sends 40
  connections, 4 at once, and none is lost.
- **An MMU Busybox** (forking): done, `/bin/busybox-mmu`, after `fork`
  (`docs/c4ix-mmu.md`, "fork").

## 10. FTP, passwords and udpsvd (2026-12-06)

Seven applets more, in both builds: **ftpd**, started for each
connection by **tcpsvd** (and **udpsvd**, its UDP twin), **ftpget** and
**ftpput**, **passwd** and **cryptpw** (Busybox's mkpasswd). ftpd takes
logins: a user of /etc/passwd and the password whose hash /etc/shadow
holds, checked with libc's `crypt`. Busybox's own crypt and its own
passwd and group files are off (`USE_BB_CRYPT`, `USE_BB_PWD_GRP`):
libc's are used. `ftpd -a USER` takes anonymous logins as USER.

What libc gained for them:

- `crypt`, `crypt_r`, `encrypt`, `setkey`: musl 1.2.5's
  (`libc/musl/crypt*.c`, one unit, `crypt.c`). The salt picks the method:
  `$1$` MD5, `$2b$` bcrypt, `$5$` SHA-256, `$6$` SHA-512, else DES. Each
  file's statics are renamed apart, and the unit is compiled
  `-conforming`, alone of libc's: its self-tests' keys are `\x` and octal
  escapes. libctest holds each method to glibc's answer.
- `users.c`: /etc/passwd, /etc/shadow and /etc/group, read where they are
  (`getpwnam`, `getpwuid`, the `_r` and `ent` kin, `getspnam`,
  `putspent`, `getgrnam`, `getgrgid`, `getgrouplist`). Root, and the
  group root, are there where the files do not name them, root's home
  `$HOME` or `/`, as before. An empty home field reads the same way.
- `syslog` and its kin: to standard error, `IDENT[PID]: ` first.
- `fchdir`, over a new syscall, `SYS_FCHDIR` (275): NOMMU ftpd hands the
  directory to list to a child as fd 3. `open`'s `O_DIRECTORY`.
- `fcntl`'s record locks (no-ops: C4IX's tools that write the password
  files run one at a time), `fchmod`, `sync`, `fsync`, `fdatasync`.

The disk carries /etc/passwd (`root:x:0:0:root::/bin/sh`) and
/etc/shadow (`root:*:::::::`, root locked): `passwd` sets the password
(it rewrites both lines), and until it does, ftpd's logins fail.
`passwd`'s new hashes are SHA-256's: SHA-512's 64-bit arithmetic is done
in software on 32-bit C4IX, about 2,400 M cycles a hash against 400 M.

**Source maps.** `tools/bb-build.sh` names each unit by its path in the
repository (`third_party/busybox/...`, `-I .`), not the build machine's,
so the map's files are where C4IX has them: `/usr/third_party/busybox`,
lazy files under a hostdir as the games' sources are (in the root
archive they made it 2.2 MB bigger, and a 64 MB machine could not unpack
it).

**c4lc took a second definition of a static function without a word**:
musl's SHA-256 and SHA-512 both define `ror`, and in one unit SHA-256
rotated with SHA-512's (the second). An item for c4lc.

`src/tests/bbport/bbftp.sh [--fork]` checks it in a booted C4IX:
cryptpw's hashes against the host's, passwd, ftpput and ftpget as root,
a wrong password refused (530), and anonymous logins.

**chroot (2026-12-06).** C4IX has it now: a task's root
(`FDT(t)->root`, inherited as its cwd is), where absolute paths start
and `..` stops, getcwd counting from it; a jailed task's open finds no
host file. `SYS_CHROOT` (276), libc's `chroot`. ftpd with a folder takes
it as the login's `/` (NOMMU ftpd steps out to the system's root to
re-execute itself for a listing, with the descriptor of `/` it kept, as
on Linux). bbftp.sh checks that /etc/shadow is out of reach.

**ls's owner and group (2026-12-09).** `FEATURE_LS_USERNAME` is on now
(it was off in section 1's list): without it `ls -l` prints no owner and
group columns at all, and ftpd's LIST (`ls -lA`) was not the Unix listing
FTP clients parse; WinSCP showed every folder empty. With it `ls -l` says
`root root`, by libc's `getpwuid` and `getgrgid` (root built in when a
chroot hides /etc/passwd). It brings in libbb's `procps.c` (its
user-name cache, patched: `0008-procps-fn-param`, section 6) and
`xrealloc_vector.c`, and libc gained `getpagesize` (4096, the MMU's page),
which procps.c's process scanner sizes a buffer by: libbb has a fixed
page size only for the arches it knows. The same day C4IX's `bind` kept
its address, so PASV's reply names the machine and not 0.0.0.0, and
`ftpserver` starts tcpsvd and ftpd for the user: docs/c4pc-network.md
"Copying files: FTP", tested by `make test-c4pc-ftp` with Python's ftplib.
