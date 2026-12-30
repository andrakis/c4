# src/c4ix/libc — C4IX's C library

A C library for programs that run on C4IX: stdio with buffered `FILE`s, a
full `printf` (floating point too), `scanf` and `fseek`, the string and ctype functions, `malloc` with `realloc`,
`strtol`, `qsort`, `getenv`/`setenv`, `getopt`, `opendir`, the POSIX file
calls over C4IX's syscalls (`lseek`, `fstat`, `link` and `truncate` among
them), `vfork`, `execve` and `waitpid`, `<math.h>`, and BSD sockets with
`poll`, `select`, `fcntl` and `getaddrinfo` (docs/c4pc-network.md, N5). [`include/libc.h`](include/libc.h) is the
interface, and `stdio.h`, `string.h` and the other standard names include
it; [`include/math.h`](include/math.h) adds the floating-point part, with
`strtod` and `atof` (docs/c4-float.md says why they are there).

It is a shared library, `/lib/libc.c4s`. C4IX's loader links it into a
program at spawn (`src/c4ix/loader.c`). It is built `-fpic`, so its code is
loaded once and shared by every task that uses it. Each task gets its own
1.2 KB copy of its data, so `errno` and the stdio buffers are per task.
`tests/pictest.c` checks that with two programs at once.

## Using it

```
c4sc -c 65536 compile -O -fno-builtin -c -I /usr/include/libc prog.c prog.c4o
c4rlink prog.c4o -l /lib/libc.c4s -o prog.c4r
```

`-fno-builtin` makes `printf`, `malloc`, `open` and the rest of c4cc's
library names ordinary functions instead of VM opcodes, so this library's
functions are the ones called. `c4rlink -l` leaves the references for the
loader to resolve instead of copying the library in. On the host it is the
same commands with `./c4sc-host32 compile ...` (or `./c4sp32 src/c4sp/lisp/c4lc.lisp ...`,
the same compiler interpreted) and `-I src/c4ix/libc/include`.

## Two copies: ILP64 and LP64 (plan-lp64 L5, 2026-12-29)

