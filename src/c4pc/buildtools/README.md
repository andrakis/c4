# src/c4pc/buildtools — the classic build tools, built inside C4IX

GNU m4, flex, bison and perl as C4IX packages, each built
inside C4IX by its own `./configure` and make: helios
`~/gate/plans/plan-buildtools.md`. Each is a fork, `andrakis/c4-NAME`
(`ports/NAME`): the release tarball as released on `upstream`, C4's work on
`c4`, with

- `c4/build.sh`, what C4IX runs from the tree's top under ash:
  `c4configure` (configure with ash, Busybox's tools, `c99`, C4IX's
  config.guess, config.sub and config.site), make (pdpmake), and
  `make install DESTDIR=STAGE`;
- `c4/mtimes`, the release tarball's file times, `MTIME BLOB PATH`.

| file | what |
|---|---|
| `built.sh NAME [DEP...]` | `make NAME-built`: ports/NAME's files onto an ext2 disk with the release's times (`mtimes.py`), each DEP's staged tree too (m4 for flex and bison), `c4/build.sh` in a 32-bit C4IX (`c4pc-host --mmu`), and the stage back to `.c4pc/built/NAME/ix32`, the log to `.c4pc/built/NAME/build32.log`. `pkgs/NAME.txt` takes the stage (mkpkg's `tree:`). For trying fixes: `BUILT_CACHE=1` (configure from the last run's config.cache), `BUILT_REUSE=1` (the last run's disk, objects and all, configured already: a failed build keeps it), `BUILT_K=1` (make -k: every unit that fails, in one run); `BUILT_KEEP=1` keeps a successful build's disk too (its build tree, for the port's own tests) |
| `mtimes.py SRC TREE` | each file of TREE whose git blob is still the release's gets the release's time, the rest the last commit's. git keeps no times, and pdpmake takes a target as new as a prerequisite as out of date, so without the release's order make remakes aclocal.m4, configure, the Makefile.ins and the manuals with tools C4IX has not |

The build takes long: GNU m4's configure (677 checks) about 27 minutes,
its make (some 280 units) an hour, on talos. So it is made by hand, and
before a publish, not by `make c4ix-pkgs`, which leaves out a package whose
staged tree isn't there. `test-c4ix-m4` (src/c4pc/tests, a hand test after
`make m4-built`) holds the m4 it made to the host's m4 1.4.21, byte for
byte, on what bison and flex give m4 for the tree's grammars and scanners,
m4's examples and a frozen state.