On the 64-bit system a program is built in one of two data models
(helios `~/gate/plans/plan-lp64.md`, docs/c4lc-design.md 14.45-14.46):
ILP64, the default, where an `int` is the 8-byte word as everything else
is, and LP64, c4lc `-mlp64` (C4IX's `cc -mlp64`), where an `int` is 4
bytes, as gcc -m64's, and `long`, pointers and the kernel's words are 8.
A program and its libraries are one model (c4rlink and the loader refuse
a mix), so the 64-bit disk (src/c4pc/disk64.sh) has the libraries twice,
from the same sources and headers:

| | ILP64 | LP64 |
|---|---|---|
| shared, the loader maps them | `/lib/libc.c4s`, `libc4ix.c4s`, `libarc.c4s`, `libgui.c4s` | `/lib/lp64/libc.c4s`, `libc4ix.c4s`, `libarc.c4s`, `libgui.c4s` |
| static, `cc -l NAME` | `/usr/lib/libc4ix.c4l`, `libarc.c4l` | `/usr/lib/lp64/libc4ix.c4l`, `libarc.c4l` |

An LP64 program names `/lib/lp64/...` (c4rlink writes it), and `cc
-mlp64` looks in the `lp64/` directories first. A port's library is there
twice the same way: ncurses's (plan-lp64 L8a, ports/ncurses's
`c4-images.sh`), `/lib/libncurses.c4s` and `/lib/lp64/libncurses.c4s`. The
static libraries a port links whole, zlib's, PCRE2's and glib's (L8c) and
libcurl (L8d), are built twice too, `.zlib/64` and `.zlib/lp64` and so on, and kept for the
links in the 64-bit disk's build (`.c4pc/d64/lib` and `.c4pc/d64/lib/lp64`),
as is libc's `libiconv.c4l`, whose LP64 copy (L8c) glib's users link; none
of these is on the disk itself. With `PORTS_LP64=1` the disk's Busybox,
Dropbear, fetch (L6), ncurses's tests, vim and btop (L8a), nano and mc (L8c)
are LP64 programs, and so is the desktop with its window kit and apps
(L8d: their words `long`, the device's, the kernel's records and the
hypervisor's; an LP64 window program's WA_HELLO says its int is 32 bits,
its palettes being ints, docs/c4ix-desktop.md); test-tls's curlget is
then LP64 too (libcurl's LP64 copy); and (L8e) C4IX's own programs, the
shell, pkg, vm, the servers and the rest of the disk's userland, cedb, ce
and hvweb, splash and vfsload with LP64 copies of libc4ix.c4l and
libarc.c4l in them; not ceimport (its fields are the machine's words, as
ints), nor c4sp. NetSurf (32-bit only so far) and the
other ports are ILP64 still. libgui (`libjs/guest`) has its LP64 copy since
plan-lp64 L8b, when c4cc, which builds its sources too, learnt `long`.
The 32-bit system has one copy, ILP32, which `-mlp64` does not
change. Building an LP64 program by hand:

```
c4sc -c 65536 compile -O -mlp64 -fno-builtin -c -I /usr/include/libc prog.c prog.c4o
c4rlink prog.c4o -l /lib/lp64/libc.c4s -o prog.c4r
```

The headers are the same files for both: c4lc defines `__c4_lp64__`
(and `__LP64__`, `_LP64`) under `-mlp64`, and they give C's LP64 forms
under it, the ILP64 and 32-bit ones unchanged (every 32-bit and ILP64
object of the libraries is the same bytes as before L5, but for `-g`'s
line rows):

- `NULL` is `((void *)0)`, `offsetof` an `unsigned long`, `size_t`
  `unsigned long` (`SIZE_MAX` `ULONG_MAX`), as `-D __C4IX_UNSIGNED_SIZE_T`
  gives an ILP64 unit;
- `va_list` is a `long *`: c4lc's list of a variadic's arguments is words
  in either model, an `int`'s its low four bytes (pushed sign-extended,
  an `unsigned`'s masked); nothing is two words, so `va_arg` needs no
  `__c4ix_vawide`;
- `jmp_buf` holds `long`s;
- `wchar_t` is an `int`, 4 bytes, as on Linux; `int32_t` is `int`;
- printf: `%d`, `%i`, `%u`, `%x`, `%o` and `%c` without a length take
  the word's low 32 bits, signed or not, as C's `int`; `l`, `ll`, `z`,
  `j`, `t`, `q` and `L` the whole word; `%n` stores an `int`, `%ln` a
  `long`. libc4ix's `uprintf` (include/c4ix_fmt.h) the same for its
  conversions;
- scanf: `%d` and `%n` store an `int`'s 4 bytes, `%ld`, `%lld`, `%zd`,
  `%jd` and `%td` 8, `%hd` 2, `%hhd` 1;
- malloc's size word, and so a block's alignment, is a long: blocks are
  on 8 bytes (`posix_memalign` asks a multiple of 8);
- `pipe`, `pipe2`, `getgroups` and `setgroups` copy between the caller's
  `int` array and the word array the kernel reads or writes.

The records the kernel reads are words in both models (its syscalls take
words, plan-lp64 4.6), so where a header mirrors one it says `long` (L4,
above). The structs libc lays out itself keep their fields and take their
LP64 sizes from their types: `struct timeval` and `struct timespec`
(two longs), `struct sockaddr` and `sockaddr_in` (16 bytes),
`struct flock`, `struct pollfd` and `struct iovec` are glibc x86-64's
layouts; `struct tm` is its nine `int`s, glibc's first 36 bytes (no
`tm_gmtoff` or `tm_zone`); `struct stat`, `struct dirent` and `struct
msghdr` are libc's own order, which a program reads by name. A function
pointer libc takes as a number (`qsort`'s and `bsearch`'s `int cmp`,
`scandir`'s) is an `int` in both: under LP64 its low 32 bits, which hold
every address while a program's memory is below 2 GB (plan-lp64 4.6; the
same for c4lc's builtins `malloc`, `memcpy`, `memset` and `__c4_opcode`,
typed `int`).