flex (T2, `make flex-built`, after m4's): its configure (188 checks) and
make in one session of about 8 minutes. `test-c4ix-flex` (hand) holds what
it writes to flex 2.6.4 as released, built by the host's gcc from the same
tree: not to the host's own flex, as a distribution's may carry patches
(Ubuntu's numbers its `#line` directives one higher than the release).

bison (T3, `make bison-built`, after m4's): configure and make in one
session of about 40 minutes. `test-c4ix-bison` (hand) holds what it
writes to bison 3.8.2 as released, built by the host's gcc from the same
tree, in the C locale (C4IX's only).

What the first build found, and was mended:
- libc: every FILE written out at exit and on return from main; fflush of
  a FILE being read; `stdio_ext.h`; `posix_spawn`; strstr in linear time
  (configure's watchdog is alarm, and SIGALRM ends nothing on C4IX); a
  path ending in `/` a directory or nothing; and the kernel: a vfork child
  keeps the signals its parent ignores;
- `/usr/share/misc/config.site`: the calls libc.h renames at 32 bits
  (`__c4ix64_NAME`) are there, though autoconf's link test finds no plain
  symbol;
- in the fork: `-D__C4IX_UNSIGNED_SIZE_T=1` for every unit (GNU code takes
  size_t unsigned: m4's symbol hash went negative), and two gnulib files
  that know no C4IX (error.c's `#undef fcntl`, getlocalename_l).
- for flex: libc's `fpos_t`, `fgetpos` and `fsetpos`; in the fork,
  flex_main's setjmp as a whole condition (C4IX's setjmp.h: not
  `r = setjmp(b)`), and doc/Makefile.in without GNU make's order-only
  `|`, which pdpmake takes for a target.
- for bison: libc's `difftime`; c4lc's sizeof of an array compound
  literal (it was the pointer's: bison's UNIQSTR_CONCAT kept one string);
  in the fork, gnulib's verify() without `_Static_assert` (c4lc says it is
  a gcc new enough, and has none) and as an extern array (c4lc can't parse
  a function returning a pointer to an array), and c4/build.sh making the
  generated headers (BUILT_SOURCES) before `make src/bison`.

`BUILT_PRECOMPILE=1` (plan-perl §3, for a port's development builds): the
port's `c4/precompile.sh` runs first, on the host, in the disk's copy of
its tree, with `c99-host` first on PATH as `c99`. That's C4IX's c99
compiler as it runs on the host (c4sc-host32 with cc.c's predefines and
flags), so the objects are the ones C4IX's `c99 -c` would write. C4IX's
make finds them up to date, then links and does everything else. For
perl that's minutes rather than the two hours its core units take to
compile in the machine. A package's build never uses it.

`BUILT_RECORD=1` then `BUILT_REUSE=1 BUILT_REPLAY=1` (plan-perl P4, for
development builds): for a port whose compiles need its own programs run
first, as perl's extensions need miniperl's xsubpp. The first session runs
with `c99-record` as `c99`: each compile is written down in
`/c4record.txt` and leaves an empty object, and its make fails at the first
link (so `BUILT_K=1` with it). `replay.py` then runs those compiles on the
host with `c99-host` in a copy of the disk's tree, and writes the objects
onto the disk newer than everything the session made. The second session
finds them up to date, links and goes on. A package's build never uses it.

perl (T4, helios `~/gate/plans/plan-perl.md`): perl 5.40.5, `ports/perl`
(`andrakis/c4-perl`), 32-bit with 32-bit IVs, the 29 static extensions of
`c4/config.sh-ix32` and the pure-perl modules. Configure ran once inside
C4IX (8 minutes, 335 defines); that `config.sh-ix32` is kept in the fork,
and every build runs `Configure -S` from it.

- `make perl-built-dev` is the build `pkgs/perl.txt` (perl-32, about 16 MB
  packed, 76 MB installed) takes from `.c4pc/built/perl/ix32`. Everything
  is done inside C4IX except the compiles. Those the host makes with C4IX's
  own compiler (`c99-host`):
  - the core objects first (`BUILT_PRECOMPILE`);
  - then one session that writes the extensions' compiles down
    (`BUILT_RECORD`). Its make stops at the first link by design. It takes
    about 100 minutes, most of it miniperl running MakeMaker and mktables;
  - then one that links and installs with those compiles replayed on the
    host (`BUILT_REPLAY`), about 10 minutes.
- There is no build with every compile inside C4IX. Each of perl's units
  takes 3 to 9 minutes there against 2 to 6 seconds on the host. c4lc is
  interpreted, and it reads perl.h's 6 to 8 million cells anew for every
  unit. The ~92 units come to some five hours at 512 MB, and to eleven or
  more at 256 MB.
- What shows the shortcut makes the same perl: `make perl-cc-kit` (a
  51-minute 512 MB session) builds miniperl and the static extensions only
  (`BUILT_XSONLY`), writing their compiles down. `perlcc.py kit` then
  compiles every unit on the host into `.c4pc/perl-cc`: 92 units, all 50
  core units and 42 of the extensions'. Unicode::Normalize is left out,
  because its Makefile.PL wants the Unicode tables that mktables writes.
  - `test-c4ix-perl-cc` (hand, about 30 minutes) compiles regcomp.c, sv.c,
    toke.c, av.c, POSIX.c and Encode's byte_t.c inside C4IX, and holds each
    object to the host's, byte for byte.
  - `perlcc.py check -p K/12` does every unit, in 12 pieces of about 26
    minutes. Done once for the release (2027-01-01, on talos): all 92
    objects the host's, the pieces 18 to 28 minutes each, 267 in all.
- `test-c4ix-perl` (hand, 2 minutes after the build) holds the built perl
  to the host's perl 5.40 on PostgreSQL's genbki.pl, Gen_fmgrtab.pl and
  ecpg's parse.pl, and on 13 small programs: 91 outputs, byte for byte.

A C4IX second under c4pc-host runs fast: it counts cycles at `-hz` (20 MHz
by default) while the engine runs some 400 million a second. Times inside
the machine, files' times and its timeouts with them, run 8 to 20 times
ahead of the host's. So the minutes here are the host's. `BUILT_REUSE`
across long sessions finds the new session's files older than the last
one's, so a build is never resumed that way. perl's re/speed.t 58 (a 2 s
limit) failed on it.

What perl found, and was mended:
- c4lc: setjmp anywhere in an expression (P1, in c4fc too); Configure's
  probe `void *(*(p()))()`, a function returning a function pointer; `?:`
  with a null pointer arm and `*fp` as a value; and its arena. Every perl
  unit has 6 to 8 million cells live while perl.h is read, and the arena,
  growing to four times that, grew into swap until a malloc failed (at 256
  MB "cannot allocate gc mark state", at 512 "string:alloc"). Now a grow
  that fails keeps the old mark state, and C4IX's cc gives c4sc a ceiling
  (`-C`) from the memory the machine has free: free memory only, less a
  quarter for the compiler's strings. The file cache is not counted,
  as it is given back only when the kernel's own allocations find none:
  with it counted, re_exec.c ran out of strings after six units in one
  session.
- libc: `siginfo_t`, `tcflow`, `tcsendbreak` and `ctermid`, the termios
  and ITIMER names, strerror's texts, the socket constants as macros, and
  `getlogin_r`. In the kernel: unlink and rename of a file still open (an
  orphan list on ext2), and a task killed while asleep giving back its
  files (op/sub.t's hang under TEST). Busybox gained pwd (io/fs).
- the Makefile: the `%.c: %.y` and `%.c: %.l` rules are cancelled, as GNU
  make had rewritten perly.c with the host's bison.
- in the fork: hints/c4ix.sh; Configure's `-r` and the calls libc renames
  at 32 bits given as defined; `NO_ENV_ARRAY_IN_MAIN` (a 3-argument main
  takes argc as argv on C4IX); PerlIO::encoding and PerlIO::via static
  (`:encoding()` layers); Encode::EBCDIC.
- perl's own tests (P5) pass but for op/stat 48 (`-t` on STDIN), op/time 7
  (a change to `$ENV{TZ}` at run time) and re/speed 58 (the clock, above).
  re/fold_grind_u and re/pat_psycho are too slow in C4IX.