test-c4ix-libc64 runs libctest, unixtest and nettest built LP64
(`/bin/lp64-libctest`, `lp64-unixtest`, `lp64-nettest` on the 64-bit disk)
beside the ILP64 ones. Inside C4IX, `BUILD.B4K` (b4ke) rebuilds the ILP64
copy alone.

## Layout

| file | what |
|---|---|
| `include/libc.h` | the interface; `include/*.h` are the standard names for it. `sys/socket.h`, `netinet/in.h`, `netinet/tcp.h`, `arpa/inet.h`, `netdb.h`, `poll.h`, `sys/select.h`, `sys/time.h` and `sys/ioctl.h` are net.c's and netdb.c's |
| `sys.h` | private: the libc4ix functions the library is built on |
| `string.c` | string.h and ctype.h; `strstr` and `memmem` are musl's Two-Way (`musl/strstr.c`, `musl/memmem.c`), linear time, which gnulib's configure checks with `alarm` as its watchdog (plan-buildtools.md T1) |
| `stdlib.c` | `random`, `srandom`, `initstate`, `setstate`: glibc's generator, its numbers for the same seed (regextest); `malloc` (a size word ahead of each block), `realloc`, `exit` and `atexit`, `strtol`, `qsort`, the environment: `environ` as POSIX has it, a real variable (`extern char **environ;`), libc's copy of the kernel's vector that `execve` set, made before `main`; `getenv`, `setenv`, `unsetenv` and `putenv` (the caller's string, kept) work on whatever `environ` is, a vector of the program's own too, which `setenv` copies before it changes it; `rand` |
| `stdio.c` | `getw`, `putw`; `FILE`s, `fopen` and the rest, `fseek`/`ftell`/`rewind`, `fread` straight into the caller's memory for large reads, every FILE written out at exit, by `fflush(0)` and (libc's destructor, which also runs atexit's functions) on return from main, `printf` with flags, widths, precisions and every conversion but `%a`, and `scanf`/`sscanf`/`fscanf`: `d i u o x X p n c s [set] f e g a`, widths, `*`, `h hh l ll`; `setbuf`; `fflush` of a `FILE` being read puts the descriptor back where the reader is and drops what was read ahead (POSIX 2008, as glibc; a pipe or terminal keeps it); `stdio_ext.h`'s look into a `FILE`, glibc's names and musl's three `__fread*` (`__fpending`, `__freading`, `__fwriting`, `__fpurge`, `__fseterr`, `__freadahead` ...), which gnulib's closeout, fpending, freading, fpurge, freadahead and freadseek call (GNU m4, bison, flex: helios `~/gate/plans/plan-buildtools.md`, T0) |
| `fp.c` | `printf`'s `%f %e %g` digits and `strtod`/`strtof`/`atof`, exact both ways (glibc's answers); `strtold`, as `long double` is `double` to c4lc |
| `math.c` | `<math.h>`, after fdlibm: within an ulp or two of glibc, the bit-exact ones exact; the `*l` calls (`sqrtl`, `frexpl`, `powl` ...) are the double ones, as `long double` is `double` to c4lc, and `float.h` has `LDBL_*` as `DBL_*` |
| `unix.c` | `open` … `rename`, `lseek`, `stat` and `fstat`, `link`, `truncate`, `execve` and `waitpid`, `opendir` (which reads a directory's names at once, so `rm -r` skips none), `dirfd`, `scandir` and `alphasort`, `getopt`, `errno` and `strerror`, `time`, `gmtime_r`, and `timegm` (which `mktime` is: the time zone is UTC). `vfork` is libc4ix's, since it must execute the syscall itself (`src/c4ix/sched.c`) |
| `net.c` | BSD sockets over C4IX's network (docs/c4pc-network.md, N5): `socket` … `getsockopt`, `poll`, `select`, `fcntl`, `ioctl`, `gettimeofday`, `inet_*` and the byte order. A socket's options are kept by fd, and `dup`, `dup2` and `F_DUPFD` copy them |
| `posix.c` | what Busybox's network applets asked for (docs/busybox-port.md §5): signals (`sigaction` … `setitimer`, a handler run on the task's stack), termios over the console's raw mode and its lines not echoed, `getpass`, a read a handler without `SA_RESTART` interrupts giving `EINTR`, `execvp`, `execl`, `execlp`, `execle`, `getppid`, `readlink`, `realpath`, `mkstemp`, `strftime`; for the editors (vi, ncurses, nano: the E2 of helios `~/gate/plans/plan-editors.md`): `popen`, `pclose`, `mkdtemp`, `mkostemp`, `strsignal`, and `mntent.h`'s `getmntent` over `/proc/mounts` (E6); `mkstemps`, `utime`, `utimensat`, `futimens` (which, as `utimes`, set nothing: C4IX keeps no time a program may set), `flock`, `killpg`, `getlogin`, `sysconf`, `pathconf`, `fdopendir`, `tzset` and UTC's `tzname`; stubs for identities, `chroot`, `symlink`, `mmap`; for the full Busybox: `chmod`, `umask`, `chown`, `mknod` (ENOSYS), `utimes`, root's `getpwnam`/`getpwuid`, `getgroups`, `getrlimit`, `times`, `uname`, `ctime`; for the MMU Busybox's ash and configure tools: `setjmp` and `longjmp` (by two LEVs, after `games/quake/source/qg-jmp.c`), `mktemp`; for programs built inside C4IX by their own make (helios `~/gate/plans/plan-bsdbuild.md`): `system` (`/bin/sh -c`, by `vfork`, SIGINT and SIGQUIT ignored while it waits), `confstr` (`_CS_PATH`), `err.h`'s `err`, `errx`, `warn`, `warnx` and their `v` forms, `tmpfile` (`mkstemp` in `/tmp`, its name unlinked), `posix_spawn` and `posix_spawnp` with their file actions (open, close, dup2, chdir, fchdir) and attributes (`spawn.h`: by `vfork`, the child's errno brought back through the memory the two share; `SETSIGDEF` ends the kernel's ignored mark in the child, and no mask crosses `execve`, since blocking is libc's), and the program's name: `__progname`, the last part of `argv[0]` from the kernel's copy of the command line (`SYS_TASKARGS`), set before `main`, declared by no header (as in glibc and the BSDs), and `getprogname`. Headers with nothing of posix.c's: `features.h` (empty: not glibc), `sys/cdefs.h` (`__BEGIN_DECLS`, `__P`, `__CONCAT`, `__STRING`, and the attribute names as nothing), `sys/poll.h` (`poll.h`), `ar.h`, and `sig_t` in `signal.h`; then, for the BSD games' own build (B3): `wait3` and `wait4` (`waitpid`, the usage all 0), `memory.h`, `LINE_MAX` (glibc's 2048), and for a program that asks by `_DEFAULT_SOURCE`, `_BSD_SOURCE` or `_GNU_SOURCE` the BSDs' `u_char` … `u_int64_t`, `quad_t`, `caddr_t`, `index` and `rindex` (declared in `strings.h` too), which glibc gives by default and OpenSSH, Dropbear and OpenDoas name for themselves |
| `wchar.c` | wide characters in the C locale, a byte each: `mbtowc` and the rest, the `isw*` classes, `wctype`/`iswctype`, `towupper`/`towlower`; and the locale, C's alone: `setlocale` ("C", "POSIX" and ""), `localeconv`, `nl_langinfo` (`locale.h`, `langinfo.h`) |
| `musl.c` | the rest of musl's that libc takes as it is: `tsearch`, `tfind`, `tdelete`, `twalk`, `tdestroy` (`search.h`), `wcwidth` and `wcswidth` (128 to 255 as glibc's C locale has them, past 255 Unicode's widths), `strverscmp` |
| `regcomp.c`, `regexec.c`, `tremem.c`, `fnmatch.c` | musl 1.2.5's `regcomp`, `regexec` (with glibc's `REG_STARTEND`, a patch of ours), `regerror`, `fnmatch`, `glob` (TRE, MIT and BSD), each including its file in `musl/` (its README and COPYRIGHT). They see `size_t` unsigned, as musl does |
| `netdb.c` | the names: `getaddrinfo`, `getnameinfo`, `gethostbyname`, the services and protocols, `gethostname` and `sethostname`; DNS as `c4ix_net.h` asks it |
| `iconv.c` | `iconv_open`, `iconv`, `iconv_close` (`iconv.h`): UTF-8, ASCII, UTF-16, UTF-32, UCS-2 and musl's 8-bit code pages (`musl/codepages.h`), answering as glibc does (`EILSEQ`, `//TRANSLIT`, `//IGNORE`). Not in `libc.c4s`, whose data every task has a copy of, but a static library beside it, `libiconv.c4l`: `c4rlink prog.c4o libiconv.c4l -l libc.c4s` |
| `opcodes.c` | the VM's `MALC`, `FREE`, `MCPY`, `MSET` and `MCMP`, as `__libc_*`. Compiled without `-fno-builtin` |
| `bare.c` | `sys.h` with no C4IX: the machine's own opcodes, and C4DOS's API when there is one (below). Compiled without `-fno-builtin` |
| `bareu.c` | the rest of libc4ix such a program needs: the varargs stack, `ualloc`, `uprintf` |
| `tests/libctest.c` | exercises all of the above; `tests/libctest.txt` is its output, compared by `make test-libjs` |
| `tests/fptest.c`, `tests/mathtest.c` | fp.c and math.c alone against glibc's vectors (`fpconvgen.c`, `mathgen.c`), in `make test-c4fp` |
| `tests/pictest.c` | two at once must keep their own libc data while sharing its code (`make test-libjs`) |
| `tests/unixtest.c` | the kernel's POSIX calls: `vfork` and `execve` with an environment, `waitpid`, `lseek`, `fstat`, `O_APPEND`/`O_EXCL`, `link`, `truncate`, signals, `alarm` and `setitimer`, `/dev/null`, `/proc/self/exe`; `tests/unixtest.txt` is its output (`make test-libjs`, with the MMU and without) |
| `tests/forktest.c` | `fork` under the MMU: the child's copies of globals, stack and blocks at the parent's addresses, pipes, `waitpid`, exec, grandchildren, frees on either side, 200 forks without a leak; `tests/forktest.txt` is its output (`make test-libjs`, `test-c4ix-smp`); ENOSYS without the MMU |
| `tests/regextest.c` | `regex.h` (BRE, ERE, groups, flags, errors, `REG_STARTEND`), `fnmatch`, `glob`, wide characters and the file calls, then the editors' (E2): errno's macros, `environ`, the locale, `wcwidth`, `search.h`, the small functions and constants; `tests/regextest.txt` is its output (`make test-libjs`), which glibc prints too (`gcc -m32 -D_GNU_SOURCE`) but for one error code and the `files:` and `c4ix:` lines |
| `tests/bttest.c` | what GNU m4, flex and bison's gnulib ask (plan-buildtools.md, T0): `stdio_ext.h`, `fflush` of a `FILE` being read, `tmpfile`, `long double`, `posix_spawn` with file actions, chdir, errors and `SETSIGDEF`; `tests/bttest.txt` is its output (`make test-libjs`, `test-c4ix-libc64` with the MMU and without), which glibc prints too (`gcc -m32 -D_GNU_SOURCE`) |
| `tests/iconvtest.c` | `iconv` between the encodings and every byte of 15 code pages, and what else glib and Midnight Commander asked for (E6): `popen`, `posix_memalign`, `mkdtemp`, `freopen`, `strsignal`; `tests/iconvtest.txt` is its output, which glibc prints too |
| `tests/nettest.c` | the sockets over loopback (TCP, UDP, ICMP, poll, select, the options, fcntl) and the names; `tests/nettest.txt` is its output (`make test-libjs`). `nettest get HOST PORT PATH` fetches a file over HTTP |
| `BUILD.B4K` | rebuilds `libc.c4s` inside C4IX (`b4ke -C /usr` runs it) |
| `tests/BUILD.B4K` | rebuilds the tests, `libctest`, `unixtest`, `boundtest` and the rest, inside C4IX: `b4ke -C /usr/src/c4ix/libc/tests`. Not in `/usr`'s: `/build` (the `build` package, `c4ix-dev.tar`) does not carry them; the disk's `/bin` has them, and the `libc-tests` package |

## Without C4IX

`bare.c` and `bareu.c` take libc4ix's place, so a program built against
this library can also run on the bare machine or under C4DOS. It is
linked whole, not as `libc.c4s`, with the units built without `-fpic`:

```
c4rlink prog.c4o string.c4o stdlib.c4o stdio.c4o unix.c4o fp.c4o math.c4o \
        wchar.c4o opcodes.c4o bare.c4o bareu.c4o -o prog.c4r
```

(`make libc-bare-objs` builds them, in `.libc-bare/libc-*.c4o`.) net.c and
netdb.c are not among them: without C4IX there is no network.
Files are the machine's drives: read from drive 1, then drive 0, and
written to drive 1 when the machine has a write head (otherwise only the
console takes output). A file opened for reading is read whole into
memory when it opens, so `lseek` works on it, which the machine itself
cannot do (Doom reads its WAD a lump at a time). Under C4DOS -- the loader fills in
`__c4dos_api` -- `bare.c` asks DOS first: `open` of a DOS file, `create`
and `write` on its RAM disk, and `exit` through `dos_exit`, back to the
prompt. A directory is one with a listing, `c4dos.dir`, as C4DOS keeps
one in each (a name a line, `NAME/` for a directory; `ls -p > c4dos.dir`
makes one for the bare machine): `opendir` and `readdir` read it, in its
order, and `stat` says a directory is one when its parent's listing
names it. Without one there is no directory but the one, and no listing
of it. Making directories, pipes and `execve` are not there, and fail;
on a file being written, `lseek` only says where it has got to (enough
for `ftell`).

## Limits

- `%a` (hex float output) is not there; `strtod` reads hex floats.
- `system` runs nothing: `system(0)` says there is no shell, and anything
  else fails with `ENOSYS`.
- `fseek` on a stream C4IX cannot seek (a pipe, the console, a host
  file) fails and keeps what it had read ahead.
- One locale, C's: a character is a byte, and `setlocale` refuses any other
  (UTF-8 comes later).
  Signal handlers run (posix.c); SIGALRM and SIGPIPE without one end the
  task, as POSIX has them, and libc sends SIGPIPE for a write with no
  reader (net.c, `__libc_wr_errno`; not for `send`'s `MSG_NOSIGNAL`).
- `setjmp` and `longjmp` work (2026-12-20, for the MMU Busybox's ash),
  but `setjmp` only as a whole condition (`if (setjmp(b))`), not as
  `r = setjmp(b)`: `include/setjmp.h` says why. Locals are as they were
  last stored.
- `getcwd(NULL, n)` allocates, as glibc and musl do (2026-12-20): ash
  asks so at its start, and its `pwd` had been empty.
- `read`'s -1 is `EAGAIN` on a descriptor with `O_NONBLOCK` and `EBADF`
  otherwise: the kernel says no more. `write` is libc4ix's and sets no
  `errno`.
- Threads (`pthread.h`, libc4ix's: docs/c4ix-threads.md): each thread's
  varargs and `errno` are its own (`fp.c` and `math.c` set the program's
  for a range error), and a `FILE` is one thread's at a time (a lock in
  each); `strtok`, `rand`, `localtime`, `getenv`/`setenv` and `atexit`
  are the program's, as in POSIX.
- `lseek` moves in RAM files only: a pipe, the console and a host file
  are `ESPIPE`.
- The environment is what `execve` passed, or for a spawned task its
  spawner's; `execv` passes the task's own (`environ`).
- `struct stat`'s times are timespecs (`st_mtim`; `st_mtime` names its
  seconds), all three the file's mtime, to the second. Since E2 a program
  built against the old `struct stat` must be built again.
- `vfork`'s child shares the parent's memory, libc's data included, until
  it calls `execve` or `_exit`. It must not call `exit` or return from the
  function that called `vfork`. `fflush` before a `vfork`, as Busybox does.
- Modes, uids and gids are made up: the VFS has none.
- `time()` is seconds since boot.
- A function pointer is held in a number, since c4lc calls any variable:
  `qsort` and `bsearch` take an `int`, `atexit` a `long` (a word, below).
- `size_t` is `int`. A unit that needs it unsigned, as C has it, is compiled
  `-D __C4IX_UNSIGNED_SIZE_T=2`: `unsigned long`, the same width, so the
  library's functions are the same to it (glib, PCRE2, mc). Under `-mlp64`
  it is always `unsigned long` (above, "Two copies").
- `size_t` is `int`. `ssize_t`, `off_t`, `time_t`, `ptrdiff_t`, `blksize_t`,
  `blkcnt_t` and `suseconds_t` are `long`, as on Linux (`int` until
  2026-12-17): the same word, but at 64 bits an `int` against an `unsigned`
  is unsigned, 32 bits of it, where a `long` is not (docs/c4lc-design.md
  14.23). Busybox's `tail -n` lost its place in a file by it.
- Words are `long` (plan-lp64 L4, 2026-12-29). Where libc, libc4ix
  (`src/c4ix/lib`), libarc and the headers under `src/c4ix/include` mean a
  machine word they say `long`: a pointer kept in a number (`(long)p`), a
  syscall's arguments (`__c4ix_sys`, `sys.h`), the kernel's records
  (`ST_*`, the poll triples, `SOCKINFO`, `SENDTO`, the cred, tty, clock and
  task records: `long st[ST_WORDS]`, `long *out`), a thread's block and
  TLS slot, a mutex, condition, once and key (`pthread.h`'s types, `sem_t`,
  a `FILE`'s lock), CX_INFLATE's state and tables, the machine's registers
  (`*(long *)`), and `sizeof(long)` where a size is a word's, `sizeof(long)
  == 8` for "the 64-bit machine". `int` is C's int: a count, an fd, a flag,
  a 32-bit value. At 32 bits `long` is `int` (one type), and at 64 bits
  (ILP64) the same word, differing only against an `unsigned`, so the
  change left every 32-bit object as it was; under `-mlp64` an `int` is 4
  bytes and a `long` is still the word. The LP64 builds (L5: the varargs
  layer, printf's and scanf's conversions, malloc's header, `offsetof`,
  `jmp_buf`, `size_t`, and the calls that hand the kernel a caller's `int`
  array) are "Two copies", above. window.h and window.c (L4, then `int`
  again until c4cc had `long`) and libgui (`libjs/guest`: its rings, frames,
  framebuffer pixels, palette, registers and snd_play's record) say `long`
  for their words since L8b: c4cc, which compiles them too (c4cc32 for
  libgui's demos, C4IX's c4cc for window programs), takes `long` as its
  `int`.
