# C4IX — a Linux-like operating system, compiled by c4lc

C4IX is a ground-up successor to C4KE: written against c4lc's extended
language (structs and friends), built as separately compiled objects
linked by c4rlink, optimized end to end by `c4lc -O`, targeting c4m.
(It was first planned with a degraded plain-c4 mode via the c4l loader;
that was dropped on 2026-08-04 -- see 4.1. Under plain c4, C4IX runs
through c4m itself: c4 -> c4m.c -> C4IX, `make test-c4ix-c4`.)
The name is the user's, from an earlier rewrite attempt.

STATUS (2026-10-21): X0–X6 done, plus directories and the preemption
fixes (section 6). Since X6 C4IX has been built on the machine that
runs it (the ladder), gained a sleep syscall, `gui`, a Windows-style
desktop (docs/c4ix-desktop.md), a lazy disk, compilers that run inside
it, a root archive it rebuilds itself from, shared libraries and a
libc, and CPU accounting; "Since X6" at the end of section 6 lists
them. Sections 1–5 are the original design and keep its dates.
`src/c4ix/README.md` has the current build, run and test targets.

STATUS (2026-11-21): since that line, C4IX has persistence on drive 1,
a kernel log, the root archive read where it is kept, an MMU with swap
(docs/c4ix-mmu.md), several CPUs (docs/c4ix-smp.md), threads (2026-12,
docs/c4ix-threads.md), nice, the run
queue, pipe-poll wakes, the kernel's memory given back and moved once
tasks have gone, and a loader that reads a program's code where it
goes. Each has a dated entry below. C4IX's own accelerators run
libarc's CRC-32 and inflater on libjs (`src/c4ix/accel.mjs`,
docs/accel.md 7, 2026-11-16). The desktop's kernel calls, `SYS_FDGIVE`
(247) the newest, are in docs/c4ix-desktop.md.

Everything here builds on docs/c4lc-design.md (the compiler) and
docs/internals.md §6.5 (the c4l loading system).

## 1. Why a rewrite

C4KE is written in the bare c4 subset: every kernel structure is an
int array indexed by enum offsets (`task[TASK_NICE]`), IO goes
straight to the host (PRTF prints to stdout, unredirectable), and the
whole kernel is one 3300-line translation unit compiled in one shot
(3300 lines when this was written; `src/c4ke/c4ke.c` is about 4,600
now).
Each of those is a language problem, not an OS problem. Fix the
language, and the OS gets to be ordinary readable code.

## 2. The language: c4lc L7

The compiler grows past the c4 subset. c4cc stays where it is — the
oracle for the old subset — and gcc becomes the differential oracle
for everything new (same source, same output, both compilers).

### 2.1 Structs, unions, typedef

- `struct T { ... };`, `union T { ... };`, `typedef`, member access
  via `.` and `->`, `sizeof(struct T)` and sizeof of typedef names,
  pointers to structs (including in casts), arrays of structs,
  struct-typed globals and locals.
- NOT in L7: struct-by-value parameters, returns, or whole-struct
  assignment (use pointers and memcpy — kernels do anyway); bitfields;
  nested struct *values* as members (struct pointers as members are
  fine); multi-dimensional arrays.

**Type encoding** stays integer, extending c4's: `CHAR=0, INT=1`,
`+2` per pointer level. Struct types live at `1024 + 64*id +
2*ptrlevel` — 64 per struct leaves 31 pointer levels, and `ty >= 1024`
is the "is a struct type" test. The parser owns the struct registry
and typedef table (it must, to resolve `struct T` and typedef names
while parsing — the classic lexer-hack, solved by construction).

**Layout**: every member starts word-aligned; char array members
occupy `(n+7)/8` words; `sizeof(struct)` is a word multiple. Simple,
predictable, and never compared against gcc's layout — the oracle
compares program OUTPUT, not offsets.

**Semantics changes in codegen**: pointer arithmetic and indexing
scale by the ELEMENT SIZE (struct pointers step by the struct size —
real C semantics, verified by the gcc oracle; int*/char* keep their
old 8/1). A struct-typed name evaluates to its address, like arrays;
loading or assigning a whole struct is an error.

### 2.2 C99-flavored conveniences

- `do { } while (e);`
- Compound assignment `+= -= *= /= %= &= |= ^= <<= >>=`, desugared by
  the parser to `L = L op R`. Caveat, documented: the lvalue is
  evaluated twice, so `a[i++] += x` is wrong — the linter rule is the
  same one kernels already follow.
- Declarations anywhere in a block, with block scoping and
  NON-CONSTANT initializers (`int x = f(a);`). The AST makes this
  cheap: a pre-pass over the function body assigns every declaration
  a frame slot so ENT still reserves the whole frame up front;
  initializers become ordinary assignments at the declaration point;
  the symbol list save/restore at block boundaries gives scoping.
- `continue` (already works), `for` (already works, better than c4cc).

## 3. The toolchain: c4lc L8

- `c4lc -c file.c -o file.c4o`: compile one unit, leaving undefined
  externs as SYMBOL-typed patches (positive patch types) instead of
  exit-stubs, with a full symbol table (defined + extern entries).
  c4rlink already merges objects, resolves symbols, rebases segments,
  and has `-r` library mode for `.c4l` archives — it was built for
  this.
- Build shape: `c4lc -O -c` each module, `c4rlink` the objects plus
  `libc4ix.c4l` into the kernel image and into each userland binary.
- Full optimization everywhere: tree passes per module; the peephole
  passes run per module (post-link peephole is a later option).

## 4. The OS: C4IX

### 4.1 Principles

- **Syscalls own all IO.** Userland never executes PRTF/OPEN/etc
  directly: binaries run in protected mode, the VM traps privileged
  opcodes into the kernel (the mechanism C4KE proved), and userland's
  printf is a LIBRARY over `write(fd, buf, len)`. That single decision
  is what makes redirection, pipes, and ttys possible.
- **Everything is a struct.** Tasks, fds, vnodes, wait queues:
  ordinary c4lc structs.
- **C4IX targets c4m.** (Revised 2026-08-04.) It is not a plain-c4
  program and does not try to be: its images use extended opcodes
  (C4CY, PUTC) and indirect calls (JSRI/JSRS) that the base VM does
  not have -- `./c4 c4l.c c4ix.c4r` dies on "unknown instruction 52".
  The layer that degrades to plain c4 is **c4m itself**, which is a
  c4 program: `./c4 c4m.c load-c4r.c -- c4ix.c4r` runs the whole
  system under an unmodified interpreter, just slowly. C4LM is the
  project written for plain c4 directly; every kernel above it
  requires c4m.
  The kernel still detects its host via `__c4_info()`. The
  cooperative/no-protected-mode paths were kept for a while as the
  degradation story, never reached because c4m always reports itself;
  they were removed on 2026-10-21 ("Plain c4 support removed", end of
  section 6), and a host that is not c4m is refused at boot.

### 4.2 Milestones

- **X0 — boot.** Kernel of 3+ objects linked by c4rlink, boots on c4m,
  prints via its own kprintf, runs one init task, clean shutdown.
  Also booted under `./c4 c4l.c` at the time (degraded path proven
  early; dropped on 2026-08-04, see 4.1).
- **X1 — tasks.** DONE, see §6. Tasks on the linked list X0
  established (no fixed table, no TASK_MAX), scheduler (preemptive on
  c4m via cycle interrupt, cooperative fallback) context-switching
  along the round-robin walk task_next() already provides, fork-less
  spawn from .c4r images (loader in-kernel), wait/exit. Task
  allocation moves from malloc-per-task to **SL4B**, a Linux-style
  slab allocator with per-struct caches (tasks first; fds and vnodes
  join it in X3).
- **X2 — syscalls.** DONE, see §6. Protected mode on, trap-based
  syscall layer: write/read/open/close/spawn/wait/exit/yield/sbrk/
  getpid. Userland libc4ix (printf over write) as a `.c4l` library.
- **X3 — IO.** DONE, see §6. Per-task fd table, vnode layer: console,
  RAM files, pipes. `dup2`, and with it redirection.
- **X4 — shell.** DONE, see §6. c4ix-sh: argv parsing, `>` `<` `|`
  `&`, builtins enough to demo `cat file | wc > out`.
- **X5 — polish.** DONE, see 6 and 7. Suite and benchmark ported;
  boot-cycle and workload measurements against C4KE.
- **X6 — C4KE compatibility.** DONE, see 6.2. C4KE's own binaries run
  unmodified as C4IX tasks: its syscall ABI is a second door into the
  same trap gate, and answering it costs one module.

### 4.3 What gets reused

- c4m unchanged (traps, cycle interrupt, protected mode are enough).
- load-c4r's format knowledge; the in-kernel loader is new code
  against the same .c4r format.
- C4KE's hard-won lessons (documented in internals.md): trap design,
  the idle-task discovery dance (C4IX will pass the idle address
  explicitly instead), RAM-FS opcode interface if kexts are wanted.

### 4.4 Priority: nice (2026-10-23)

Scheduling was a plain round robin: equal slices, and a task that woke
from a sleep waited for whatever ran to finish its slice. Under C4DOS or
on the bare machine a game has the machine to itself; inside C4IX, top,
the shell and persist each took whole turns from it. So a task now has a
**nice**, -10 (most favoured) to 10, and 0 for most. While every task has
0 the scheduling is exactly the round robin it was.

A favoured task is served **sooner**: when it wakes, from a sleep, a pipe
or a wait, it preempts a less favoured task at the next trap. It does not
wait out that task's slice (sched.c, `sched_waker`). It is also served
**longer**: a turn of 1 - nice slices in a row (`sched_turn`).

The turns still go round, so a favoured task that never sleeps cannot
starve the rest. That matters most for a game in a window, because the
desktop is what draws it. Strict priority was rejected for exactly that
reason. A positive nice is the other way: such a task is preempted by
any less nice task that wakes.

Children start with their parent's nice. `SYS_NICE` (243, `unice` in
libc4ix) sets and reads it. `nice` is the command:
- `nice -n -5 cc big.c` runs a command at a given nice, and Unix's
  `nice -5`/`nice --5` spellings work too;
- `nice -p PID [N]` reads or changes a running task's.

Doom, Duke Nukem 3D, Quake, Rise of the Triad and Tyrian ask for -5
themselves on C4IX, and Wolf3D does when it draws (not in a timedemo
with nothing shown). On one CPU, a spinner at -3 beside one at 0 gets
4.6 times the cycles
(test-c4ix-smp.sh checks for more than three).

## 5. Testing

- L7: gcc differential on every language feature (c4cc cannot compile
  structs; gcc can). The battery pattern from c4lc L3.
- L8: link a multi-object program, byte-compare behavior against the
  same source compiled whole; c4rlink's existing test-link extended
  with c4lc objects.
- C4IX: boot pins like test-c4lc's kernel pin; per-milestone
  functional tests (X3: redirect a program's output into a RAM file
  and read it back; X4: pipe two programs).

## 6. Status

- [x] L7 structs/typedef/unions + C99 conveniences (2026-08-03: full
      feature set gcc-differential-identical, plain and -O, pinned by
      src/tests/c4lc_l7.c in test-c4lc; struct parameters remain
      pointer-only, whole-struct assignment intentionally rejected)
- [x] L8 objects + linking (2026-08-03: `c4lc -c` emits .c4o objects —
      undefined prototypes become extern symbols with SYMBOL-typed
      patches, main optional (entry -1), static/extern attrs carried
      so c4rlink's merge rules apply; -O keeps every non-static
      function as a dead-elimination root. Verified: c4lc objects
      link with c4cc objects in either direction; an L7 struct
      program built from separately compiled -O objects matches the
      whole-program compile and gcc. Extern DATA followed on
      2026-08-03 (`7d784f6`): extern globals become class-Glo
      ATTR_EXTERN symbols, c4rlink rebases Glo values by the data
      offset and resolves their symbol patches to DATA patches;
      pinned by test_link_e/f against gcc. The kernel uses it for
      task_head.)
- [x] X0 boot (2026-08-03: src/c4ix/ -- six modules (boot, con, va,
      host, task, init) each compiled `c4lc -O -c` and linked by
      c4rlink into c4ix.c4r; boots natively on c4m and (then)
      degraded on plain c4 via the c4l loader, pinned exactly by
      `make test-c4ix` against src/c4ix/tests/. Host detection via one
      INFO opcode (0 = plain c4, true only while c4.c carried extended
      opcodes; reverted in 29d6f57, and the c4l route went with 4.1's
      revision). Console is kprintf over PUTC only. Tasks are a
      malloc'd singly linked list -- no TASK_MAX -- with task_next()
      wrapping tail->head, the walk X1's context switch slots into;
      init runs as task 0 and task_shutdown() frees the list before
      the shutdown banner. Varargs lessons, learned the hard way:
      (1) the stock stdarg.h keeps its va area in per-unit statics
      which never merge across objects, so C4IX owns ONE va area in
      va.c behind extern functions (__c4cc_make_va resolves to it at
      link time); (2) va_end must see the va_list exactly where
      va_start left it -- it re-reads the count slot to pop the va
      area -- so consumers walk a copy (kprintf's ap/walk pair);
      (3) `va_list a, b` declares b as plain int -- one declarator
      per line.)
- [x] X1 tasks (2026-08-03: nine modules -- sl4b, sched and loader
      join X0's six. ONE switch mechanism, TWO backends behind the
      same saved-state format: on c4m every switch runs in a trap
      handler (soft trap = yield, cycle interrupt = preemption) that
      rewrites its own parameters for TLEV; on plain c4 sched_yield
      rewrites its own frame pair and returns through a double LEV
      (test_coop_switch.c's proof, verified under c4lc plain/-O on
      both hosts before building on it). Fresh tasks are forged
      SV_FRAME states both backends resume; task_shim turns an
      entry's return value into task_exit. SL4B slab caches allocate
      task structs (stacks and images stay malloc: variable-size).
      sched_lock/unlock = interval masking, nestable; kprintf lines
      and the shared va area are lock-bracketed (a preempted
      make_va's globals would otherwise be clobbered mid-flight).
      task_spawn: in-kernel c4l.c-port loader, constructors at load,
      destructors counted but not run (X1 debt), image freed on
      reap. sched_stop() disarms the trap machinery before teardown
      -- without it the cycle interrupt fires into the freed task
      list after main returns. Pins: exact boot transcripts per host
      (src/c4ix/tests/x1-*.txt); the cooperative ping/pong runs
      under sched_lock so its interleaving is pure round-robin on
      both hosts, and the preemption demo prints only booleans
      (busy tasks that never yield each observed the other mid-run),
      verified stable across preemption intervals 7777/10000/43210.)
- [x] X2 syscalls (2026-08-03: sys.c joins the kernel, libc4ix.c4l
      and c4ix_user.h join userland. TWO DOORS, one dispatcher:
      (a) the gateway -- userland executes custom opcode SYS_* (>=
      200), unknown to c4m, so it raises TRAP_ILLOP into the same
      handler that does context switches; (b) plain c4 has no traps
      at all, so the loader injects &sys_dispatch into the image's
      __c4ix_systable global (found by walking the .c4r symbol
      section) and libc4ix calls it directly. libc4ix picks its door
      once, in its constructor, by whether the slot was filled.
      Spawned tasks are PRIV_USER and resume in c4m's protected mode
      -- the handler assigns its own `mode` parameter, which TLEV
      loads. So a program that never heard of C4IX and just calls
      printf traps on PRTF and gets EMULATED onto sys_write: the
      argument count comes from returnpc[1] (the compiler always
      emits "PRTF; ADJ n"), which is how redirection reaches
      unmodified binaries. c4m change: the EXIT guard, commented out
      since the C4KE work, is enabled -- a protected task calling
      exit() must not halt the VM. C4KE is unaffected (its PM is
      compiled out) and `make test` confirms it.
      Two performance bugs found and fixed by measurement, both
      worth remembering: task_wait SPUN on sched_yield (now parks in
      TS_WAITING and sched_waitdone delivers the exit code on wake),
      and libc4ix's formatter wrote ONE CHARACTER PER SYSCALL --
      through the trap gateway that is a kernel round trip per
      letter. Buffered to one write per call, the uhello run went
      from >30s to 0.107s.
      Pins show the boundary working from both sides: on c4m the raw
      printf program costs 2 syscalls (trapped and emulated) and the
      libc4ix program 172; on plain c4 the same raw program costs 0
      (no boundary to enforce) and libc4ix 9 via the direct door.)
- [x] X3 IO (2026-08-03: vfs.c joins the kernel -- the classic three
      layers, because dup2 and pipes need exactly them. A VNODE is
      the thing (console, RAM file, host file, pipe); an open FILE
      description holds flags and position; an FD indexes a per-task
      table. dup2 points two fds at ONE description (shared
      position), while two opens get two. Spawning CLONES the table,
      sharing descriptions -- which is redirection without fork: set
      fd 1 up, spawn, put fd 1 back. vnode and file objects come
      from SL4B caches, as X1 planned. RAM files are the only
      writable storage (no write() opcode exists), and open()
      consults them before the host, C4KE's rule.
      Blocking reads use RESTARTABLE syscalls: a task reading an
      empty pipe parks in TS_BLOCKED and the handler rewinds its pc
      one word, so on wake it re-executes the syscall opcode with
      its arguments untouched on its own stack. Kernel-context
      callers spin on yield instead. Demonstrated by init doing a
      shell's job by hand: a RAM file written and read back; the
      UNMODIFIED raw-printf program run with fd 1 redirected into a
      RAM file (58 bytes captured on c4m; 0 on plain c4, which the
      pin states outright -- no protected mode means a raw printf
      never reaches the kernel); and uecho | uwc through a real
      pipe, which works on both hosts.
      Four bugs worth remembering, all found by measurement:
      (1) freeing an exiting task from inside the trap handler frees
      THE STACK THE HANDLER IS RUNNING ON -- corpses now go on a
      reap list drained at the next safe point (C4KE's idle-task
      lesson, relearned);
      (2) the shared va area was not preemption-safe: push happens
      at the call site, pop in the callee, so an interleaved task
      could rewind the cursor below live arguments. make_va now
      holds sched_lock until va_end, making variadic calls atomic;
      (3) a prototype CANNOT shadow a c4lc builtin -- uwc's read()
      compiled to the READ opcode, which only worked on c4m because
      protected mode trapped it. Hence libc4ix's u-prefixes;
      (4) the root cause of a week of heisenbugs: c4m's TRAP_ILLOP
      site did not force MODE_UNPROTECTED like every other trap
      site, so a syscall from a protected task ran the handler still
      protected and its first putchar raised a nested trap. Fixed in
      c4m.c; C4KE is unaffected because its PM is compiled out.)
- [x] X4 shell (2026-08-03: src/c4ix/user/sh.c -- an ordinary
      userland program, protected mode and all, built from nothing
      but X2/X3 syscalls. Pipelines of any length, `<` and `>`
      redirection, `&` background jobs with `jobs`/`wait`, builtins
      exit/jobs/wait/cd/help, `#` comments, and operators that need
      no surrounding spaces (`cat f|wc` parses). Commands resolve
      bare names to c4ix-<name>.c4r; anything with a dot or slash is
      a path. Joined by cat.c, and echo/wc renamed from the u-prefix
      (that prefix belongs to libc4ix FUNCTION names, which must not
      collide with c4lc builtins -- program names should read like
      commands).
      There is still no fork. A stage runs by pointing the SHELL's
      own fd 0 and fd 1 at that stage's ends, spawning -- the child
      inherits the table -- and then restoring. init's X3 code did
      this by hand; X4 hands the job to userland, which is the point
      of the milestone. Two details worth keeping: a background
      command's argv must outlive the line that spawned it, since
      children read argv out of the parent's memory, so every spawn
      gets its own copy; and the shell's line reader buffers, because
      through the trap gateway a per-character read is a kernel round
      trip (the X2 lesson). Quotes, `$` inside words and variables came
      on 2026-12-11, and the rest of a POSIX shell's language on
      2026-12-12: §6.1, "The shell: a POSIX shell's language".
      `cd` deliberately reports that the filesystem is flat rather
      than pretending to succeed -- there are no directories yet.
      Pinned by src/c4ix/user/demo.sh, whose output is now identical
      on both hosts.)
- [x] X5 polish (2026-08-03: SYS_CYCLES and SYS_TASKINFO join the
      syscall set, with ps.c reading the task table one fixed-shape
      record at a time -- userland cannot walk kernel memory. bench.c
      carries C4KE's own pi/factorial workload verbatim so the
      compute numbers mean the same thing, plus microbenchmarks for
      the things C4IX actually costs. test.sh is the suite: the C4KE
      .c4r tests cannot run here (they are binaries for a different
      OS, built against u0.h and its custom opcodes), so the COVERAGE
      was re-expressed against C4IX's interfaces and is driven by the
      shell -- every line also exercises spawn, wait, pipe and dup2.
      KNOWN OPEN BUG, deliberately not papered over: a backgrounded,
      redirected command can intermittently stall when it follows
      about a dozen other commands. Adding any per-command output
      makes it complete, which is a scheduling race, not a logic
      error. Ruled out: descriptor exhaustion (saved fds stay at 4/5
      all run), per-command fd leaks, four-stage pipelines, cat on a
      missing file, truncate-and-rewrite, and background jobs in
      isolation. It is kept in src/c4ix/user/stress.sh, OUTSIDE the
      pinned suite, rather than pinned in whatever state passes.)

- [x] Directories (2026-08-04: the RAM filesystem became a tree. A
      vnode can be VN_DIR with child/parent links, names are single
      COMPONENTS rather than whole paths, and resolution walks one
      component at a time from either the root or the task's working
      directory -- which is what makes "." and ".." mean anything.
      Each task carries a cwd, inherited on spawn, so a child
      resolves relative paths where its parent stood. New syscalls:
      chdir, mkdir, getcwd, readdir (index-based, so userland never
      sees a kernel pointer). `cd` and `pwd` became real shell
      builtins -- they change the shell's own state -- while `ls` and
      `mkdir` are programs. cd's honest "this filesystem is flat"
      message is retired.
      One consequence worth stating: intermediate directories are NOT
      created implicitly, because open() does not do that in any
      Unix. `/ram` therefore exists from boot -- before directories
      it was simply one flat name among many, and paths like
      `/ram/out` would otherwise have stopped resolving.)
- [x] Preemption races fixed (2026-08-04, three of them):
      (1) the trap handler claimed its re-entry guard AFTER masking
      the cycle interrupt rather than before, so an interrupt landing
      in that window ran the whole non-reentrant handler recursively
      -- the source of the garbage program counters;
      (2) fd and vnode reference counts were mutated by preemptible
      kernel tasks without masking, so a preemption mid-update could
      free a description another task still held;
      (3) **the preemption mask was global rather than per-task**,
      and this is the interesting one. c4m zeroes the cycle interval
      whenever the interrupt fires and relies on the handler to
      re-arm it. The handler re-armed only when the mask depth was
      zero -- but the depth belonged to the MACHINE, so a task that
      held the mask across a context switch handed the next task an
      interrupt-masked machine. A compute-bound task landing in that
      state never traps again: it simply runs, burning cycles, while
      nothing else is scheduled and nothing can stop it. The depth
      now travels with the task, saved and restored by both switch
      backends, and the re-arm reflects whoever is about to run.
      The same shape exists in C4KE, which is where this was first
      observed: `critical_path_start/end` set the interval globally,
      and `ih_cycle` restores an `old_ih_cycle_interval` captured in
      the outgoing task's context. That is a plausible explanation
      for its long-standing "rogue task" -- one process with a cycle
      count thousands of times everyone else's, issuing no traps,
      starving the rest.
      Measured: the stress script went from 0/4 to 4/4 at five times
      the shipped preemption rate.
- [x] Preemption race four, and the end of the stall (2026-08-05):
      **a trap handler cannot re-arm the interrupt from inside
      itself.** It does not own the registers -- TLEV installs them,
      several instructions after the handler's last statement. So
      between `sched_cur = n` and that TLEV the scheduler said one
      task was running while the machine still ran another, and an
      interrupt landing in the gap saved the outgoing registers into
      the incoming task and restored the incoming task's stale ones.
      The contexts swapped; one then built a trap frame over the
      frame the other was parked on, and the machine spun forever on
      a TLEV whose frame returned to itself. Caught under gdb as a
      self-referential frame at `tlev_instruction`, then reproduced
      exactly with a trap/TLEV ring buffer in a scratch VM.
      The fix is in the VM, because the window cannot be closed from
      the kernel: c4m's new `CONF_TRAP_RESTORES_INTERVAL` makes the
      interrupt mask part of the trapped context, saved at trap entry
      into frame slot bp+9 and restored by TLEV. C4IX opts in and
      declares an eighth leading parameter on `sched_trap`, so it
      sets preemption for the INCOMING task by writing that slot; the
      machine stays masked until the switch is complete. c4m also
      refuses to interrupt a TLEV instruction at all, which covers
      kernels that have not opted in. Either alone fixes it; both are
      in. Handlers with the usual seven parameters -- C4KE's -- are
      untouched, because C4 numbers parameters down from the top of
      the frame.
      Measured: 4/4 at twenty times the shipped preemption rate, so
      the earlier reading of that failure as "below the handler's own
      cost, outside the design envelope" was wrong; it was this bug.
      The `spin 1`-from-the-shell hang and the `ps -s` hang are both
      this, and both pass now.)
- [x] Console input without stopping the machine (2026-08-05):
      a read on fd 0 blocks the HOST, and the host is the whole
      virtual machine -- every task stopped while one of them waited
      for a keystroke. console.c now opens a second descriptor on the
      same terminal with O_NONBLOCK (c4sh's technique, and it works
      on both hosts: on a delayed pipe, native c4m spun two million
      times without blocking and the c4-hosted chain a quarter
      million). vfs_readable answers for the console the same way it
      answers for a pipe, so a task waiting for input parks in
      TS_BLOCKED and rides the existing restartable-syscall path;
      nothing new was needed in sys.c.
      Two things fall out of it, one good and one that had to be
      paid for. The good one: Ctrl-C works at an idle prompt, since
      the VM is no longer parked inside a host read. The cost: the
      idle loop now really is a loop, so it backs off with an
      escalating nap (100us doubling to 20ms) and the machine sits at
      0% CPU at a prompt; and polling costs a host read() every time
      the scheduler asks, once per blocked reader per scheduling
      decision, so console.c rate-limits the actual read to one per
      100k virtual cycles. Virtual cycles stop during the nap, which
      is why the idle loop calls con_wake() to reopen the gate.
      Two signal bugs surfaced with it, both real and both older
      than the change. c4m delivered a pending signal regardless of
      the interrupt mask, so a Ctrl-C landing while the kernel was
      inside its own trap handler hit the handler's re-entry guard
      and was DROPPED; signals are now deferred while masked (for
      kernels that opted into trap_restores_interval, since only they
      have told c4m that a zero interval means masked). And Ctrl-C
      cancelled "the current task", which stopped being the right
      answer once the idle loop ran alongside user work. C4IX has no
      process groups but does not need them: a shell waits on the job
      it is running, so the foreground task is the user task that
      another USER task waits on -- init waits on the shell the same
      way, which is exactly why the waiter must be userland. A '&'
      job has nobody waiting on it and is left alone, and a Ctrl-C
      typed while any shell sits at a prompt cancels nothing at all.
      Since 2026-12-09 that is the session's own shell at its prompt
      only: a job waiting for a line (passwd asking for a password,
      cat) is in front and is interrupted; c4ix-sh, when interactive,
      takes SIGINT and does nothing with it, so a shell run from the
      shell keeps going at its own prompt.)
- [x] X6 C4KE compatibility (2026-08-05): C4KE's binaries -- ps, top,
      spin, bench, benchtop, innerbench -- run UNMODIFIED as C4IX
      tasks, including innerbench's nested-kernel mode. See 6.2 for
      the design, the measurements and the parts that were not
      obvious. Pinned by `make test-c4ix-c4ke`.
      Two changes to C4IX proper came out of it and are worth having
      on their own. printf became real in both implementations, which
      is what `make test-c4ix-fmt` now pins by driving one format
      string through the userland formatter AND the trapped-PRTF path
      and comparing. And the idle loop reaps: a zombie used to be
      released only by whoever waited on it, so a parent that never
      waits -- innerbench spawns several benches and can only wait on
      one -- left them on the list for the whole run. Only children of
      USER tasks are swept, and that is not caution: kernel code waits
      by POINTER and holds those pointers across waits, so sweeping
      init's second child while it waited on its first handed
      task_wait a dangling pointer. Userland only names a task by id,
      and a reaped id is answered from a 32-entry table of recent exit
      statuses.
      The shell gained `kill [-SIG] %JOB|PID` at the same time, since
      `jobs` could list a background task and nothing could stop it.

### Since X6 (from 2026-08-09; each entry dated)

- **c4r v3** (78c3601, 2026-08-09): the loader reads BSS and data of
  any size (no 256 KB cap).
- **Built on the machine that runs it** (36b58b8, 2026-08-23, and the
  climb after it): c4rlink reads and writes the RAM filesystem, so C4KE
  compiles C4IX's twelve modules and links them in-machine
  (`c4ix-src.tar`, `b4ke -f c4ix.b4k`). docs/ladder-plan.md,
  docs/climbing-the-ladder.md; `make test-c4dos-c4ix32`.
- **Cycles in two words** (f5c82a1, 2026-08-28): `sched_add_cycles`
  keeps billions and the rest, so `ps`/`top` stop printing negative
  time on long runs.
- **c4th on C4IX** (664ffdb, 2026-08-25): the loader looks in the RAM
  filesystem (docs/c4th-design.md, B6).
- **libc4ix declines under C4DOS** (fb6bf7a, 2026-09-06) instead of
  trap-storming, using the `__c4dos_api` patch as the probe.
- **`SYS_SLEEP`** (220) and `gui` (5493bec, 2026-09-23): a task parks
  on the clock (`umsleep`); `user/gui.c` is the libjs display demo as a
  C4IX program (natively it prints `gui: not fitted`).
- **The desktop** (a38e63a, d5a9ff4, 2026-09-23): `c4ix-desktop.c4r`,
  six modules in `src/c4ix/user/desktop/`, with `SYS_AVAIL`,
  `SYS_INTR`, `SYS_CLOEXEC`, `SYS_STAT`, `SYS_UNLINK` and `SYS_RENAME`
  added for it. docs/c4ix-desktop.md is its design and tracker.
- **A lazy disk** (3f3bd65, 2026-09-24): `SYS_LAZYFILE`; vfsload makes
  each manifest entry a RAM file the kernel reads in on first use, and
  Explorer runs programs because `stat` says which files are programs.
- **Compilers inside C4IX** (e427c9c, 2026-09-24): the compatibility
  layer answers C4KE's RAM-filesystem opcodes and reports a trap
  handler, so c4cc, c4rlink and c4lc (on c4sp) write what they build
  into `/ram`; c4th, cpp and c4rdump are on the disk beside them, with
  `/usr/src/examples`. The loader now prefers a RAM file to the host
  file of the same name. `include/window.h` lets a program in a desktop
  Terminal use that window as a canvas.

- **The root archive** (branch c4ix-userland, 2026-10-19):
  `c4ix-root.tgz`, a reproducible gzipped ustar of the repo's text files
  (622 of them, 5.5 MB, 1.57 MB packed) plus `/usr/lib` and
  `/usr/include`, built by `build-images.sh`. `ARCHIVES` in
  `c4ix.vfs.txt` names it; vfsload starts `c4ix-tar x -C /` on it in the
  background and prints the task id. On a lazy web disk that is one
  request for all of it. libarc (`lib/archive.c`) is the inflater and
  tar reader, built `-mfuse` for the disk: about 530M instructions for
  the whole archive, 5.9 s under node. With it: `SYS_SPAWN` copies argv
  into the child (`ck_argv_copy`, which the compatibility layer already
  had), because vfsload exits before tar reads its arguments; RAM-file
  and pipe reads and writes copy with `memcpy`, not a byte loop (about
  a quarter of the unpack's cost); `VN_NAME_MAX` is 64 and `PATH_MAX` 256;
  Explorer holds 400 entries a folder and 256 folders ten deep; the
  shell's `wait` takes a task id.

- **Rebuilt inside itself** (branch c4ix-userland, 2026-10-19): C4IX
  runs `b4ke -C /usr/src/c4` over the root archive's tree and rebuilds
  the kernel, libc4ix, libarc, every userland program, the desktop and
  the c4cc-built toolchain into `/ram/build`. All 24 c4lc-built images
  come out byte for byte the host's. `user/b4ke.c` is a native port of
  C4KE's b4ke with B4KE2's verbs; DEPS needs a modification order, so
  vnodes carry `mtime` (a counter every create and write advances, out[3]
  of `stat`). c4sc needed more stack than C4IX's 64 KB, and running off
  the end took every task down, so a task stack is 256 KB (C4KE's), the
  lowest 64 words are poison checked at every switch (an overrun kills
  that task by name), and `SYS_STACK` (228) sets the stack a task's
  later spawns get -- b4ke's `$(STACK)`, 1 MB for c4sc. The shell tries
  `/bin/NAME` before `c4ix-NAME.c4r`, so `INSTALL.B4K`'s copies win.

- **Already built** (2026-10-21): the root archive ends with `/build`
  (then `/ram/build`) as `b4ke -C /usr` leaves it -- the host's own objects and images
  from build-images.sh, the same bytes -- so b4ke (and the IDE, which runs
  it) starts with all 86 steps up to date and an edit remakes only what it
  feeds. It works because mtime is the RAM filesystem's write clock: the
  archive puts those files after every source, objects before the
  libraries made from them and libraries before what links them. They go
  in the same archive because vfsload starts one task per archive, and
  two would unpack at once. The archive grows from 1.9 MB to 2.6 MB and
  its unpack from 5.3 to 8.2 machine-seconds (`wait 4`).

- **The repo is /usr; builds go to /build; no /ram** (2026-10-21). The
  archive unpacked the repo at `/usr/src/c4`, while `/usr/include`,
  `/usr/src/bin`, `/usr/src/examples` and `/usr/src/forth` held copies
  of some of the same files, so the same source had two names and a C4
  program's `#include <u0.h>` found nothing. Now `/usr` is the repo:
  its `src/` is `/usr/src`, its `include/` is `/usr/include` beside
  C4IX's own headers (no name is in both), and its docs, `Makefile` and
  `BUILD.B4K` are `/usr`'s; the BUILD.B4K files' `ROOT` is `/usr`. The
  manifest no longer makes the copies. `b4ke -C /usr` builds into
  `/build`. The whole tree is writable, so C4IX has no `/ram` -- that
  is C4KE's and C4DOS's -- and the kernel makes `/tmp` at boot for
  scratch files instead (init's demo, test.sh, cc's objects, the IDE's
  one-file builds, which land in `/tmp/NAME.c4r`).

- **`/proc/uptime`** (2026-10-26): the kernel's clock as a file, in the
  format c4m.c reads from a Linux host when plain c4 runs it
  (`c4_time_host`). So `c4 c4m.c` has a clock inside C4IX, and
  `innerbench -c` (src/bench) runs here. Two numbers, seconds with two
  decimals: the time since the VFS came up, then, where Linux has its
  idle time, the same clock in tenths of a second, because c4m's
  default reading takes that number's integer part times 100 as
  milliseconds (`c4m -a` reads the first). A `VN_PROC` vnode
  (`vfs.c`, `vfs_proc`): its bytes are made when it is read from its
  start, stat'd or fetched with C4KE's `OP_VFS_GET`. It can be read and
  sought, but not written, truncated, linked, renamed or removed, and
  `persist` never keeps `/proc`.

- **`cc`** (8b01e1a, 955bc82, 2026-10-21): `src/c4ix/user/cc.c` runs
  c4sc with c4lc's preprocessor and `/usr/include` on the include path,
  on a task's default stack (1 MB at first, then 4 MB, until 2026-10-25:
  c4lc's g:resolvecode recursed once per instruction, fixed in 29cbac9;
  c4sc needs 11 KB at most now), and links with c4rlink when given `-l`
  or more than one source. It defines `C4CC` and `__c4cc__`, as the
  Makefile does, so the repo's own programs (`/usr/src/tests/mandel.c`)
  build as they are. src/c4tui/demo.c takes 18 machine-seconds with
  it, against 344 with `c4sp c4lc.lisp`. The IDE's `:make` uses the
  nearest BUILD.B4K that names the file, and has cc build a `.c` file
  none names. Since c4lc has `float` and `double` (docs/c4-float.md),
  so has cc.

- **`c99`** (2026-12-20, for `./configure` on C4IX: helios
  `~/gate/plans/configure-investigation.md`): `cc` run as `/bin/c99` is
  driven as gcc and POSIX's c99 are, and builds against libc: `a.out`
  and `NAME.o`, inputs known by their suffix, `-E` (c4sc's `cpp` mode),
  `-L`/`-l`, ar's archives (linked member by member, through c4rlink's
  `--start-lib`), gcc's other flags taken and ignored, messages on stderr
  and silence on success, and every program linked against
  `/lib/libc.c4s` by c4rlink, so a call nothing defines fails the link, as
  autoconf's function checks need. `/bin/ld` is c4rlink, where libtool
  looks for a linker; `ar` is Busybox's (docs/busybox-port.md 2.8). The
  flags and what each means are at the top of `cc.c`; `make
  test-c4ix-c99` holds its answers to gcc's.
  Its headers are libc's, `/usr/include/libc`, and beside them the
  ports' (`PORT/c4/headers.txt`, `tools/port-headers.sh`): ncurses's
  `curses.h`, `ncurses.h`, `term.h`, `termcap.h`, `unctrl.h` and
  `ncurses_dll.h`, for `c99 ... -lncurses`, which links
  `/lib/libncurses.c4s` (2026-12-26, plan-bsdbuild B1; `make
  test-c4ix-bsdbuild`).

- **`c4configure`** (2026-12-22, configure step 4): runs a package's
  `./configure` as C4IX runs one. The package's `config.guess` and
  `config.sub`, here or a directory down, are made `/usr/share/misc`'s,
  upstream's with C4IX taught to them (`src/c4ix/misc`): the target is
  `c4m32-unknown-c4ix` or `c4m64-unknown-c4ix`, the C4 VM's word size, since
  the programs are the VM's on every host. `CONFIG_SHELL` and `SHELL` are
  `/bin/ash` (configure runs `config.guess`, `config.status` and libtool with
  `$SHELL`, and `/bin/sh` is C4IX's own), Busybox's tools come first on
  `PATH` while it runs, and `CC` is `c99`. `uname` is Busybox's, in both
  builds (`/bin/uname`): `-s` C4IX, `-m` c4m32 or c4m64, `-r` the kernel's
  version, `-o` C4IX. ash runs with a 4 MB stack (in a vfork child, after
  `ustack`): a task's 256 KB gave out in MySQL 5.1's `config.status`
  (2026-12-28). `make test-c4ix-configure` holds them.

- **c4m inside C4IX** (409e8c0, 2026-10-21): `/bin/c4m` is c4m.c built
  for the VM, lending its guest the outer machine's `FLT`, and the disk
  carries C4KE's kernel as `/usr/lib/c4ke.c4r`, so `cd /usr; c4m
  load-c4r.c -- /usr/lib/c4ke.c4r` boots C4KE to its shell as a C4IX
  task, and `\q` comes back. docs/c4-float.md; pinned by
  `libjs/tests/test-c4ix-c4m.mjs` in `make test-libjs`.

- **Shared libraries and a libc** (branch c4ix-userland, 2026-10-19).
  - *Linking:* `c4rlink -l LIB` links against a library without copying
    it in. The output keeps those symbol references and records
    `/lib/<base name>` in a static `__c4_needed` global (a symbol, so no
    `.c4r` reader needs to change).
  - *Loading:* C4IX's loader (`loader.c`) loads every library a program
    needs, breadth first and each once. It resolves the symbol
    references against the libraries' exports, and runs library
    constructors before the program's. A missing library or symbol fails
    the spawn by name.
  - *D1 (any library):* each task gets its own copy of the library, code
    and data.
  - *D2 (`-fpic` libraries):* the code is loaded once and cached, and
    each task gets only a copy of the data. c4lc's `-fpic` reaches every
    datum as `IMM off; PSH; IMM __c4_dbase; LI; ADD`. `__c4_dbase` is a
    word the loader gives the library, and the scheduler points it at
    the incoming task's data at every switch (`loader_switch`). The cache
    knows a library by its file -- its vnode's number, change and size
    (since 2026-12-14, `shlib_find`): one copied over is read again for
    the next task, which takes the old one's `__c4_dbase` slot, while the
    tasks running the old code keep it. Before, a new library took a
    reboot.
  - *Measured* on libc (18,088 code words, 1,236 bytes of data): per
    task, libc costs 1.2 KB instead of about 73 KB.
    - A first `libctest` run costs 3.42M cycles, against 3.35M with a
      non-pic libc loaded whole.
    - Later runs, from the cache, cost 3.15M, despite the four extra
      instructions per data reference.
    - Resolving `__c4_dbase` by id once per module, not by name per
      patch, is what keeps the first load level.
  - *Large programs* (2026-12-17). Midnight Commander (734K words of code,
    98,800 patches, 7,300 symbols) took 1,016M cycles to load: for each
    patch that names a symbol, the program's table was scanned for its id and
    then each library's for its name. The loader now makes a table of the
    program's symbols by id, where a symbol's address is kept once found, and
    each library has its exports in a hash by name. With no memory for
    either it scans as before. The loops over the patches read them as words,
    with the segment's address worked out once. The same load takes 24M
    cycles, and C4IX's own start to its first command 46M, from 116M.
  - *Loads without the relocation* (2026-12-20, ~/gate/plans/plan-noreloc.md).
    What was left of a big load was the relocation pass (vim: 22 M of its
    36 M instructions) and the loader looking again at what it had seen.
    - The pass is the host's where it can be: `CX_RELOC`, an op of C4IX's
      accelerators (docs/accel.md 7), with the same loop in C (`reloc_c`)
      where there are none. `--relocheck` (init) makes each pass both
      ways and compares them.
    - A library going into the cache keeps its exports' hash and its
      data's patches apart (`mod_keep`): each task's copy of libc's data is
      relocated from 760 patches, not a look at its 14,023.
    - The pass notes where the symbol patches are, and the link goes to
      them, not over every patch again.
    - `mod_read` walks the symbols once (`mod_symwalk`): the table by id,
      whether the image is `-fpic`, and its `__c4_needed` symbols, each
      name told apart by its length first.
    - vim now loads in 5.6 M (36 M before), Busybox 1.0 M (3.6 M), ls 0.14 M
      (0.32 M), at 32 bits with the MMU; on the Pi's 7-10 M a second, vim
      starts in well under a second. What is left is reading the code, the
      symbol walk, the link's own work and the MMU's mapping. The kept
      tables cost the kernel about 75 KB with four libraries cached.
  - *malloc* (2026-12-17). Every `malloc` was a trap into the kernel, and
    programs like glib's ask for thousands of small blocks. libc now takes
    chunks from the kernel (4 KB, doubling to 32) and gives blocks of up to
    1,020 bytes out of them, each size with a list of free ones
    (`libc/stdlib.c`); a larger block is the kernel's own as before. A
    program's chunks go back to the kernel when it ends.
  - *Directories* (2026-12-17). A search of a directory (`vfs_child`) and a
    listing of it (`vfs_direntry`) started at the first entry each time, so
    to list 1,000 files and ask for each was half a million steps. Each now
    goes on from where the last one in that directory ended, and comes round;
    an entry taken out ends that. A disk's directory, read in the first time,
    is no longer searched for each name it adds. mc opens 1,000 files in 52M
    cycles, from 190M.
  - *Restriction:* a `-fpic` library may use other shared code's
    functions, not its globals; the loader refuses otherwise. What libc
    has as globals it also gives by function: `errno` always, and `stdin`,
    `stdout` and `stderr` to a library compiled `-D __C4IX_SHLIB`
    (`libc.h`), as `/lib/libncurses.c4s` is (`ports/ncurses`).
  - *Pins:* `pictest` runs two tasks at once, which must keep their own
    `errno`, environment and stdout. With the switch disabled, task A
    reads B's `TAG` by its third iteration.
  - *libc:* `/lib/libc.c4s` (`src/c4ix/libc`) is the first `-fpic`
    library, built with c4lc's new `-fno-builtin`. `ls` was linked
    against a non-pic `/lib/libc4ix.c4s`; since "code out of the headers"
    below, every program but two loads `-fpic` libraries.

- **CPU accounting** (branch c4ix-userland, 2026-10-21): docs/c4ix-cpu.md.
  The trap handler charges cycles to the task they were spent on, as its
  own or as the kernel's on its behalf. The counts are 64-bit (`long
  long`), and the idle loop's naps are counted in machine ms.
  `SYS_CPUSTAT` (229) is one atomic snapshot, read through
  `include/cpustat.h`. System Monitor and top show System and System Idle
  Process rows, and the rows add up to 100%.

- **Plain c4 support removed** (2026-10-21, docs/c4ix-cpu.md step 10):
  the cooperative backend, the systable door and `host_type()`. A host
  without c4m's traps is refused at boot.

- **`SYS_EVWAIT`** (230, 2026-10-21, docs/c4ix-cpu.md step 11): sleep
  until a deadline, an event in a GUI ring, or data on a pipe the caller
  reads. The desktop's loop waits on it, and redraws only damaged
  regions.

- **`SYS_DISPLAY`** (240, 2026-10-23, docs/c4ix-desktop.md part
  thirteen): who has libjs's display. The desktop holds it and gives way
  to a program that asks (`include/display.h`). It has the display back
  when that program gives it up or dies.

- **`SYS_DISCARD`** (231, 2026-10-21): drop what a pipe holds unread,
  from either end, as a tty drops its input on Ctrl-C. A Command
  Prompt does it on Ctrl-C, so lines typed at a job that never read
  them are not run by the shell afterwards. In the same change,
  `/dev/stdin` and `/dev/tty` name a task's own stdin when that is a
  pipe (C4KE's shell under c4m in a Terminal polls them), and a
  read on a non-blocking descriptor with nothing yet returns -1.
  (Since plan-nonroot, `/dev/tty` is the controlling terminal alone --
  a pty's, or the console for a task on it -- and ENXIO with neither:
  C4KE's programs fall back to `/dev/stdin`.)

- **`SIGH` guarded** (2026-10-22): `__c4_signal` sets the machine's
  handler for a signal, which in C4IX is the kernel's own. A protected
  task that ran it replaced that handler with an address of its own,
  and the next Ctrl-C trapped into it, after the task had exited too.
  c4m, c4mpg, libjs and the board now trap it in protected mode, as
  they do USLP, and `sys_pmviolation` makes it the task's own handler
  (`ck_signal`, as a C4KE program's `signal()` does); C4KE's PM
  extension does the same. `libjs/tests/test-c4ix-sigh.mjs`.

- **`ITH` guarded** (2026-10-22): `install_trap_handler` sets the
  machine's trap handler, C4IX's own. `c4ke` typed at C4IX's shell
  started C4KE's kernel as a protected task, and its first act took
  that handler: every trap of every task went to C4KE's early handler,
  which serviced none of them. Under c4m, which runs its guests on raw
  addresses, C4KE then cleared and wrote text through its failed
  allocations into the TLEV word at 0x10, and the whole machine died
  ("illegal opcode 541148492", the bytes "LLA "). c4m, c4mpg, libjs and
  the board now trap ITH in protected mode, and `sys_pmviolation` kills
  the task, saying why. C4KE's PM extension hands the machine over, as
  the unguarded opcode did. libjs also drops guest stores to its ROM
  words (0x00-0x1F and the opcode names) and names the first on the
  console. `libjs/tests/test-rom.mjs`, `test-c4ix-c4m.mjs`.

- **Code out of the headers** (2026-10-22, asked for: "header files often
  have entire libraries worth of code in them").
  - *Where the code went.* The three headers of C4IX's own that held
    functions now hold their declarations only:
    - `libjs/guest/gui.h` (the display, 40 functions) has its code in
      `gui.c`;
    - `src/c4ix/include/window.h` (a Terminal's canvas) has its code in
      `window.c`;
    - `cpustat.h` has its code in `cpustat.c`.
    Each `.c` lies beside its header, and the header includes it unless
    `C4IX_SHARED` is defined. A program built as before therefore still
    builds: `cc prog.c` with `#include "window.h"` works unchanged. c4cc
    has no `#include`, so it is given the `.c` as well, as it is given
    the header (`c4cc gui.h gui.c gui-demo.c`). `/usr/include` has both.
  - *The shared libraries.* They are built `-fpic`, so their code is
    loaded once for every task:
    - `/lib/libc4ix.c4s` is `libc4ix.c` with `window.c` and `cpustat.c`.
      It used to be the static library's image under another name.
    - `/lib/libarc.c4s` is libarc (inflate, CRC-32, tar).
    - `/lib/libgui.c4s` is the display.
  - *The programs.* C4IX's programs are compiled `-D C4IX_SHARED` and
    linked `-l` against those libraries (build-images.sh, and the
    BUILD.B4K files that rebuild them inside the machine). The exceptions
    carry their libraries themselves:
    - `vfsload` runs before there is a `/lib`;
    - `splash` runs while the boot unpacks the root archive.
    `gui.h`'s globals are `gui.c`'s own. A program asks for them with
    `gui_width()`, `gui_height()` and `gui_events_ring()`.
  - *What it saved:*

    | program | before | after |
    |---|---|---|
    | `tar` | 59,666 bytes | 4,669 |
    | `crc32` | 58,893 | 3,896 |
    | `cat` | 25,504 | 2,501 |
    | `b4ke` | 58,876 | 35,873 |
    | `cc` | 45,606 | 22,603 |
    | the desktop | 911,844 | 836,799 |

    The root archive went from 2.90 MB to 2.82 MB compressed.
  - *Not moved:* the repository's own `include/` (`u0.h`, `c4ke.h`, the
    C `stdio.h` and the rest, also in C4IX's `/usr/include`) is for
    programs that run on C4KE or bare c4m, which load no libraries. Code
    in those headers is the only way they can share it.
  - *Memory.* A cached library keeps its file for as long as the machine
    runs, as the template of each task's copy of its data, and the loader
    read every image into a 4 MB buffer. With every program loading
    libraries, those buffers were a third of the heap. An image's buffer
    is now its own size: a RAM file is copied, and a host file, whose
    size the host does not say, is counted in 64 KB chunks and then read
    into a buffer that size. The heap in use once the boot has unpacked
    the root archive went from 24.6 MB to 16.6 MB.

- **Persistence** (2026-10-22, asked for: "browser storage persistence for
  filesystem changes"). C4IX's files are RAM, and every boot starts from
  the disk and the root archive. What changed now lasts, where the host
  gives the machine somewhere to keep it: host drive 1. In the browser
  that is IndexedDB, kept by the page; on the command line it is the
  directory `cli.js -w` names.
  - *`persist`* (`src/c4ix/user/persist.c`) does all of it, in userland:
    - `persist boot` is now the boot's unpacking task (vfsload runs it
      where it ran `c4ix-tar`, so it is still task 4). It unpacks the
      archives, writes every path there is to `/var/persist/base`, then
      lays the last session's saved changes over the tree;
    - `persist save`, or `sync`, writes the changes to the drive;
    - `persist status` lists them, and `persist forget` saves nothing, so
      the next boot starts clean;
    - `persist -d SECS` saves every SECS seconds while things change. The
      desktop's boot runs it every minute, and Power Off saves before the
      machine stops.
  - *What a change is.* The stamp on `/var/persist/base` (the VFS's order
    of changes, `ustat` out[3]) is the epoch. A path not in the base list,
    or stamped after the epoch, has changed. A path in the list that is
    gone was deleted. The saved changes are laid over the tree after the
    list is made, so the next save counts them as changes again and keeps
    them. `/tmp`, `/proc`, `/var/log` and `/var/persist` are never kept.
  - *What is kept* is one ustar archive, `1:c4ix-persist.tar` (since
    2026-11-02 that or `1:c4ix-persist-b.tar`, below): the changed
    files in the order they were changed, so that b4ke still sees an
    object as newer than its source, then `var/persist/whiteouts`, the
    deleted paths, which the next boot deletes again. It is streamed to
    the drive through c4bb's disk write registers (`DISK_WNAME` and the
    rest, 0x178-0x184), a 64 KB chunk at a time. The host replaces the
    file only when it is closed, so a save cut short leaves the last one.
    The registers are announced only by libjs (`C4I_C4MJS`), and `persist`
    does nothing on any other host.
  - *Upgrades* (plan-pgup, 2026-12-24). The saved changes are laid over
    whatever root archive the disk has. When it is not the one they were
    saved on, the boot says `persist: system upgraded`, and names each
    saved file at a path the new system ships (it wins) and each of its
    files that a saved deletion deletes again. Which system they were
    saved on is in the version stamp, `1:c4ix-persist.ver`
    (`c4ix-persist 2`, `snap a|b`, `base ID`), which each save writes
    once its tar is named. A boot whose walk finds nothing (a kernel
    older than persist) saves nothing that boot. The root archive's id
    is `DIGEST CRC TARSIZE` (the CRC-32 of the tar it inflates to, since
    2026-12-28; an older disk's `DIGEST TARSIZE` is held to its size
    alone); an archive that inflates to another size, or to a tar of
    another CRC, is a stale copy, read but not kept under that id. The
    page's side of a publish is in libjs/README.md, "Publishing".
  - *The shell* gained `rm` and `mv`, over the `uunlink` and `urename`
    syscalls that Files and the IDE already used.
  - *The boot script* (2026-12-10, docs/c4ix-ssh.md S3): `persist boot`
    runs `/etc/rc` with sh last, once the saved changes are laid over the
    tree, since the script is one of them; init runs it on a `--root`
    boot, which has no persist. In the background: nothing waits for it.
    `sshd on` puts the SSH server's line there.

- **A task's memory goes with it** (2026-10-22). `SYS_SBRK` (libc4ix's
  `ualloc`) was a bare kernel `malloc`, and so was `malloc` behind
  protected mode (`C4IX_OP_MALC`). Whatever a program did not free stayed
  allocated after it exited, and most programs free very little. A
  `b4ke -C /usr` build inside C4IX climbed towards the top of the 64 MB
  arena. The table shows the heap left in use by each further run of a
  command from the shell (32-bit image under libjs: `machine.heap.used`
  after `wait 4`, from the second run on, so caches already filled are
  not counted):

    | command | before | after |
    |---|---|---|
    | `cc -o /tmp/h hello.c` | 5,264,890 bytes | 0 |
    | `crc32 /bin/desktop` | 1,567 | 0 |
    | `ls /usr/src` | 536 | 0 |
    | `/tmp/h` | 15 | 0 |

    The boot itself keeps 220 KB less, from what `vfsload` and the
    unpack left behind. The last few bytes were the shell's own: it kept
    a copy of every command's argv, from before `SYS_SPAWN` gave the child
    a kernel copy. Now only a background job keeps its copy, and `wait`
    frees it.
  - *Most of cc's 5 MB was not SBRK.* It was c4sc, which cc runs: its
    4 MB stack (a task's default 256 KB since 2026-10-25), its code and
    data, and its argv, which `task_destroy`
    asked to free on every run and which were never freed. A user task
    whose `main` returns dies in `task_shim`, in its own context:
    `task_exit` yields until the trap handler takes it, and `sched_yield`
    raised that trap with `__c4_trap`. That opcode does not drop
    protected mode, on c4m or on libjs, so the handler ran protected. When
    cc exits, that handler reaps c4sc, which died a moment earlier. Every
    `free` in `task_destroy` then became a nested trap, and the re-entry
    guard at the top of `sched_trap` drops nested traps. A user task now
    yields through the syscall gate (`SYS_YIELD`), whose trap is
    unprotected. The first `cc` after boot now leaves 2.1 MB in use,
    the loader's caches, where it left 7.4 MB.
  - *How.* `task_ualloc` (task.c) puts a four-word header in front of
    each block: next, a back link to the word that points at the block,
    the size, and a magic number. That links the block onto the task's
    `ublocks` list. `free()` behind protected mode is `task_ufree`, which
    unlinks the block. A pointer without the magic is freed as before.
    `task_destroy` frees whatever is left on the list, next to the image
    and library data.
  - *Only protected tasks.* An unprotected task runs `FREE` on the host
    itself, which would be handed the block's middle, so its `ualloc` is
    still a plain `malloc` that it keeps.
  - *Nothing else holds a task's memory.* A child's argv is the kernel's
    copy (`ck_argv_copy`). Pipes, files and the console copy what is
    written to them. The exception is libjs's display, whose host writes
    events into the ring the task attached. A task killed while it is
    attached never detaches, so `task_destroy` clears `GUI_RING` when the
    ring lies in a block it frees. (A ring in a program's static data, as
    `raycast` has, is still the program's own business.)

- **POSIX processes and files, for Busybox** (2026-10-22, M7c of
  docs/busybox-port.md). Eight syscalls, 232–239, with libc's wrappers;
  `src/c4ix/libc/tests/unixtest.c` tests them all in `make test-libjs`.
  - *`SYS_VFORK`* (`sched_vfork`). The child borrows the parent's image,
    library data and heap; the parent parks in `TS_VFORK` until the child
    execs or exits, and then its vfork returns the child's id. The child's
    `SYS_SBRK` and `malloc` allocate for the parent, since libc's allocator
    lives in the data they share.
    - *Not the parent's stack.* On a register machine a vfork child runs on
      the parent's stack, below the frame that called vfork. On this stack
      machine that frame's caller F keeps its expression temporaries
      there -- in `pid = vfork()`, the address of `pid` -- and the child's
      first call would overwrite them and vfork's return address. So the
      child gets a stack of its own, and the trap returns it from vfork
      straight into F: pc is vfork's return address, bp is F's frame in the
      parent's stack, and sp is in the new stack, over a copy of what lay
      between vfork's frame and F's. F's locals are therefore the parent's
      own, as vfork promises (Busybox's `spawn()` reads a `failed = errno`
      the child wrote), and nothing the child calls touches the parent's
      stack.
    - libc's `vfork` must therefore execute the syscall itself, through no
      helper (it is libc4ix's, `__c4_opcode` direct). The usual rules
      hold: the child leaves by `execve` or `_exit` and never returns from
      F.
    - A vfork child gets every descriptor, close-on-exec ones too.
      Killing the parent kills the child, whose memory it was.
  - *`SYS_EXECVE(path, argv, envp)`*. The image loads first, and argv and
    envp are copied, so a failure is -1 with nothing changed. Then the
    task drops its image, libraries, heap and signal handlers, closes its
    close-on-exec descriptors, and keeps its id, descriptors and
    directory. The trap resumes it from a freshly forged frame
    (`sched_reload`) rather than from its trap registers, and the old
    stack, which the handler is standing on, is freed at the next trap.
    Since kernel 1.1.0 (2026-12-23) a `#!` script runs its interpreter
    (6.1, "#! scripts").
  - *`SYS_ENVIRON`*. The kernel keeps the environment execve passed
    (`env_vec`), and a spawned task gets a copy of its spawner's. libc's
    `getenv` reads it in on first use.
  - *`SYS_WAITPID(pid, st, options)`*: a child, or any child (-1), with
    `WNOHANG`; `st` gets the exit code and the signal that killed it
    (`killsig`, now kept for `kill` and Ctrl-C). A blocking waitpid parks
    and runs again when a child dies, so -1 needs no bookkeeping: the
    waiter is woken, not handed a child. A task that has used vfork or
    waitpid (`posix`) is left its zombies by the idle sweep, and a child
    swept before its parent asked leaves a ghost with the parent's id.
    Ctrl-C follows a `TS_VFORK` parent, or a waitpid(-1), to the newest
    live child.
  - *`SYS_LSEEK`* moves a RAM file's position, past the end too (the gap
    reads as zeros); anything else is -1, libc's `ESPIPE`.
  - *`SYS_FSTAT`*, and *`SYS_STAT`*'s third argument: how many words of
    the `ST_*` record (c4ix.h) to write, 0 for the four there always
    were. Added: the vnode's number (`ino`), its link count, a made-up
    mode (0755 for directories and programs, 0644 for files) and a
    device. libc's `struct stat` keeps its first four members where they
    were.
  - *`SYS_LINK`*: a second name, a `VN_LINK` entry in a directory that
    points at the file. A path that ends at one resolves to the file.
    Unlinking a file's own name while it has links moves the vnode into
    its first link's place, under that name, so open descriptors never
    notice. Only files: a directory with two parents would give `..` two
    meanings. `persist` keeps each name as a file of its own.
  - *Symbolic links* (2026-12-13, plan-basics F1): `VN_SYMLINK`, whose
    bytes are its target, and a walk that follows them (vfs_walk3: 40 at
    most, then `ELOOP`), on the RAM and on a disk (ext2's own links).
    `SYS_SYMLINK` 284, `SYS_LSTAT` 285, `SYS_REALPATH` 286, and
    `SYS_READLINK` for any link. docs/c4ix-files.md has the rest.
  - *File times* (2026-12-13, F2): a vnode's `wsec`, `asec` and `csec`,
    seconds since 1970 (`ST_WTIME`, `ST_ATIME`, `ST_CTIME`), beside
    `mtime`, which stays the order of changes b4ke and persist need;
    `SYS_UTIME` 287, and `SYS_CLOCK` 2 to set the date; `sntp` sets it
    from the network. docs/c4ix-files.md. `SYS_CLOCK` 3 (2026-12-14)
    gives the image's date, which stat reports for a file with no time
    of its own, such as the system's lazy files.
  - *Modes and owners* (2026-12-13, F3): a task's umask (`SYS_UMASK` 288),
    a mode for what `SYS_OPEN` and `SYS_MKDIR` make, `fchmod`, a vnode's
    `uid` and `gid` (a disk's inode's, all 32 bits) and `SYS_CHOWN` 289;
    stored and said by stat (`ST_UID`, `ST_GID`), checked by nothing until
    plan-users' U. docs/c4ix-files.md.
  - *Descriptors and the `*at` calls* (2026-12-13, F4): `SYS_FDPATH` 290,
    an fd's path, under libc's `openat`, `fstatat`, `unlinkat` and the rest,
    and `fstatvfs`; `O_CLOEXEC` on open, and `dup3`'s and `pipe2`'s flags.
  - */dev* (2026-12-13, F5): `/dev/zero`, `/dev/full`, `/dev/stdout`,
    `/dev/stderr` and `/dev/fd/N` (a task's fd opened again).
  - *FIFOs* (2026-12-13, F6): `VN_FIFO`, a name whose opens share a pipe;
    on a disk an ext2 FIFO; `SYS_MKNOD` 291, `mkfifo`.
  - *Locks* (2026-12-13, F7): fcntl's record locks and flock's, advisory,
    in one list (vfs.c), through `SYS_FCNTL`; EDEADLK for a two-way wait.
  - */proc/N* (2026-12-13, F8): a directory a process, made as /proc is
    looked in, with stat, status and cmdline in Linux's forms and exe, cwd
    and fd/ links; /proc/self. Busybox's ps, pidof, pgrep and pkill read it.
  - *`SYS_FTRUNCATE(fd, len)`*, and libc's `truncate` over it; and real
    `O_APPEND` and `O_EXCL` in `sys_open`, where libc used to read a file
    in and write it back to append.
  - *A spawn race, found on the way.* `task_spawn_priv` put the task on
    the run list (`task_create`) before giving it its image and its
    privilege. A kernel caller, init, can be preempted there, and then the
    child ran as a kernel task, unprotected, its printf the host's own:
    x5-c4m.txt's hello said "after 0 syscalls", once the kernel's code
    had shifted the preemption points onto that window. The setup now
    runs under `sched_lock`.

- **The kernel log** (branch ix-mmu, 2026-10-29). Every line the kernel
  says goes into a 64 KB ring, stamped with the machine's time the way
  Linux stamps its log (`[    0.012345]`). `dmesg` prints it, and
  `/proc/kmsg` is the ring as a file. The boot fills it with what it finds
  (`boot.c`, `boot_report`): the host's capabilities, the clock it
  calibrates, the kernel image's segments (libjs's loader gives them, in
  devices.js IMG_*), the drives and devices, the syscall table, each SL4B
  cache, the scheduler, the CPUs, each task the boot spawns and its exit,
  and how long the boot took. On libjs they show on the console too while
  the boot runs, until the console is the shell's (`klog_boot`), unless
  the kernel was booted with `-q`; after, the new lines go only to the
  log, unless it was booted with `-v`. `dmesg -w` prints the log and
  then each new line as it comes, until Ctrl-C, as Linux's `--follow`
  does (2026-11-16). After the boot a task's death is said there when it
  was not a plain `exit(0)`: "task 15 (quake) killed by signal 11
  (SIGSEGV, a fault)", or the code it exited with. `/var/log/kernel`
  grows as the console writes to it, and a grow can fail under memory
  pressure. The bytes it had no room for used to go without a word. Now
  they are counted, and the next line that fits says how many went (they
  are all in dmesg's ring, which never needs memory).

- **An MMU** (branch ix-mmu, 2026-10-29): docs/c4ix-mmu.md. When the host
  fits one (`cli.js --mmu`, the page's `?mmu=1` or its Configuration
  dialog, and the tests: `createMachine` fits one unless `mmu: false`; off
  in the page 2026-10-30 to 2026-12-03, on again since unless `?mmu=0`,
  docs/c4ix-mmu.md 12), user tasks
  run translated, each in an address space of its own, at user addresses
  from 0x10000000 that are not physical ones. A store into the kernel or
  into another task, or a null pointer's read, is a page fault that kills
  only the task that made it, and says so in the log; so is a device
  given an address that is not the task's (an IOMMU's check). Stacks have
  guard pages, text is read-only, data cannot be run, and c4bb's device
  registers are for a task that asks (`SYS_IOPERM`, 244). When memory runs
  out, idle tasks' pages go to the host's swap (up to 256 MB beyond the
  arena), and come back a few at a time when they are touched; a task
  another CPU is running forgets them first, by IPI. A program may borrow
  a task's memory it started read-only (`SYS_MAPFROM`, 245), as the
  desktop does to draw a window's canvas. The kernel runs untranslated,
  reaching user memory through its map of it, and every other system is
  untouched.
  `libjs/tests/test-c4ix-mmu.mjs`, `test-c4ix-swap.mjs`.

- **The root archive, read where it is kept** (branch lazy-root,
  2026-10-30, asked for: "If the unpacked files are persisted, surely we
  can remove them from ram as they are saved to browser storage?"). Persist
  already kept the unpacked root archive on drive 1, as
  `1:c4ix-base.tar`, and every boot then untarred that copy into RAM:
  1,178 files, 16.5 MB, there for good: `/usr/src` 5.3 MB, `/build` 7 MB,
  `/usr/docs` 1.5 MB, `/usr/libjs` 1 MB. Swap could not help: it puts
  out idle tasks' pages, never RAM files.
  - *A span of a host file.* The host opens `NAME@OFF+LEN` as LEN bytes of
    NAME from OFF (`Devices.diskOpen`, docs/c4bb-storage.md), where no
    file has that whole name: a read at an offset, with no new register.
    libjs announces it (`C4I_C4MJS`, `vfs_spans`); native c4m has none.
  - *The tree, lazy.* `persist boot` no longer untars the kept tar. It
    reads its headers, a span each, and makes every file a lazy file
    (`SYS_LAZYFILE`) on its span of the tar, `1:c4ix-base.tar@OFF+LEN`,
    and every directory. Nothing else is read. A lazy file now takes the
    next modification stamp, as writing it would, so the tree is stamped
    in the tar's order as untarring it was, and b4ke finds `/build` as
    up to date as before. The first boot inflates the archive straight
    onto the drive, a 256 KB window at a time (libarc's new
    `arc_gunzip_to`, whose sink is a function: c4lc calls any variable),
    and then does the same, so no boot holds the tree in RAM, and the
    first holds the 4 MB archive and the window, not 4 + 16.5 + 16.5 MB.
    With no drive (`cli.js` without `-w`, a browser that refuses storage),
    or a drive that will not take the tar, the archive is unpacked into
    RAM as before.
  - *Reading.* `vfs_read` of a lazy file on a host with spans takes what
    it asks for from the host, at its offset; a file of 64 KB or less
    (`VFS_KEEP`) is read in whole and kept while memory is not short. The
    loader reads a lazy program from the host straight into the image's
    buffer (`vfs_pread`), so a program run is not kept as well. A write,
    a truncate or C4KE's `OP_VFS_GET` (which hands out the bytes in place)
    reads a file in. `stat` says whether a lazy span is a program by its
    first three bytes, read once (`vn->sig`), not by its name.
  - *The cache.* A file read in whose bytes are still the host's
    (`vn->backed`: lazy, or read in and not changed since) is on a list,
    most recently used first. `vfs_trim` drops files from its tail, their
    bytes freed and the files lazy again, while 7/8 of the heap is in use
    (where the host says how much is, `C4IX_HEAP_USED`); every kernel
    allocation that could find no memory (`vfs_malloc`: a RAM file's
    growth, an image, a stack, a non-MMU task's memory) and the MMU's
    region and frame allocators (`mmu_raw`, `mmu_fget`, before swap) drop
    files until it can. Never one open for writing (`writers` now counts
    those for every vnode, not just pipes), nor one held: `OP_VFS_GET`
    holds a file while it copies it for a task under the MMU, and without
    the MMU, where the task keeps the kernel's pointer, keeps it for good.
    A file that changes leaves the list (`vfs_touch`), and is RAM's until
    `persist save` keeps it (and then the drive's again, below). `/proc/cache` says how many files are lazy
    and their bytes, how many are cached and theirs, and how many times one
    was dropped.
  - *Out of memory, said.* A first boot whose unpack failed (`tar: cannot
    write /build/...`) went on to the desktop on half a tree. A later one,
    at 32 MB without the MMU, read the 16.5 MB kept tar with
    `arc_readfile`, which did not check its allocation: the tar went to
    address 0 (libjs: "store of 0x00000075 to ROM 0x00000000", the `u` of
    its first name, `usr/`), and the boot never finished. `arc_readfile`
    checks now, and `persist boot` tells memory from other failures: it
    says the archive does not fit in this machine's N MB of heap and exits
    3; vfsload, waiting for it at the desktop's boot, says so and exits 3;
    and init prints "c4ix: out of memory: the system does not fit in this
    machine's memory" and stops, instead of starting a desktop on half a
    tree. The loader says when a program will not fit (`c4ix: loader: out
    of memory loading PATH`), and checks the allocations it did not: the
    constructor lists, the library table, a shared library's record. And
    under the MMU, a task whose entry page could not be had
    (`mmu_user_entry`, which spawn and execve did not check) would start
    at its image's kernel address; it now ends at once, with `c4ix: out of
    memory starting NAME`.
  - *Measured* (libjs, the 32-bit image, the desktop's boot as the page
    makes it, headless; heap from `machine.heap`):

    | | before | after |
    |---|---|---|
    | heap in use, the desktop up (MMU off / on) | 29,073 / 30,517 KB | 4,698 / 6,141 KB |
    | heap at its most, first boot (off / on) | 43,664 / 44,933 KB | 9,625 / 10,895 KB |
    | heap at its most, from the kept copy (off / on) | 42,006 / 43,277 KB | 5,416 / 6,628 KB |
    | console boot (`wait 4`, MMU off): in use, at its most | 22,880, 40,144 KB | 913, 2,179 KB |
    | ... its cycles, from the kept copy | 75.2M | 72.2M |
    | System Monitor's System, 64 MB, MMU on (Chrome 151) | 26.0 MB | 2,257 K |
    | ... MMU off | | 878 K |
    | smallest machine to the desktop, from the kept copy (off / on) | 38 / 44 MB | 7 / 9 MB |
    | ... first boot (off / on) | | 12 / 14 MB |

    The smallest machines were found headless, a megabyte at a time, and
    the kept-copy ones checked in the page. Below them a first boot stops
    with the message above; from the kept copy the tree is read, and it is
    the desktop that does not fit (`c4ix: loader: out of memory loading
    ...`, then the shell's "cannot run desktop"). At 45 MB with the MMU on,
    which ran Wolf3D but neither Doom nor ROTT, both start now, in the page
    and headless (and so does Wolf3D, headless); Doom does at 20 MB too,
    and ROTT from 28 MB, below which its own 8.7 MB zone is what it cannot
    have ("Z_AllocateZone: Couldn't malloc"). Before, at 45 MB, the page's
    unpack failed part way and System held 25.4 MB of half a tree.
    `test-c4ix-rebuild` runs without a drive, as before; run with one
    (`-w`), so that the whole build reads the tree from the drive, it
    passes too, in 719 s against 739 s.
  - *Not done* (then). With the MMU and 6 MB (a 4 MB heap, 3 MB under the
    smallest that boots), the first shell still faults at its first
    instruction, a jump into the kernel's heap ("page fault: jump to
    0x001e1a80"), while swap is busy. It is not the entry page, which the
    check above would have reported. Left for the MMU's own work on
    memory that runs out. (Not seen since 2026-11-13: a first boot to
    the shell at 6 MB with the MMU now reads the tree whole. Most likely
    the same refused read as below, though the old message was not made
    again to show it.)
  - *Checked again* (2026-11-13; asked: is the tree still read from drive
    1, and does the desktop still start in 8 MB?). The page's path had not
    changed: 1,226 files from the copy kept on drive 1, System 2,744 K at
    64 MB with the MMU. Two harnesses read the tree from RAM where the page
    does not. `test-c4ix-innerbench` gave drive 1 no sink, which
    `devices.js` makes read-only, so persist fell back to unpacking into
    RAM: 23.9 MB in 1,227 files, 4.4 MB free of 32. `test-desktop` gave no
    drive 1 at all. Both now have a drive 1 that keeps what is written,
    and check that persist read the tree from it. `test-lazy-root` keeps
    the fall-back, on a drive with no sink, and checks it, and fails if a
    boot from the kept copy holds 1 MB of RAM files or the desktop no
    longer starts in the machines below.
    The first boot without the MMU had grown from 12 MB to 21.
    `arc_readfile` reads the root archive, which is not in the VFS and
    so has no size to stat, by growing its buffer as it goes, doubling
    from 64 KB with the old one held while it copies: 4 + 8 MB for the
    4.3 MB archive. A file it could stat took twice its size too, as the
    buffer was grown when full, before the read that finds the end. It now
    counts a host file by reading it through once, and reads one byte into
    the room for the 0 before it grows a full buffer. The smallest
    machines, headless, MMU off / on (the page, Chrome 151, the same: 10
    MB with the MMU on a first boot, 8 and 7 from the kept copy, where 7
    without the MMU could not load the desktop before):

    | | 78889dc | before | after |
    |---|---|---|---|
    | to the desktop, first boot | 12 / 14 MB | 21 / 10 MB | 10 / 10 MB |
    | ... from the kept copy | 7 / 9 MB | 8 / 8 MB | 7 / 8 MB |
    | to the shell, first boot | | 20 / 9 MB | 9 / 9 MB |
    | ... from the kept copy | | 5 / 6 MB | 5 / 6 MB |
    | ... no drive 1, the tree in RAM | | 44 / 30 MB | 44 / 29 MB |

    *Found* (2026-11-13, later). A first boot to the desktop in 8 or 9
    MB with the MMU read the archive wrong: persist said "not a tar
    archive" ("bad literal/length code" on c4ix_and_toppings), and as
    that was not memory the boot went on, and the desktop started with
    no tree. Neither the inflater nor swap's pages were at fault, but a
    read. `arc_readfile` reads the 4.3 MB archive into its buffer in one
    `read`. The syscall's check (`uaccess`) brings every page of the
    buffer in first, and in a small machine the first of them are out
    again by the time the read is made. The kernel's host read gives the
    drive the user address, through the window. libjs's `dmaWrite`
    stopped at the first page that was out, and `diskRead` still said it
    had read all 4,328,592 bytes. The buffer stayed zeros. With no gzip
    magic, persist took it for a plain tar.
    The kernel's own loads and stores through the window have reached
    the host's copy of a page that is out since swap began (c4m.js
    `kld8`, `kst8`). Now a device's copy reaches it too (arena.js
    `dmaSwapped`, for `dmaRead` and `dmaWrite`). A drive's read and
    write also count only the bytes they moved. The smallest machines
    with the MMU on a first boot, headless: the desktop 8 MB (was 10),
    the shell 6 MB (was 9). In 7 MB the archive inflates whole too, but
    the boot pages so hard that the desktop is not up within the test's
    8,000 M cycles, and from the kept copy the desktop needs 8 anyway.
    In 5 MB persist cannot start, and says so.

    A root archive that cannot be read for a reason other than memory
    now stops the desktop's boot, as running out of memory does. A
    desktop on no tree looks like one, then every program on it fails,
    and the reason is on a console hidden behind it. persist exits 4
    (`DAMAGED`), vfsload passes it on, and init says "c4ix: the root
    archive could not be read, so the system's files are not there" and
    stops. A console boot goes on as before (vfsload does not wait for
    persist there), with persist's message on the console. The drive
    keeps no copy: the id is written last, so the next boot tries again.

    *Without the MMU, in 8 MB* (2026-11-13, asked for: the first boot
    in 8 MB without the MMU too, where it needed 10). The 2 MB were the
    archive: persist read all 4.3 MB of it into one buffer
    (`arc_readfile`), then inflated it onto the drive, and the buffer
    was held until the tar was whole. With the MMU, swap put most of it
    out; without, the heap had to hold it, persist's 256 KB window, and
    the desktop starting beside them, and in 8 and 9 MB persist said
    "out of memory reading it". `arc_gunzip_file` inflates it as it
    reads it, 128 KB at a time (`in_more` moves what is left, and the 4
    bytes before it that the bit buffer may hand back, down the buffer
    and reads on; `codes` re-reads the input's length after each slow
    path). The trailer is read after the last block, so the archive's
    size is never needed. persist keeps `arc_readfile` only where the
    archive is not gzip or the drive will not take the tar. Smallest
    machines without the MMU, headless: the desktop on a first boot 7 MB
    (was 10), the shell 5 MB (was 9); from the kept copy 7 MB, as
    before. In 6 MB the tree unpacked and the desktop could not load
    ("c4ix: loader: out of memory loading /bin/desktop (1175 KB)"),
    until the loader read a program's code where it goes (2026-11-15):
    6 MB now, both ways. With the MMU, as before: 8 MB.

  `libjs/tests/test-lazy-root.mjs`; in the page, `web-lazy-root.mjs`.

- **Saved changes, read where they are kept** (2026-11-02, asked for:
  Wolfenstein's shareware, unpacked at first run on a 12 MB machine,
  "seemed to permanently use some extra memory"). A file a program wrote
  stayed in RAM for good: `persist save` copied it to drive 1 and kept
  it, and every boot read the whole snapshot into one buffer and untarred
  it into RAM again, so the 1.8 MB of game data were back after every
  reboot, and the registered game no longer fit.
  - *After a save.* Once the tar is whole, each file saved is made the
    host's again, at its span of the tar (`SYS_RELAZY`, `vfs_relazy`): a
    file over 64 KB has its bytes freed then, a smaller one goes on the
    cache's list, to be dropped when memory is short. Its stamp stays,
    since it did not change (`persist -d` would see a change at every
    save otherwise); a file stamped since the survey is newer than what
    was saved and is left as it is.
  - *At boot,* the saved files are made lazy spans of the snapshot, as
    the kept system's are (`lazy_tar`), and nothing is untarred into RAM.
    The whiteouts are read and deleted.
  - *Two snapshots.* Files read from the last snapshot are read from it
    until this save has made them the new one's, and the host replaces a
    tar the moment it is closed. So saves alternate between
    `1:c4ix-persist.tar` and `1:c4ix-persist-b.tar`, and
    `1:c4ix-persist.cur` ("a" or "b") names the one finished last, written
    after it. A drive from before has only the first, which is the
    current one; `forget` writes its empty archive the same way.
  - *Measured* (`test-lazy-root.mjs`, 64 MB): a 1,251 KB file written and
    saved gives back 2,048 KB of heap, the file and its buffer's slack;
    the next boot's heap is that of a boot with nothing saved, where it
    was the snapshot's size more. A file written since the last save is
    still RAM's, so a long build is RAM's until the desktop's
    once-a-minute save.

- **free, and memory that did not come back** (2026-11-02, asked for: a
  `b4ke -j 3` of the tree in the browser, 32 MB, four CPUs, the MMU on,
  stopped at `src/c4ix/libc` with "c4sp: cannot allocate 400000-cell
  arena", and would not finish even one job at a time with 11 MB free;
  "System" held 16 MB; and persist said "writeing 1:c4ix-persist-b.tar
  failed").
  - *free* (`src/c4ix/user/free.c`) reads `/proc/meminfo` (vfs.c): the
    heap, what is used and free and its biggest free block; RAM files
    not saved, the cache, and under the MMU every block of frames, the
    frames in use in them and the blocks less than an eighth in use; and
    swap. It says when the free memory is in pieces (the biggest block
    under half of it) and how much is kept by a few pages.
  - *Why the build stopped.* Each compile is c4sc with `-c 400000`, a
    6.4 MB arena that c4sp clears (and so touches) at start: three at
    once are 19 MB of a 31 MB heap, which put out 277,969 pages. When
    room to page in fell under a MB, the arena had to be one run of the
    heap, and was not there. The build files start the arena at c4sp's
    default, 65,536 cells, and it grows to four times what is live
    (`gc_collect`) -- the big files need as much as before, the small
    ones far less; and an arena that cannot start at `-c` starts at half,
    down to 16,384 cells (`gc_init`), where it could only stop.
  - *Why System kept it:* frames lent from programs' blocks, and a pool
    flag never set (`docs/c4ix-mmu.md`, "Which block a frame comes from").
  - *c4sc's page fault* (the "page fault: write to ... not mapped" that
    killed a compile, and once a write to the kernel's heap). The light
    path (`sched_light`: a program's malloc or free served without the
    kernel lock) reaches the slab caches when it needs a region's record
    (`sl4b_alloc`, for a new block or slab) and the files' cache
    (`vfs_trim`, on every malloc while memory is short), and those lock
    with `sched_lock` -- which in the trap handler took nothing, the
    handler holding the kernel lock already but for there. A record freed
    by a task's exit on one CPU went to a compile's malloc on another and
    to the next asker as well: two regions in one record, and a list of
    them with a cycle in it, where `mmu_release` went round for ever with
    `mmu_ulock` held. On the light path `sched_lock` takes the kernel
    lock now (`cpu_self->light`), so a malloc that stays in the task's
    own blocks still runs without it and one that goes further waits for
    it, as any trap does.
  - *Why the build then hung* (output stopped after `splash.c`, b4ke
    ready with three children to reap, three CPUs parked). A CPU is
    marked on the task it switched out (`oncpu`) until its idle loop
    passes `smp_settle`; no other CPU resumes the task meanwhile, and no
    IPI is sent for it (`smp_kick`). The loop could be switched out
    between settling and parking -- an IPI held while it had the lock
    lands as it lets go -- and came back there, after the task it ran
    had blocked, and parked with the mark still on. A switch back to an
    idle task now sets its CPU's park word (`smp_park`), which the loop
    clears under the lock before it settles: a park after such a switch
    falls through to settle again.
  - *persist's failed write.* A READ from a drive on any CPU overwrote
    the drive's `DISK_FD` and `DISK_WADDR` (libjs's device registers are
    CPU 0's for every CPU), between persist's own writes of them: c4m.js
    READ puts them back. And two saves at once -- `persist -d`'s and a
    `sync` typed -- wrote into the same snapshot: a save holds
    `/tmp/persist.lock` (a `mkdir`, its holder's pid inside); `sync`
    waits for it, and `-d` skips its turn.
  - *Measured* (`libjs/tests/test-c4ix-free.mjs`; and the build, 32 MB,
    four CPUs, the MMU on, `-j 3`): the whole tree, 127 steps (`b4ke: all
    built, in /build`), 3,195 s of machine time (18 minutes in node), 1.48
    million pages put out; where it had stopped at `src/c4ix/libc`. After
    it, `free` has 11.4 MB in use -- 4.2 MB of it the build's RAM files,
    not saved yet, 1.5 MB the cache, 2.5 MB programs' blocks (1.6 MB of
    pages in them), 3.2 MB other -- and a biggest free block of 13.4 MB of
    the 19.9 MB free. `x5-c4m.txt` is re-pinned for the vnode
    `/proc/meminfo` adds.

### The tree (2026-10-29)

`/` holds directories only. The programs are in `/bin`, and the shell
finds a bare name in the directories its `PATH` names (`sh.c`):
`/bin:/usr/bin:/usr/games/bin`, until a line `PATH=DIR:DIR...` changes
it. Until now each program had a second name at the root too, an ilink,
from before the shell looked anywhere but where it was; and the kernel's
log was `/log/kernel`. `pin` and `nice` look where the shell does.

| where | what |
|---|---|
| `/bin` | the programs, `c4ix-NAME.c4r` as `NAME`; the toolchain; `sync` |
| `/lib` | the shared libraries a program links with `-l` |
| `/usr` | the repository: `/usr/include` and `/usr/lib` from the minimal root archive; `/usr/src`, `/usr/docs`, `/usr/libjs` lazy files on the libjs disk, or the `src` package (below, "The minimal root archive") |
| `/usr/games/NAME` | each game, its data, and its settings and saved games (Doom, ROTT and Wolf3D change to it; Tyrian names it, `tyr-c4ix.c`) |
| `/usr/games/bin` | each game's programs by name, symbolic links into those directories (the one program, not a copy; a package's are hard links), so `doom` runs from anywhere; and other names for some of them (`tdoom`, Doom in a terminal) |
| `/build` | what `b4ke -C /usr` makes, already made: the `build` package, or `--dev` |
| `/etc` | the desktop's settings, `desktop.cfg`, `ide.cfg` and `notepad.cfg`; `desktop.apps`, the games' lines for Go > Games |
| `/var/log/kernel` | the console, logged (`console.c`) |
| `/var/persist` | persist's list of the tree as it booted |
| `/tmp`, `/proc` | scratch files; `/proc/uptime`, `/proc/kmsg`, `/proc/cache` (files on the host and in RAM), `/proc/meminfo`; `/proc/stat`, `/proc/loadavg`, `/proc/diskstats` and `/proc/version`, c4exporter's (docs/c4ix-metrics.md); `/proc/disks` and `/proc/diskinfo`, the disks and what each is (docs/c4ix-install.md) |

`/home` is for the person's own files: the page's uploads are listed
there, in `/home` or in a game's folder (`/home/doom`, `/home/duke3d`,
`/home/quake`, `/home/rott`, `/home/wolf3d`), where that game looks
first (`libjs/uploads.js`, 2026-11-11; docs/c4ix-desktop.md part
sixteen).

### The minimal root archive (2026-12-18)

Asked for (the user, 2026-12-18): "a minimal viable root archive -- just the
essentials, along with the package manager for installing whatever else the
user wants". Plan: helios ~/gate/plans/plan-minroot.md.

The root archive was the repository and `/build`: 33 MB unpacked (8.4 MB
gzipped), when the programs, /etc, the desktop and pkg itself were manifest
entries already, lazy files read from the disk when first used. On a
machine with no drive 1 -- `cli.js` without `-w`, c4pc from its CD, a
hypervisor guest -- persist unpacks it into RAM, holding the gzip and the
files at once, and a 64 MB machine with no MMU had stopped fitting it: the
game tests printed "c4ix-root.tgz does not fit in this machine's 61 MB of
heap" in what they compared.

- **`c4ix-root.tgz` is what `cc` needs**: `/usr/include`, `/usr/lib`'s
  `libc4ix.c4l` and `libarc.c4l`, `/usr/README.md`, `/usr/LICENSE` and
  `/usr/src/c4ix/examples` -- 0.50 MB unpacked, 157 KB gzipped, at 32 bits
  and 64. A 64 MB machine with no MMU and no drive has 2.3 MB of its heap in
  use after the boot, where it ran out before; 32 MB boots too.
- **`c4ix-dev.tar` is the rest of the tree** for `init --dev`, what the
  disk does not already have as lazy files: `/build` at 32 bits, where
  `/usr`'s sources, docs and libjs are the disk's lazy `usr/`, and all of
  `/usr` on c4pc's 64-bit disk, which has no `usr/`. The manifest's
  `DEV_ARCHIVES` is `c4ix-root.tgz c4ix-dev.tar`; `init --dev` (vfsload
  `-d`) hands persist those instead of `ARCHIVES`. The root archive is
  unpacked, and kept on a drive 1, as at every boot. `c4ix-dev.tar` is a
  plain tar, and is not unpacked: each of its files is made a lazy file
  on its span of the tar, where it is on the disk (`c4ix-dev.tar@OFF+LEN`),
  as the kept copy's are on drive 1. Each takes the next modification
  stamp, in the tar's order, after the disk's lazy files (stamped 0), so
  b4ke finds `/build` as up to date as it would unpacked. Until
  2026-12-24 (plan-devarch) `--dev` inflated the whole tree, `c4ix-dev.tgz`:
  35 MB of RAM, and 3e9 cycles of every such boot, growing with the tree.
  The tests that rebuild C4IX inside itself boot with it (test-c4ix-rebuild,
  test-c4ix-smp, test-libjs's ixbuild, test-lazy-root). c4pc's `disk.tar`
  and `disk64.tar` leave it out: a PC holds them whole in memory.
- **`/usr`'s sources are lazy files on the libjs disk**: build-images.sh
  copies them to the disk's `usr/`, and the manifest's `usr/:
  hostdir(usr/)` lists them, as the games', the ports' and Busybox's are --
  nothing is read until it is opened, and the IDE's Code tab, `cat` and
  `cc` find them with no package. A host's lazy file is stamped 0, older
  than anything made since the boot, so a `/build` installed later is
  newer than its sources and b4ke finds it up to date. c4pc's disk.tar
  leaves them out (17 MB of the PC's memory); there they are `pkg install
  src`, from the CD.
- **The rest is packages** (docs/c4ix-packages.md): `build` (/build, 32
  bits), `libc-tests`, with `src` and `devel` as they were; `base` no
  longer holds /build (21 MB unpacked before, 4.4 MB after).
- **The libjs disk carries its own repository**, `/usr/share/pkgs`
  (`make disk-pkgs`, hostdir(pkgs/)): build, src, devel and libc-tests,
  so `pkg install build` needs no network on the page or under cli.js.
  `c4ix-provides.txt` on the boot disk names the packages a boot of it is
  made of, which pkg counts as installed when something depends on them:
  `pkg install build` installs build alone, not base and the kernel over
  the running system.

### Memory given back when tasks have gone (2026-11-05)

The kernel's arena is fixed, and when it is full a slab comes from the heap, wherever
the heap has room: at the peak of a crowd of programs, that is the middle of what will
be free memory once they have gone. It used to stay there until a reboot. Now when a
task has gone, a second or more later and with no kernel task wanting to run, a trap
tidies (`mmu_tidy`). Slabs with nothing in them go back to the heap (`sl4b_tidy`), and
a cache whose objects can be told apart from what names them (`c->moves`, so far
`urgn`, by `mmu_rmove`) has its live objects copied down first. With the MMU, page
tables move down too. Alloc and free stay a pop and a push.

Programs' memory comes from the heap's top and the kernel's from its bottom, with or
without the MMU (`umem_block`, `SWAP_HIGH`). With it, programs' pages also move
(`mmu_compact`, `mmu_raise`). Without it, programs cannot move, so a program that stays
cuts free memory until it exits, and a task, vnode or file alive in a slab keeps that
slab. `docs/c4ix-mmu.md` section 11 has the evidence, what each case can and cannot
do, and the numbers.

### Fast paths (2026-11-04)

A call in c4 costs its `JSR`, `ENT`, `ADJ` and `LEV`, a push per argument and
a load per parameter read, and every `&&` term a load, a compare and a branch.
What runs at every trap, at every switch and for every page is written to ask
as little as it can. The rules, for code added to those paths:

- **Compute a predicate where what it depends on changes, not where it is
  asked.** A task's `tflags` (`TF_*`, c4ix.h) answers what the hot paths ask of
  a task, in one AND and one compare (`TF_PAGEOK`, `TF_HOLDOK`, `sched_held`),
  and a field it depends on is written with its bit beside it: `TF_SET`,
  `TF_CLR`, `sched_setnice`. A region's half of `mmu_canout` is `r->canout`
  (`MMU_RCAN`, mmu.c), kept the same way.
- **But not at the cost of a hotter path.** `state` changes at every switch, and
  is not in the word: a bit kept there would tax the hottest path to spare the
  coldest. `TF_HOLDOK` compares it where it is asked, and `TF_NOPAGE` is only
  for the two states it takes rarely.
- **A cross-module one-liner is a macro in c4ix.h**, with the rare case in a
  `*_slow` function: `-minline` cannot cross modules, and the kernel is thirteen.
  `sched_lock`, `klock_take`, `sched_has_bkl`, `task_next`, `vfs_trim`,
  `mmu_trap_in`. They are expressions (`?:` and the comma, as `va_arg` is), and
  an argument may be evaluated more than once: pass a plain variable.
- **Ask when something has changed, or by the clock.** `smp_kick` looks for work
  for an idle CPU at a switch, when `sched_wake` says so, and each millisecond of
  the machine's clock, for what nothing says. A site that forgets to say costs that
  millisecond, never a wakeup: which is what makes it safe to skip the walk.
- **A cached answer names what ends it.** `UARGS_OK` keeps one stack page checked
  per CPU, the check being a fifth of a syscall: ended by a switch, or by
  `mmu_mapgen`, bumped after every unmap and read before the tables are. It vouches
  only for reading a syscall's three words. (A task cannot aim a syscall at a page
  it has unmapped: its own pushes would fault first.)
- **A walk that finds nothing should not be walked.** The scheduler's walks of the
  task table became queues (below). What is left of them reads the clock once.
- **What is invariant in a loop is asked once.** `mmu_clock` asks a region's
  questions once for all its pages, and looks up a table once per 1,024 of them.
- **Measure it.** Each of these was measured against the last, with
  `/bin/bench PROG N` (C4IX's, `src/c4ix/user/bench.c`).

Baseline f76fb05 to c4ix_and_toppings at the end of the pass, under libjs with
the MMU, in 32 MB. Cycles, but for what is marked:

| | 1 CPU | 4 CPUs |
|---|---:|---:|
| syscall (`getpid`) | 1,276 -> 819 | 2,768 -> 1,205 |
| yield | 1,838 -> 1,215 | 3,563 -> 1,869 |
| malloc + free | 2,823 -> 2,158 | 3,168 -> 2,502 |
| syscall, 50 tasks asleep | 1,456 -> 873 | 13,161 -> 1,613 |
| yield, 50 tasks asleep | 9,085 -> 4,870 | 21,517 -> 6,894 |
| malloc + free, 50 asleep | 3,248 -> 2,277 | 5,021 -> 2,854 |

| | before | after |
|---|---:|---:|
| `innerbench -Tln 50` | 303 s | 250 s |
| `innerbench -Tln 40` | 193 s | 174 s |
| `b4ke -B -j 3` inside C4IX | 3,558 s | 3,343 s |
| 48 MB walked 4 times, in 32 MB, one program | 12.0 s | 10.2 s |
| the kernel's image | 521,650 bytes | 596,105 bytes |
| userland reached, native c4m | 3.17 M cycles | 3.74 M cycles |

The times are the machine's, on 4 CPUs. The last two lines are the price: 14%
more kernel, most of it the lock macros' 220 sites, and a boot that loads it.

What the pass tried and left out, measured or not worth the keeping:

- **`-minline` on the kernel.** On top of the macros: a syscall 2,453 -> 2,445
  cycles, `-Tln 40` 179.07 -> 178.85 s, for 28 KB more image. And c4sc's
  `compile`, which rebuilds the kernel inside C4IX, has no `-minline` to match.
- **Counters of free frames** for `mmu_pageroom` and `mmu_compact`, whose walks
  run for a big malloc and when a task is done, beside work far bigger. Counters
  that can drift are not worth that.
- **A free-word hint per block of frames, and a cached best block in
  `mmu_ftake`.** After the clock's rewrite and `mmu_nofnew` a program bigger than
  memory went fast enough that neither has been measured. A hint for the first
  slab with room is no use either: the newest slab is the list's head, and the
  walk past full ones happens once per slab filled.
- **Caching a library's user address** (`loader_switch`): one `mmu_uva` per
  library per switch of a program that has one. Not measured.

- **A slice deadline per CPU.** `SCHED_STAYS` does what it was for, with no CPU
  having to tell another.
- **`cpu_self->udir`.** The check's cost was in the call, and `UARGS_OK` skips that;
  a stale directory would be a security hole, for a fraction of the gain.
- **Counts of the ready, to skip `sched_pick`'s walk whole.** A site that missed
  them would lose a wakeup, unlike `sched_wake`. The walk was 72 cycles a task, at
  a switch: 4,870 cycles to yield with 50 asleep, against 1,215 alone. The run
  queue removed it instead.

Where the kernel's time goes under three whole loads, function by function, is
under [its own heading](#where-the-kernels-time-goes-2026-11-13) below.

### The run queue (2026-11-05)

A task is on the queue its state says, and the scheduler looks at the queues rather
than the task table, so what a switch costs no longer depends on how many tasks are
waiting.

| Queue | Who | What takes them off |
|---|---|---|
| `Q_READY` | ready, oldest first; a task goes on the tail as it is preempted or woken | a CPU taking the first it may run (`sched_mine`) |
| `Q_SLEEP` | asleep on the clock, soonest first | one compare with the head says if anyone is due |
| `Q_POLL` | waiting for what the host writes with no event: a window's ring (`SYS_EVWAIT`), the console; and in `poll` (`SYS_POLL`) | looked at each ms (`sched_tick`); a `SYS_POLL` sleeper also by a pipe's or a socket's change (`sched_pollwake`) |
| `Q_PIPE` | blocked reading a pipe, on that pipe's own list (`vn->waiters`) | a write, or the last writer's close (`sched_pipewake`) |

- **Every change of state goes through `task_state`**, under the lock. The only other
  writes are the switch's own, between `q_off` and `rq_add`, where it is the one
  moving the task. A new site writes `task_state` or it breaks the watch.
- **The old walk is kept as a watch.** Every 16 ms `sched_tick` walks the table for a
  task whose state says it should be on a queue and is not, or left on a pipe that has
  data. It puts the task right, logs the first, and counts in `sched_rqlost`,
  `/proc/meminfo`'s `rqlost`. So a site that forgets costs a few ms, not a task that
  never runs. `test-c4ix-free`, `-loadctl`, `-movable`, `-tidy`, `test-desktop` and
  `test-rebuild` fail if the count is not 0.
- **A task held by load control stays on the ready queue**, skipped by `sched_mine`,
  rather than coming off it. A signal must release a held task (`sched_held` asks
  `TF_SIG`), and any of the places that post one would otherwise have to requeue it.
  Few tasks are ever held, so the skip costs little.
- **Blocked on the console stays polled.** The host delivers those bytes with no event
  the kernel sees. Only a pipe has a writer in the kernel to wake its reader.
- **The turn order changed.** It was "the next in the table after this one"; it is now
  the order they became ready, which is fairer to a task woken late. A parent that has
  waited comes back on whichever CPU is free, and each CPU has its own count of cycles,
  so `bench`'s spawn loop now pins itself for its two readings.

Before to after, the same kernel but for this, under libjs with the MMU in 32 MB, in
cycles. (`spawn + wait` is left out of the comparison: the pin changed what it measures.)

| | 1 CPU | 4 CPUs |
|---|---:|---:|
| syscall (`getpid`) | 829 -> 856 | 1,222 -> 1,212 |
| yield | 1,227 -> 944 | 1,891 -> 1,379 |
| malloc + free | 2,182 -> 2,236 | 2,599 -> 2,559 |
| syscall, 50 tasks asleep | 877 -> 849 | 1,646 -> 1,210 |
| yield, 50 tasks asleep | 4,897 -> 960 | 6,906 -> 1,400 |
| malloc + free, 50 asleep | 2,283 -> 2,179 | 2,950 -> 2,527 |

Native c4m, 1 CPU: yield 1,095 -> 808, syscall 697 -> 722, malloc + free 1,746 -> 1,793.
The kernel's image went from 623,323 to 633,338 bytes. With 50 asleep a task now costs
what it does alone, which was the point. The price is about 27 cycles on a syscall on
1 CPU, for the clock's compare at each trap and what the setter's calls add.

Whole loads move less. The 32 MB `b4ke -B -j 3` took 3,372,315 ms against 3,400,500.
`innerbench -Tln 40` under node took 175 s against 178, leaving 26,116 KB in one piece of
26,382.

`-Tln 50` is past what fits, and is about the same on both. A single run says little: its
time follows how many of the 50 get to start, and that turns on small shifts in timing,
since a start that finds no room is refused. Under node a run repeats exactly, so nine runs
each were shifted by typing a few `echo`s first, on the same disk:

| Benchmarks that ran | Before, s | Run queue, s |
|---:|---:|---:|
| 50 | 245, 251, 254, 263 | 258, 261 |
| 49 | 237, 249 | 244 |
| 48 | | 234, 238 |
| 47 | 222, 222, 224 | 227, 227 |
| 46 | | 216, 216 |

At the same count the queue is 0 to 2% slower on these few runs, which is within the
spread. Inner kernels refused: 11 before, 17 with the queue, also too few to call. Swap
traffic follows the count, not the kernel. Compare `-Tln 50` runs only at the same count.

`spawn + wait` on 1 CPU read 159,399 and 177,378 cycles on two runs, so it is
noisy at 5 reps; 158,475 before.

In the page, 4 CPUs at 400 MHz, 32 MB with the desktop: `-Tln 40` 103 s, `-Tln 50` 118 to
149 s, nothing killed, `rqlost` 0, and 22,692 to 23,230 KB in one piece of about 24,400
afterwards. With 50 in 32 MB some inner kernels are refused at start ("out of memory
starting /bin/c4m"), so 42 to 48 of the 50 report; the kernel before the queue did the
same. `mmu=0` in 64 MB: `-Tln 20` 47 to 49 s, `rqlost` 0.

### When the kernel task dies (2026-12-16)

The kernel task (task 1) sleeps in `sched_run` from boot until the idle
task ends, which it does when no program is left; then it unmounts the
disks and returns from `main`. Nothing else can shut the machine down.

On 2026-12-13 a test's machine printed `task 1 hit illegal opcode 0` after
its session had ended, and then used a whole processor for 3 hours,
SIGTERM (the power button) notwithstanding. `sched_retire` cleared
`idle_task` as the idle task was freed, so that `sched_pick` would not fall
back on it; but since each CPU has an idle task of its own `sched_pick`
falls back on `cpu_self->idle`, which nothing cleared. With the kernel task
a zombie and no other left, the trap switched to the freed record. So:

- `sched_retire` clears `cpu_self->idle` too: `sched_pick` then finds
  nothing, and `last task exited with nothing to switch to` can be said;
- the kernel task's end is a panic of its own (`task_zombify`): `panic: the
  kernel task has died`, and the machine halts with status -1. The disks are
  not written: memory that killed the kernel is not to be trusted to them;
- an illegal opcode in a kernel task says its pc, registers and the top of
  its stack;
- the kernel's tasks take no signals (`ck_kill`): `kill 1`, from any
  program, ended the kernel task.

`test-c4ix-kdeath` (in test-c4pc), at 32 and 64 bits: `wildk` writes over the
kernel task's saved pc, which it can without the MMU. The machine halts at
the last program's end, and on one SIGTERM; before, both spun.

**Why task 1 met opcode 0: `task_wait`.** It is a kernel task's wait, run
outside the trap handler, where the cycle interrupt can land between any two
instructions. Two faults came of that:

- *The accumulator.* As T ends, `task_zombify` put its exit code into the
  waiter's saved accumulator, which is right for a user task parked in
  SYS_WAIT. A kernel task interrupted in `task_wait`'s loop went on with its
  accumulator replaced. In `sched_yield`, between the 2 of
  `__c4_trap(2, 0)` and its push, that made a trap of type 0 (an illegal
  opcode), parameter 0: LEA's number, which no instruction raises. For the
  kernel task the interrupt has to land on that one instruction at boot, and
  it shows only when the idle task ends. At other instructions it was an
  address: native c4m's segfault, 10 in 5,500 runs of test-c4ix's session.
  A kernel task gets the code in `wait_result` alone now.
- *The wait that never ended.* It looked at T's state, then marked itself
  waiting. T ending between the two woke nobody: init waited for ever, and
  since `sched_halt` ends programs, not init, the power button could not
  shut the machine down (53 in the same 5,500 runs; a test held a build slot
  for two hours). The look and the mark are under `sched_lock` now.

Both were found by making a copy of the machine at each cycle in question
and an interrupt there: before, 1 of the 901 cycles after the kernel task's
wait began gave the opcode 0 and the spin, and 73 of 91 at init's pipeline
hung.

### Where the kernel's time goes (2026-11-13)

Three loads under libjs with the MMU, 4 CPUs, 32 MB, on c4ix_and_toppings 564cf1a,
profiled by function: the CPU's pc sampled in chunks of random length, and a helper
(`klock_spin` and `klock_let`, the `<...>` stubs, `mem*` and `str*`) charged to the
function that called it, found by walking `bp` (`[bp]` the caller's `bp`, `[bp+4]` the
return pc). So `bkl_take` is the time spent spinning for the kernel lock.

| Load | Machine time | Kernel | User | Idle |
|---|---:|---:|---:|---:|
| Quake in a desktop window, frames 6 to 120 | 66,700 ms | 2.13% | 22.94% | 74.92% |
| `innerbench -Tln 40` | 182,479 ms | 21.10% | 75.09% | 3.80% |
| `b4ke -B -j 3` inside C4IX | 3,278,075 ms | 5.02% | 51.02% | 43.96% |

The top 20 of each, as a share of the kernel's time:

| | Quake in a window | | `-Tln 40` | | `b4ke -B -j 3` | |
|---:|---|---:|---|---:|---|---:|
| 1 | `sched_events` | 53.2% | `bkl_take` | 27.7% | `sched_trap` | 25.1% |
| 2 | `sched_trap` | 22.0% | `sched_trap` | 18.9% | `mmu_ftake` | 13.1% |
| 3 | `sched_tick` | 5.3% | `vfs_span_at` | 12.2% | `umem_alloc` | 9.1% |
| 4 | `acct_cpu` | 2.5% | `vfs_read` | 8.1% | `bkl_take` | 6.6% |
| 5 | `sched_allows` | 1.7% | `vfs_span_read` | 4.3% | `mmu_clock` | 4.9% |
| 6 | `bkl_take` | 1.6% | `vfs_dec` | 4.0% | `mmu_fput` | 2.4% |
| 7 | `sched_run` | 1.6% | `vfs_pread` | 3.5% | `mmu_sop` | 2.3% |
| 8 | `smp_ap` | 1.6% | `uaccess` | 2.5% | `mod_read` | 2.1% |
| 9 | `mmu_ftake` | 1.6% | `sys_pmviolation` | 1.8% | `mmu_salloc` | 2.0% |
| 10 | `sched_mine_smp` | 1.5% | `acct_cpu` | 1.8% | `mmu_pageout` | 1.9% |
| 11 | `bkl_drop` | 1.2% | `sys_read` | 1.2% | `acct_cpu` | 1.9% |
| 12 | `smp_kick` | 0.8% | `umem_alloc` | 1.1% | `mmu_pagein` | 1.8% |
| 13 | `sched_unblocked` | 0.8% | `sched_run` | 1.1% | `mod_data_relocate` | 1.7% |
| 14 | `sched_pick` | 0.6% | `mmu_ftake` | 1.0% | `sched_run` | 1.6% |
| 15 | `smp_idlefor` | 0.5% | `smp_idlefor` | 1.0% | `mmu_shootdown` | 1.5% |
| 16 | `sched_waker` | 0.5% | `sched_tick` | 0.9% | `link_modules` | 1.5% |
| 17 | `uaccess` | 0.3% | `mmu_clock` | 0.8% | `sched_pick` | 1.5% |
| 18 | `sched_cpustat` | 0.3% | `sched_mine_smp` | 0.8% | `mmu_sput` | 1.5% |
| 19 | `mmu_pagein` | 0.2% | `mmu_switch` | 0.7% | `sched_tick` | 1.4% |
| 20 | `mmu_sput` | 0.2% | `sched_pick` | 0.6% | `mmu_uva` | 1.2% |

`sched_trap` is the trap itself: the switch, the accounting, the clock's checks. What
each load says:

- **Quake: the poll for pipes was half the kernel.** The desktop and each program in a
  window sleep in `SYS_EVWAIT` on `Q_POLL`, which `sched_tick` looks at every ms, and
  `sched_events` walked all 64 fds of each, every time, for a pipe with something to
  read. Fixed below.
- **`-Tln 40`: a third of the kernel is waiting for the lock, and a third is reading
  spans.** Each inner c4m loads `c4ke.c4r` a few bytes at a time (`load-c4r.c`): 555,641
  reads of a host span in the run, 555,560 of them of `c4ke.c4r` and 537,160 of 2 to 16
  bytes. Each is a trap, the span parsed again (`vfs_span_at`, `vfs_dec`) and the host's
  file opened, read and closed, all under the kernel lock, which is why the lock is
  also the top line. Not changed here (below).
- **`b4ke`: memory.** `mmu_ftake`'s walk of the frame lists and `umem_alloc` are a fifth
  of the kernel's time, and the kernel is 5% of the machine's.

#### The poll that waited for pipes

A pipe's write, and its last writer's close, already call `sched_pipewake` to wake the
readers blocked on it. That now also bumps `sched_pipegen`. A task's walk of its pipes
(`sched_pipesready`) notes the count it saw in `t->evgen`, and the poll each ms
(`sched_evpoll`) walks them again only once the count has moved. The window's ring is
still looked at each ms: the host writes it with no event the kernel sees. And a walk
goes only as far as the task has ever had an fd (`t->fdtop`, kept by `fd_install`,
`fd_dup2` and the clones), not all 64.

The bump and the walk are both under the scheduler's lock, the bump after the data is
in, so a write the walk missed has always moved the count. A wakeup lost anyway would leave the task asleep until its
timeout: the watch (above) now also looks every 16 ms for a task asleep in `SYS_EVWAIT`
with a pipe ready and its count current, wakes it, and counts it in `rqlost`.
`test-c4ix-pipewake` has a reader on CPU 2 wait for 200 lines written 3 ms apart from
another CPU, asleep in `uevwait` and then blocked in `read`, on threads and on simulated
CPUs: every line arrives, no wake finds nothing, no timeout is waited out, and `rqlost`
stays 0.

Before to after, the same disk, the windowed timedemo of Wolf3D in node (`ix.mjs`,
measured from its first frames to its last):

| | 564cf1a | after |
|---|---:|---:|
| Wolf3D in a window, 1,208 frames | 32,806 machine ms | 32,035 machine ms |
| ... the cycles it ran | 3,280.6 M | 3,203.5 M |
| ... the kernel's share | 4.1% | 1.8% |
| ... the poll's (`sched_events`; then `sched_evpoll` and `sched_pipesready`) | 2.42% | 0.08% |
| Quake in a window: the kernel's share | 2.13% | 1.05% |

`innerbench -Tln 40` took 175.2 s against 174.2, the same: nothing there waits in
`SYS_EVWAIT`.

#### A poller woken at once (2027-01-01)

A task asleep in `SYS_POLL` sits on `Q_POLL` (above), and only the scheduler's look each ms
(`sched_tick`, `sched_evpoll`) asked whether what it polls for had come. Only then was the CPU that
was to run it told, and only CPU 0's nap was ever ended for it (`sched_pollkick`). So each end of a
conversation in `poll` waited for the next ms for each message: 2 ms a round trip, on one CPU or
across two. PostgreSQL's backend and its client are both in `poll` between messages. In the db32
guest at 2 CPUs the code engine's quick list took 283 s against 144 at one, and a psql read of
10 MB of blobs 70 s against 11, with the two on different CPUs.

Now a pipe's write or close (`sched_pipewake`) and any change to a socket (`sched_netgen`) also
walk `Q_POLL` (`sched_pollwake`). Each `SYS_POLL` sleeper is asked what it asks (`sys_pollready`),
woken if it has come, and an idle CPU that may run it is told at once (`smp_kick`). `sched_pollkick`
ends CPU 0's nap whichever CPU made the change. A poller's count (`t->evgen`) is left as it was, so
one this walk finds not ready yet is looked at again next ms, as before. That is the case with
`tcp_finin`, which says a change before its state is all in place. `SYS_EVWAIT`'s sleepers still
wait for the look, since the host writes their rings and nothing in the kernel says so.

`test-c4ix-pollwake` runs a stream of 2 MB and 500 one-byte round trips over a pipe and over TCP on
127.0.0.1, with both ends in `upoll`, on CPU 0 and then from CPU 0 to CPU 1, on threads and on
simulated CPUs:

| 500 round trips | 32f8da93 | after |
|---|---:|---:|
| a pipe, on CPU 0 | 2.07-2.08 ms each | 0.12 ms |
| a pipe, CPU 0 to CPU 1 | 2.24-2.26 ms | 0.29-0.42 ms |
| TCP, on CPU 0 | 2.02 ms | 0.15-0.19 ms |
| TCP, CPU 0 to CPU 1 | 2.30-2.44 ms | 0.50-0.55 ms |

It asks that a round trip take under 1.5 ms, and that every byte arrive with no poll running out
its time. A stream is kept going by a full pipe, not by the wake, and took the same time before and
after. (TCP on 127.0.0.1 streams slowly in both, on one CPU or two: 2 MB in 12 to 13 s of machine
time. That is not the wake and is not changed here.)

#### What a task's exit cost the next one

A task that ends is freed at the next trap, on whichever task trapped (`task_reap`):
its memory given back and the rest moved up (`task_destroy`, `mmu_compact`), 140,000 to
240,000 cycles. Those were charged to the task that trapped. On one CPU with the run
queue, the trap after an exit is most often the plain program's, so in
`test-c4ix-smp`'s nice check a program never stopping showed in `ps` as using three or
four slices more for each one beside it that ended, and `nice -n -3` got 2.7 to 2.9
times its cycles where the check asks more than 3. The reap's cycles now go to the
kernel task: 3.7 times (43,565k cycles against 11,860k), the four slices to one that
nice -3 is.

#### Finished jobs that nobody waits for (2026-11-14)

A shell collects a background job only on `wait`. Until then the job is a zombie that
nobody waits for, and only CPU 0's idle task swept those up (`task_reap_orphans`). With
CPU 0 busy, a finished job kept its memory. In PARALLEL=0 `test-c4ix-movable`, three
programs running on four CPUs kept a finished one's 20 MB, nothing moved up into it, and
only 8 pages moved where the test asks for more than 50. Now every CPU sweeps them as it
parks (`smp_ap`). The test moves 550 pages on simulated CPUs and 690 on threads.

#### A sleeper pinned off CPU 0 (2026-11-14)

A task pinned to CPU 1 that asked to sleep 3 ms slept 100 ms. There were three causes,
and each had to be fixed:

- **CPU 0's idle loop naps until the soonest deadline it knows of.** A sooner one, set
  on another CPU while CPU 0 naps, went unseen until the nap ended. `sched_idle` now
  notes when its nap ends (`sched_napto`). `task_state`, putting a task to sleep on
  another CPU with a deadline before then, ends the nap with an IPI.
- **A look that wakes a task for another CPU now tells that CPU.** `sched_ready_here`
  kicks it (`smp_kick`). Before, the parked CPU heard nothing until this one trapped
  again, after its nap.
- **`smp_kick` walked the task list (`next`) where it meant the run queue (`qnext`).**

`disp_nudge` also puts the holder it nudges back on the clock's queue, which is kept in
order of deadline.

Threads (libjs `par.js`, `ap.js`) had three faults of their own:

- **CPU 0 took its nap at once whenever the others looked parked**, so the machine's
  clock moved a nap on each time round while a worker thread was still waking. A CPU
  now counts as running when an IPI waits for it, or when the word it parked on has
  already moved (`othersRunning`). The kernel lock once stayed free for a second while
  a worker waited on it.
- **The other CPUs read the time at the nap's end.** Shown that time, CPU 1 set its 3 ms
  sleep from there and slept out the whole nap. They now read the nap's start plus the
  real time since (`timeMs`).
- **A parked worker waited a second at a time.** It now waits in 10 ms slices,
  looking each time at the word, for an IPI, and for the machine's halt. That includes
  an IPI the poll has already taken (`ipiPending`).

`test-c4ix-pipewake` has its writer back on CPU 1. On threads it failed twice in full
suites run beside another gate, with `uevwait` at 1,828 and 3,523 machine ms against the
1,800 limit. After these changes, six threaded runs at load 3 to 4.7 took 797 to 992 ms,
and the gate's runs took 706 to 709 ms. Under `innerbench -Tln 40` the kernel changes
measure as nothing: 191,552 machine ms against 191,441.

#### Why buffering the loader's reads made `-Tln 40` slower (2026-11-14)

Each inner c4m of `-Tln 40` loads `c4ke.c4r` with 13,889 reads of 3 to 37 bytes (above).
A 4 KB buffer in `c4r_src_read` (7a40651) brought that down to 19 reads, and the
kernel's share of the load from 19.6% to 5.0%. But the load took three times as long:
577,895 machine ms against 191,441. The buffer copied a byte at a time; with `memcpy`
instead, the load still took longer than with no buffer (below). The buffer was
reverted (f1ec21b).

Nothing waits. innerbench runs `/bin/c4m load-c4r.c -- c4ke.c4r`, so the loader is
compiled from source and interpreted by c4m, and the buffer's copy ran as interpreted
code. Run alone, with output and host opens stamped in machine time, the loader worked
through the 58 KB of patches and symbols in 11.3 s with a read per word, and 20.4 s
through the buffer with `memcpy`. The CPU running c4m used 306 M cycles for the whole run
before and 495 M after: 13,600 more for each of the 13,889 calls.

What it costs code that c4m interprets inside C4IX to get 4 bytes: a loop doing it
20,000 times, each way, in cycles per 4 bytes after the empty loop:

| Way | Cycles |
|---|---:|
| `read()`: a trap, `vfs_read`, the host span opened, read and closed | 2,800 |
| `memcpy` from a buffer, and the position moved on | 3,700 |
| a loop over the 4 bytes | 31,000 |

A whole system call costs less than two interpreted statements. c4m finds each opcode by
walking a chain of about 75 `else if (i == OP)` tests, after its checks for signals and
cycle interrupts. That makes each interpreted instruction hundreds of cycles, the later
in the chain the dearer (c4m.c's main loop). It is a chain, not a `switch`, because plain
c4 compiles c4m.c as source (`$(C4) c4m.c load-c4r.c`, and innerbench's `-c`), and plain
c4 has no `switch`. For a load that interprets, the trap is the cheap part. The chain has
two levels now (next part).

#### c4m's dispatch, in two levels (2026-11-15)

Counted with a c4m32 that tallies what it runs, running C4IX's own c4m (`c4ix-c4m.c4r`,
c4m.c built by c4lc) on `load-c4r.c -- c4ke.c4r -m`, the c4lc-built c4m ran 164 of its
instructions for each one it interpreted. (The count leaves out c4m compiling
`load-c4r.c`, 14.4 M either way, and C4KE's `-m` takes out its timed loop.) About 120 of
the 164 were the chain: some 20 tests an instruction, each `LEA i; LI; PSH; IMM op; EQ;
BZ`. Once C4KE turns on its cycle interrupt, `cycle % interval` added a division and ten
instructions more to every one.

What that load interprets, of 1,229,537 instructions:

| Opcode | Share | Opcode | Share |
|---|---:|---|---:|
| PSH | 23.9% | MUL | 2.2% |
| LI | 17.8% | EQ | 1.7% |
| LEA | 16.8% | JMP | 1.6% |
| IMM | 11.3% | SUB | 1.4% |
| SI | 5.6% | LEV, ENT, JSR | 1.2% each |
| ADD | 4.9% | READ | 1.1% |
| BZ | 3.5% | LC | 1.0% |
| ADJ | 2.5% | the other 37 | 1.1% |

So the chain tests the range first: `i <= PSH` (c4's own fourteen), then `i <= MOD` (the
sixteen operators), each in the order above, then the fused, 16-bit and other
instructions, then the syscalls in enum order. It is still all `if`s, which every
compiler of c4m.c can build, plain c4 included. The cycle interrupt's test is now one
compare with `c4m_irq_at`, the next multiple of the interval. Only C4CF and TLEV make the
interval nonzero, and both rearm it. At that cycle `c4m_irq_due` makes the old test, so
interrupts land on the same cycles as before. c4mpg.c has both changes as well,
`check-fork.sh` passes, and the chain was moved arm by arm, with nothing in the arms
changed.

| | Before | After |
|---|---:|---:|
| c4lc-built c4m's instructions per interpreted one | 164 | 86 |
| `/bin/c4m load-c4r.c -- c4ke.c4r -v 0 bench.c4r` in C4IX, alone | 20,756 ms | 14,488 ms |
| ...its last read of `c4ke.c4r` | 12,132 ms | 7,643 ms |
| ...bench's score in that inner C4KE | 169 | 1,273 |
| `innerbench -Tln 40`, two runs each, all 40 finished | 191,493 / 191,175 ms | 135,507 / 136,239 ms |
| ...the kernel's share | 19.6% | 30.0% |
| plain c4 running c4m.c on `test_realloc` | 115.0 M cycles | 68.0 M cycles |

The times are machine ms under node (`kone4.mjs` and `kload-ab.mjs`, MMU, 4 CPUs,
32 MB). gcc's c4m gained too: under `test-c4ix-c4ke`, `bench` inside `innerbench`
runs about 1.25 M cycles in its 2.4 s where it ran 0.84 M, which took the count past a
million, so `C4KE_MASK` now masks the unit of `cycles` as it did that of `score`.

What is left is the same for every instruction, whatever the opcode. PSH, the commonest,
now costs 65: 3 for `while (run)`, 12 for the cycle and its compare, 3 for a pending
signal, 14 for `i = *pc++`, 6 for the OPCD test, 3 for `debug`, 6 for the range, 6 for
the opcode and 11 for the push. Most of that is c4lc's code for a pointer's
post-increment, 11 instructions, and LEA's `bp + *pc++` takes 27. c4opt's `-mfuse` would
shorten the image, but it uses c4mp's fused opcodes as well as c4m's three, so it was
not measured here.

#### A program's code read where it goes (2026-11-15)

`b4ke -B -j 3` in 32 MB ran out of memory at 564cf1a ("loader: out of memory loading
/bin/c4sc (2101 KB)", `BUILD.B4K:30`), where on 2026-11-05 it had finished;
`test-c4ix-rebuild` runs it in 64 and 128 MB, and passed. It was not one kernel's
regression but chance. On 2026-11-14 and 15, on the 65e1676 disk, 17 runs at quanta of
800, 1000, 1100 and 1250 (kprof's sampling moves the schedule as well) ran out of
memory 5 times:

| Kernel | Runs | Out of memory |
|---|---|---|
| 65e1676's | 4 | 1 |
| c4b8bee's | 5 | 3 |
| c4b8bee's without 4251ab2 (orphans) | 4 | 1 |
| c4b8bee's without bd36d8e (pinned sleeper) | 4 | 0 |
| c4b8bee's with the loader below | 6 | 0 |

Every failure was the same allocation: c4sc (2077 KB) for the desktop's sub-build, at
`BUILD.B4K:27` to `:44`. The loader read the whole `.c4r` into one kernel buffer and
then copied the code out of it into an allocation of its own (`umalloc`, which is one
run of frames too, `mmu_raw`). So each c4sc load held 2,126,549 bytes and then
1,282,044 more, each in one piece of the heap, while two other compilers came and
went.

`mod_read` now reads the header into 80 bytes on its stack, then the code straight
into its allocation, and only the rest (from the `D` marker: the data as the file has
it, the patches, the two lists and the symbols) into the buffer, which is all it is
kept for. For c4sc that is 844,460 bytes. The largest piece a load needs is the code
(1.3 MB, where it was 2 MB), and the most it holds at once, data included, is 2.2 MB,
where it was 3.5. A host file is still read twice, once to count it; then come three
reads, which for `ls` the host sees as `@0+45`, `@45+1864` and `@1909+2724`. A header whose
lengths do not fit the file is refused ("is cut short").

Six runs with it, at quanta of 800 to 1250 and the default, all finished (3,972,125 to
3,982,155 machine ms). The desktop now comes up without the MMU in 6 MB on a first
boot and from the kept copy (it was 7; the 6 MB boot had stopped with "out of memory
loading /bin/desktop"), and in 5 it still says it is out of memory
(`test-lazy-root.mjs`).

#### Left for later

What the profiles found that is not cheap, or not low in risk:

- **Tiny reads of a host span** (`-Tln 40`). `load-c4r.c` reading in bulk was tried, and
  cost more than it saved, because c4m interprets it (above). A read-ahead in the
  kernel, or the span's parse kept with the open file, would save kernel time without
  adding any interpreted code.
- **c4m's dispatch**: the chain has two levels, with the commonest opcodes first, since
  2026-11-15 (above). That took `-Tln 40` from 191 s to 136 s, and an interpreted
  instruction from 164 of c4m's own to 86. What is left is per instruction: the OPCD and
  `debug` tests (9), the fetch (14), and c4lc's code for `*pc++` (11). Moving OPCD into
  the chain needs a second dispatch for the opcode it names, which plain c4 cannot
  express short of copying the arms.
- **The kernel lock** (`bkl_take`, 28% of the kernel in `-Tln 40`, and 38% since c4m's
  dispatch got cheaper): shorter work under it, starting with the span reads.
- **`mmu_ftake`'s walk** and **`umem_alloc`** (`b4ke`, 13% and 9%): a cached best block
  per pool and a free-word hint, left out on 2026-11-04 as not then measured.
## 6.1 Running it

    make run-c4ix        an interactive shell on c4m
    make run-c4ix-c4     the same through plain c4 -> c4m
    make demo-c4ix       the guided tour: every milestone in order
    make test-c4ix       the pinned suite
    make test-c4ix-fmt   both printf implementations, against each other
    make test-c4ix-c4ke  C4KE's own binaries, unmodified, as C4IX tasks
    make bench-c4ix      boot cost and the OS microbenchmarks

    make test-c4ix-c4ke-nested   a whole C4KE inside a nested c4m (slow)

### The kernel's command line

    c4ix.c4r [OPTION] [PROGRAM [ARGUMENT]...]

      (no arguments)     boot to an interactive shell
      PROGRAM [ARG]...   boot, run PROGRAM with ARGs, shut down
      --demo IMAGE...    run the built-in demonstrations
      -h, --help         print the usage and shut down
      -q                 the boot's lines go to the kernel log only
                         (without it, libjs shows them on the console too)
      -v                 the kernel log on the console as well (dmesg reads it either way)
      --desktop          the web page's boot: the root archive unpacks first,
                         with a loading screen, then the shell runs
                         "desktop &" and "top", as if they were typed
      --dev              the whole tree, /build too (c4ix-dev.tar,
                         read where it is on the disk)
      -e CMD             the shell runs CMD first, as if it were typed
                         (up to four, after --desktop's own if both are given)

`init_usage()` in init.c is the authority; keep this section in step
with it. **No arguments boots to a shell**, because that is what
anyone running this wants -- the demonstrations used to be what you
got for asking for nothing, which had the common case behind the
uncommon one.

PROGRAM is an image path as the host filesystem sees it. The SHELL
expands a bare name to `c4ix-NAME.c4r` or `NAME.c4r`; init does not,
so name the image in full on the kernel's own command line.

`--demo` takes six images and gives each a fixed role: (1) a program
that calls printf directly, which is what proves redirection reaches
a program that has never heard of C4IX, (2) one that uses libc4ix
syscalls, (3) and (4) the writer and reader of a pipeline, (5) a
shell and (6) a script for it to run. Fewer than six still runs the
stages it has arguments for, so a short list puts one image into
several roles -- which is a real trap: name a shell there and it will
be spawned with its stdout redirected into a RAM file, prompt and
all, and the terminal goes quiet while it waits to be typed at. Init
announces that before it happens for exactly this reason.

`-q` once meant "skip the demonstrations". Since the kernel log
(2026-10-29) it keeps the boot's lines off the console.

In the shell, a bare name is looked for in the directories `PATH`
names (`/bin:/usr/bin:/usr/games/bin`), then as `c4ix-NAME.c4r` or
`NAME.c4r`. `/bin` has the userland (src/c4ix/user/README.md) and the
toolchain; `gui` and `desktop` need the libjs display. The
prompt carries the machine's name and the working directory
(`c4ix@NAME:/$`, below), `help` lists the builtins, and
`exit` or end-of-file leaves, which shuts the kernel down. Since
2026-12-13 the prompt ends `$ ` with what is typed on its line at a
terminal someone types at: a pty (an ssh login's), and the console where
the host says so with INFO's C4I_TTY (0x4000000) -- libjs's page,
`cli.js -i`, c4pc on a PC (its keyboard and COM1) and `c4pc-host -i`,
the Pi's too, where fd 0 and fd 1 are that console itself (not, on such
a host, an `ssh -T` login's pipes). Those hosts echo what is typed and
write the machine's output out as it comes. Elsewhere the prompt ends with a newline. On
native c4m the console is the host's stdio, which nothing in C4IX can
flush: `$ ` would sit in the host's buffer and the shell would look hung.
A scripted console (stdin piped to `cli.js` or `c4pc-host` without `-i`)
echoes nothing, so output would follow the prompt on its line. A
hypervisor's guest's console reaches the control machine a line at a
time (`vm1 NAME: ...`); on a PC c4pc starts that line, and its own
messages, under VM 0's idle prompt, not after it (once a key is typed
there, whole in the line being typed, as before). Ctrl-C
cancels the foreground job and does nothing at an idle prompt; the
console shows it as `^C`, as an ssh login does, and `dmesg` says which
task it was (`c4ix: interrupt: cancelling task 19 'cat'`; until
2026-12-17 the console said that too);
`jobs` lists background tasks and `kill [-SIG] %JOB|PID` ends one.

At an ssh login (fd 0 and 1 a pty's slave) the shell edits the line
itself, as readline would (since 2026-12-13; sh.c's `ed_*`): Left/Right
and Ctrl-B/F, Ctrl-Left/Right and Alt-B/F by words, Home/End and
Ctrl-A/E, Backspace, Delete and Ctrl-D in the line (Ctrl-D on an empty
line is the end of input), Ctrl-U, Ctrl-K and Ctrl-W, Ctrl-L to clear
the screen, and Up/Down (Ctrl-P/N) through the last 100 lines entered,
with the line being typed kept. Ctrl-C there drops the line, echoed as
`^C`, and a new prompt comes. A line wider than the terminal wraps and
is edited across its rows. The pty is raw only while a line is read;
its termios goes back before the line runs, so programs get the pty as
before, and a line typed while one runs is echoed by the pty and run
next. Tab completes the word before the cursor (since 2026-12-14): in a
command's place a builtin or a file in PATH's directories, elsewhere a
file in the word's directory. One match is put in whole, with a space
after a file and `/` after a directory; several, as much as they share,
and a second Tab lists them under the line. Since 2026-12-14 the console
of a C4I_TTY host is edited the same way: while a line is read the shell
asks for the host's raw keys with `ESC _ T e ESC \` (top's `ESC _ T r
ESC \`, but a Ctrl-C typed at the idle prompt, which the host makes the
machine's interrupt, comes back to the shell as a key: console.c's
`con_intr_key`), and gives them back with `ESC _ T c ESC \` before the
line runs. SYS_TTY's `TTY_CONRAW` says whether the host gave them; a
host that did not, or a kernel from before, has its own line read as
before, Backspace alone. The desktop's Terminal edits its lines itself
(`term.c`).

### The hostname (2026-12-07)

Each machine has a name, so it is easy to tell which one a terminal is on.
The shell's prompt shows it, `c4ix@NAME:/$`, and so does the title of a
desktop Terminal ("Terminal - task 7 - NAME") unless the name is plain
`c4ix`. `hostname` prints it; `hostname NAME` sets it at once, until the
machine stops. A name is 1 to 64 printed characters with no blank. A
hypervisor guest is renamed for good with `vm rename` on the control
machine (docs/c4pc-hypervisor.md, "Renaming a machine").

At boot the kernel takes the first of these:

1. the first word of `/etc/hostname` (lines starting `#` skipped);
2. the hypervisor's name for the machine: what `vm create NAME` gave a
   guest, and `control` for VM 0 (docs/c4pc-hypervisor.md);
3. `c4ix`, on a plain PC and in the browser.

So `echo NAME > /etc/hostname` keeps a name wherever `/etc` is kept: on
an installed disk, or where `persist` saves changes. A console boot
unpacks the root archive behind its shell, so there the first prompt can
still say the default; `persist` has the kernel read the file again once
it is unpacked, which never undoes a name set with `hostname`.

Under a hypervisor the kernel says its hostname back (SETHOST), at boot
and whenever it changes, and a name that was the hypervisor's own is asked
for again when the network card says something changed, which `vm rename`
does.

For programs: `SYS_HOSTNAME` (277; `ugethostname`, `usethostname` in
libc4ix), and libc's `gethostname`, `sethostname` and `uname`'s
`nodename`. Busybox's `hostname` applet is not built (it would use the
same two libc calls), and its hush has no interactive mode, so no `PS1`.

### The shell: a POSIX shell's language (2026-12-11, 2026-12-12)

`sh` (`src/c4ix/user/sh.c`; `help` lists its builtins) reads a command's
text, splits it into words, and runs it. Since 2026-12-11 it quotes as a
POSIX shell does, so `ssh host 'cmd "a b"'`, a pasted line and a script
pass words with spaces and special characters in them as they were
written. Since 2026-12-12 it has the rest of the POSIX shell's language:
`&&` and `||`, `if`, `while`, `until`, `for`, `case`, functions, `$(...)`,
`$((...))`, the forms of `${...}`, here-documents, `>>` and redirections of
any descriptor, `export`, `read`, `set`, `test`. Before 2026-12-11 it had no
quoting at all, and before 2026-12-12 none of the rest.

**Words:**

| written | what it is |
|---|---|
| `'...'` | everything as written, `\` and `$` included. A `'` cannot be inside: `'it'\''s'` |
| `"..."` | `$NAME`, `${...}`, `$(...)`, `` `...` `` and `$((...))` expand. `\` escapes only `$` `"` `\` `` ` `` and a newline; before anything else it is a `\`. One word, even empty: `""` is an empty argument |
| `\x` | outside quotes, `x` as it is (`a\ b` is one word). A `\` that ends a line joins the next line to it |
| `a"b c"d` | one word: quotes join with whatever touches them |
| `#` | at a word's start, a comment to the line's end (`x#y` is a word) |
| `$'...'` | C's escapes, as bash and ash have them: `\n \t \r \a \b \e \f \v \\ \' \" \NNN \xHH \cX`, the rest as written. Inside `"..."` it is a `$` and a quote |
| `*`, `?`, `[a-z]`, `[!a]`, `[[:alpha:]]` | in any of a path's components (`/usr/*/bin`, `*/*.c`), the names they match, sorted; when nothing matches, the word as written. The classes are POSIX's twelve, in ASCII |
| `~`, `~/x`, `~USER` | at a word's start (and a `NAME=` value's): `$HOME`; USER's home, from `/etc/passwd` |

**Expansions:**

| written | what it is |
|---|---|
| `$NAME`, `${NAME}` | anywhere in a word, as in `pre$NAME.post`: the variable, else nothing. A name is letters, digits and `_`, not starting with a digit |
| `$?` `$#` `$0`..`$9` `${10}` `$$` `$!` `$-` | the last command's status; how many arguments; the script's (or `-c`'s, or a function's) name and arguments; the shell's task id; the last background job's; the options set |
| `$@`, `$*` | the arguments: `"$@"` each one word, as given, none when there are none; `"$*"` one word, joined by `IFS`'s first character; unquoted, both are each argument split |
| `${NAME:-W}` `${NAME:=W}` `${NAME:?W}` `${NAME:+W}` | W if NAME is unset or empty, else NAME; the same, NAME set to it; W said and the command not run (a script ends); W if NAME is set and not empty. Without the `:`, only "unset" counts |
| `${#NAME}` | NAME's length |
| `${NAME#P}` `${NAME##P}` `${NAME%P}` `${NAME%%P}` | NAME less the shortest or longest start, or end, the pattern P matches |
| `${NAME/P/R}` `${NAME//P/R}` `${NAME/#P/R}` `${NAME/%P/R}` | NAME with the first (or every) longest match of P replaced by R (none: removed); `#` only at its start, `%` only at its end (bash's and ash's) |
| `${NAME:OFF}` `${NAME:OFF:LEN}` | from character OFF on (below 0: from the end, written `${x: -2}`), LEN of them (below 0: to that far from the end) |
| `$(...)`, `` `...` `` | what the commands print, less its newlines at the end |
| `$((...))` | C's integer arithmetic in 64 bits at both word sizes: `++ --` (before and after a name), `**`, `+ - * / % << >> < <= > >= == != & ^ \| && \|\| ! ~ ?:`, `=`, `+=` ... to a variable, and `,`; numbers decimal, `0x` hex, `0` octal, or `BASE#N` (`2#101`); a name is its variable's value, 0 when unset, and a value that is no number is evaluated in turn (`a=b; b=7`: `$((a+1))` is 8). An error ends a script (2) |

**Values:** an unquoted expansion splits at `IFS` (space, tab and newline
when `IFS` is unset; white space runs together, each other `IFS`
character ends a word, so `a::b` with `IFS=:` is `a`, an empty word, `b`),
and one that gives nothing gives no word at all; in `"..."` it is always
one word. An unquoted value's `*`, `?` and `[` are wildcards (since
2026-12-26, plan-shell D4; before, a value was never one): `G='*.c'; args
$G` gives the `.c` files, `args "$G"` gives `*.c`. It is a pattern in
`case` and `${NAME#P}`, unquoted, as POSIX has it. `$` with no name after it is a
`$`. A `${` with no `}` on its line, or with anything in it but the forms
above, is a "bad substitution": the command does not run, and `$?` is 1.

**Commands:**

| written | what it is |
|---|---|
| `a ; b`, newline, `a & b` | one after another; `&` runs the one before it in the background |
| `a && b`, `a \|\| b`, `! a` | b if a succeeded, or if it failed; a's status the other way round |
| `a \| b` | a pipeline; its status is the last command's |
| `{ a; b; }`, `( a; b )` | a group; in `( )` what it changes of variables, functions, the directory, `$1`... and options is put back after |
| `if a; then b; elif c; then d; else e; fi` | |
| `while a; do b; done`, `until a; do b; done` | `break [N]`, `continue [N]` |
| `for X in A B C; do ...; done` | the words expanded, wildcards and all; without `in`, `"$@"` |
| `case W in P1\|P2) ...;; (P3) ...;; *) ...;; esac` | the first item a pattern of matches: `*`, `?`, `[...]`; quoted, a pattern's characters are themselves |
| `NAME() { ...; }` | a function: called by NAME, its arguments `$1`..., `return [N]`, `local NAME[=V]` |
| `NAME=VALUE` | alone: sets the variable. Before a command: in that command's environment only (and for a builtin or function, while it runs) |

**Redirections**, after any command, compound ones included, with a
descriptor number before them or not: `< f`, `> f`, `>| f`, `>> f`
(appends), `<> f`, `N>&M` (N is a copy of M), `N>&-` (closed), `2>&1`, and
here-documents: `<<END` takes the lines that follow up to one that is
`END`, `$` and `` ` `` expanded in them; `<<'END'` (any quote in the word)
takes them as written; `<<-END` drops the tabs that begin them.

**Builtins:** `:` `true` `false` `echo [-neE]` `test` `[` `cd [DIR | -]` `pwd`
`exit [N]` `jobs` `wait [PID|%JOB...]` `kill [-SIG] %JOB|PID` `rm [-r] [-f]` `mv`
`break` `continue` `return` `shift [N]` `set [-aCefnuvx] [-o NAME] [--] [ARG...]`
`unset [-f]` `export [NAME[=V]...]` `read [-rs] [-p P] [-n N] [-t S] [-u FD] [-d D] [NAME...]`
`local` `.` `eval` `umask [-S] [MODE]` `help`, and since 2026-12-26 `trap`
`printf` `command` `type` `hash` `getopts` `readonly` `alias` `unalias`
`ulimit` `times` (below). `test` has POSIX's `-e -f -d -s -r -w -x -n -z`,
`= != < >`, `-eq -ne -lt -le -gt -ge`, `-nt -ot`, `!`, `( )`, `-a -o`.
`echo` is ash's and bash's: `-n` leaves out the newline, `-e` takes `\n \t
\\ \0NNN \xHH \c` and the rest, `-E` (the default) none.
`set -e` ends the shell when a command fails that is no condition, `-u`
when an unset variable is used, `-x` shows each command and assignment
(on fd 2, after `$PS4`, `+ ` when unset), `-f` turns wildcards off, `-C`
keeps `>` from replacing a file (`>|` still does), `-n` reads a script
without running it, `-v` shows each line as it is read, `-a` exports every
variable set. `set -o NAME` and `+o NAME` take the long names (allexport,
errexit, noclobber, noexec, noglob, nounset, pipefail, verbose, xtrace;
posix, monitor, vi and the like are taken and do nothing), `set -o` lists
them and `set +o` prints them as commands. **pipefail** makes a pipeline's
status that of its last stage to fail.

**The builtins scripts call** (2026-12-26, plan-shell M2), as POSIX's and
ash's:

- `trap [ACTION] CONDITION...`: EXIT (0) as the shell ends (at `exit`,
  the script's end, set -e's exit), ERR where a failure would end it under
  set -e, or a signal by name (with or without SIG) or number. `''`
  ignores a signal, `-` (or a number first) puts it back, `trap` alone or
  `trap -p` lists them as `trap -- 'ACTION' NAME`. A signal's trap runs
  between commands, after the one running (or the program waited for) is
  done, with `$?` as it was. In `( ... )` and `$(...)` the traps start
  unset (ignored ones stay so), their own EXIT trap runs at their end, and
  the outer ones come back. KILL and STOP cannot be caught. A program the
  shell starts has every caught signal at its default and an ignored one
  ignored: `''` is the kernel's mark too (`SYS_SIGIGN`, below), which
  spawn, fork and execve keep, so `trap '' INT; prog` leaves prog alone at
  a Ctrl-C or a `kill -INT`. A signal ignored when a non-interactive shell
  started (`cmd &` from a shell without job control ignores INT and QUIT,
  as POSIX has it) cannot be trapped there: as ash does, `trap` keeps the
  action and lists it, and the signal stays ignored.
- `printf FORMAT [ARG...]`: `%s %b %c %d %i %u %o %x %X %%`, the flags `- +
  space # 0`, width and precision (or `*`), the format used again while
  arguments are left, a missing one "" or 0; a number may be decimal, `0x`
  hex, `0` octal or `'c` (c's code), and one that is not is said, status
  1. The format's escapes are `\\ \a \b \f \n \r \t \v \NNN`, `%b`'s
  echo -e's (`\c` ends all output). No floats: `%e %f %g` say so.
- `command [-p] NAME ARG...` runs NAME skipping functions; `command -v`
  says what each NAME is (a path, or the name of a builtin, function or
  keyword, or `alias NAME='...'`), status 127 for none; `command -V` and
  `type` say it in words (`f is a function`, `cat is /bin/cat`). `hash
  NAME` looks NAME up and remembers it, `hash` lists them, `hash -r`
  forgets (the shell looks along PATH each time anyway).
- `getopts OPTSTRING NAME [ARG...]`: OPTIND, OPTARG, clusters (`-abc`),
  `-bVAL` and `-b VAL`, `--`, a leading `:` for no messages (`?` with
  OPTARG the letter, `:` for a missing argument). OPTIND starts at 1, and
  a function's `local OPTIND` starts it again.
- `readonly [-p] NAME[=V]...`: setting one, unsetting it, `local` of it,
  read into it are refused; an assignment or unset ends a script (2).
- `alias NAME=VALUE`, `alias [NAME]`, `unalias [-a] NAME`: a command word
  NAME is replaced by VALUE when the command runs (not again within
  VALUE). An alias defined on a line takes effect on that line already
  (ash's from the next).
- `read`: `-p PROMPT` (on stderr, when reading a terminal), `-n N`
  characters, `-s` no echo on a terminal, `-t SECS` (a fraction allowed;
  status 1 when it runs out, as ash's), `-u FD`, `-d DELIM`.
- `cd -L`/`-P` are taken (the working directory has its links resolved
  already), `CDPATH` is looked along (the directory said when found
  there), and `PWD` is set. `umask -S` and symbolic modes (`g-x,o=`).
- `ulimit [-a | -c -d -f -n -s -t -v]`: 64 open files, the rest unlimited;
  setting one is taken and does nothing. `times`: the shell's own user and
  system time from the kernel's accounting; the children's line counts
  those still running (the kernel keeps no total of ended ones).
- `kill -s NAME`, `kill -NAME`, `kill -l [STATUS]`; `test` has `-p -c -b
  -S` by the file's type, and `-u -g -k -O`.

A script that ends without `exit` ends with its last command's status.

**The shell's arguments** (2026-12-26), as POSIX's: `sh [-aCefinuvx] [-o
NAME] [-c CMD [NAME [ARG...]] | -s [ARG...] | SCRIPT [ARG...]]`. The
letters are set's; `-c` runs CMD, `-s` reads commands from fd 0 with the
ARGs as `$1`..., `-i` makes the shell interactive whatever fd 0 is. C4IX's
own: `-p`, the prompt on the input line (the desktop's Terminal), and
`--run LINE`, as often as wanted, lines run first as if typed at the prompt
(init's `--desktop`: `persist -d 60 &`, `desktop &`, `top`). That was `-e
LINE` until 2026-12-26; `-e` is errexit now, and `-e LINE` is still taken
from an older init when LINE is no file and no `-c` follows. A script that
cannot be opened is status 127.

**Messages, jobs and statuses** (2026-12-26). The shell's own messages
(cannot find, syntax errors, bad substitutions, what a builtin refuses) go
to its standard error, where the command's redirections send it: `nosuch
2>/dev/null` says nothing. A script says nothing of its background jobs;
an interactive shell says when one starts and, at the next prompt, when it
has ended, on stderr. A program's status is its exit code's low 8 bits
(`exit 300` is 44), or 128 and the signal that ended it (143 for TERM).
`wait PID` gives a job's status even after it ended. A PID that is no
child of the shell is waited for as C4IX's sh always did, by the kernel's
task wait, until that task has gone, and said: `[PID] done (STATUS)`
(127 for no such task). A boot's scripts and the tests wait so for init's
root-archive unpacker (`wait 4`); ash refuses a task that is not its
child. The shell reaps
its jobs itself between commands (it waits as POSIX's do, `waitpid`, so
the kernel leaves its children to it). A bad substitution, a `$((...))`
error and a syntax error in `eval` end a script with status 2, as ash's
and dash's do. An executable file that is no program and has no `#!` line
is run as a script by a shell of its own, as POSIX has it.

**Variables and the environment:** the environment the shell is given
(execve's: an SSH login's `HOME`, `TERM` ...; `TERM=c4ix` from init) is its
exported variables, and `export` adds to them. A program the shell starts
gets the exported variables, and the `NAME=VALUE` words before its name
(`uenviron_set` before `spawn`). `PATH` is where commands are looked for.
At the prompt, and in a login shell (its name starts with `-`), the shell
starts it at `/bin:/usr/bin:/usr/games/bin` whatever it was given. A script
and `sh -c` keep the `PATH` they were given, as POSIX's shell does
(2026-12-23, the user's choice), so a `./configure` run with Busybox's tools
first on `PATH` still has them in the shell it runs itself again in; one
given no `PATH` starts at the default too. So `ssh host 'cmd'`, which
Dropbear runs as `sh -c cmd`, has Dropbear's `PATH`: `/usr/bin:/bin:/usr/games/bin`,
or `/usr/sbin:/usr/bin:/sbin:/bin:/usr/games/bin` for root
(`third_party/dropbear/localoptions.h`). `/usr/games/bin` is last, as on
an `ssh host` login's prompt, so `ssh -t host tdoom` finds the game
(2026-12-27; before, only the login's prompt had it). `/usr/bin` holds Busybox's
tools that C4IX has none of its own for (`grep`, `sed`, `sort`, `sleep` ...:
docs/busybox-port.md, plan-shell D11), so neither order of the two
shadows a C4IX program.

**`PROMPT_COMMAND`** (2026-12-17), when it is set, is run before each prompt,
as bash does, and `$?` is afterwards what it was. Midnight Commander's
subshell uses it: the shell says where it is on one descriptor and waits on
another to be let go on (C4IX has no stopped processes, which is how mc does
it elsewhere).

**A command still open at a line's end** -- a quote, an `if` without its
`fi`, a line ending in `|` or `&&`, a here-document's lines -- goes on in
the next line: a prompt asks for it with `>`, and a script reads on. Input
that ends inside a quote runs nothing ("the input ended inside a quote":
status 2, a script's too); one that ends inside an `if` and the like is a
syntax error. A syntax error is said before anything of the command runs;
it ends a script (status 2). In `sh -c` and `sh --run`, the text must be
whole.

**How it runs, with fork and without:** a program is spawned with the
shell's own descriptors pointed where it needs them, and put back after.
A builtin, a function, a compound command, `$(...)` and `( ... )` run in
the shell itself. `$(...)` and `( ... )` copy the shell's variables,
functions, `$1`..., options, traps and directory first and put them back
after, as a forked subshell would have left them; `$(...)`'s output goes
to a file in `/tmp`, read back once it is done. The last stage of a
pipeline runs in the shell itself too: `echo a | read x` sets `x`, as in
ksh, not as in bash.

Two things need a process of their own (2026-12-26, plan-shell M3), and
get one by `fork()` where C4IX has it (the MMU: a PC, the Pi, the page;
`docs/c4ix-mmu.md`, "fork"), which copies all of the shell:

- **a stage that is shell code with a stage after it** (`f | grep x`, `{
  a; b; } | sort`, `while :; do echo y; done | head -1`): its child runs at
  the same time as the stages after it, on a live pipe, and what it
  changes is its own (`{ x=2; } | cat` leaves x as it was). A builtin in
  such a child whose write to stdout fails (the reader has gone) ends the
  child, with 141, as SIGPIPE would: C4IX's SIGPIPE ends nobody. A
  program in it (cat, say) is not stopped so; it ends when its own write
  fails, if it checks;
- **anything in the background but a pipeline of programs** (`{ a; b; }
  &`, `a && b &`, `f &`, `true &`): the child has the shell's variables,
  functions and all, and `$!` is its id.

Where there is no fork (no MMU: native c4m, `c4pc-host` and `cli.js`
without `--mmu`, the page's `?mmu=0`, the GRUB menu's `--no-mmu` entries,
a `vm` guest made without one), the stage runs in the shell as it did
before plan-shell, its output into a file in `/tmp` the next stage reads
once it has ended (so such a stage must end: `while :; do echo y; done |
head -1` does not, and fills the RAM), and the background runs in a shell
of its own given this one's state as a script in `/tmp` (variables,
exported and read-only ones marked, functions, aliases, `$1`..., options,
directory, umask; `sh_statefile`), which removes itself first. A fork
costs about 60-80 ms at 20 MHz and 25-30 ms more per MB the shell holds
(helios `~/gate/plans/plan-shell.md`, 2.1), so the shell keeps its pools
small between commands and forks nothing else: a plain `( ... )` and
`$(...)` still run in it.
What `$(...)` prints goes into the command's words in pieces, the runs
between IFS characters, not a character at a time (2026-12-27): 1.3 MB of
it costs about 62 million cycles at 32 bits, where it cost 376
(test-c4ix-cmdsub).

**`exec`** (2026-12-23), as POSIX has it, for autoconf's configure above all
(`exec 5>>config.log`, `exec 6>&1`, `exec 7<&0 </dev/null`, and `exec
$CONFIG_SHELL "$as_myself" "$@"` to run itself again in a better shell):

- `exec` with only redirections makes them the shell's own descriptors from
  then on: the copies saved to put them back are closed instead
  (`rd_keep`). `NAME=VALUE` before it sets the shell's variable. In a `(
  ... )` or `$(...)` they last to its end and are then put back, since that
  runs in this shell and a forked subshell's would have gone with it. A
  script's own descriptor is moved to the highest free one, 63 down, out of
  the way of the 3 to 9 a script names for itself (configure's `(exec
  3>&0)` probe), as bash keeps its at 255.
- `exec CMD ARG...` replaces the shell (`SYS_EXECVE`). CMD is found as any
  program is, and has the exported variables, the `NAME=VALUE` words
  before `exec` and the redirections. The descriptors an earlier `exec`
  kept go with it. In a `( ... )` or `$(...)`, CMD is run and that ends
  there with CMD's status: exec there would otherwise replace the whole
  shell, which it is part of. In a pipeline's stage or the background, CMD
  is that stage.
- When CMD is not there, it is "sh: exec: CMD: not found", status 127; when
  it is there but will not run, 126 (EACCES says "permission denied", the
  rest give the kernel's reason). A script ends with that status, as
  POSIX's shell does; at the prompt the shell goes on.

Also (plan-shell M5): `function NAME { ...; }` and `function NAME() ...`
as ksh's and ash's; `source` for `.`; `CMD <<< WORD`, WORD and a newline
on CMD's stdin; and a `case` inside `$(...)` needs no `(` before its
patterns (`$(case x in a) ...;; esac)`).

**Not there:** `fc`, job control (`fg`, `bg`, `%`-forms besides `kill`'s
and `wait`'s), `[[ ]]`, `(( ))`, arrays, `${!NAME}`, `${NAME^^}`, `;&`, floats in
`printf`.

**Sizes** (2026-12-26, plan-shell M4): what `$(...)` prints and a
command's words grow as they need (the pool and the names a wildcard
matches move to a bigger block, the words already made moving with
them), bounded by memory; a pool grown past 64 KB is given back between
commands. Functions: as many as there are (the table grows); called as
deep as the shell's stack holds, about 245 levels on the kernel's default
(65,536 words), past which a call (or eval in eval) is refused with
status 2 rather than the shell being killed by its stack guard. A
command's text up to 4 MB; 16,383 words in the commands being expanded
at once; 256 jobs, 128 here-documents and 256 redirections to a command,
8,192 pipeline stages in all. The big tables come from the heap at the
start, not the image. The image is `c4ix-sh.c4r` 479 KB with 32-bit
words, 940 KB with 64-bit (272 KB and 552 KB before plan-shell, 78 KB and
161 KB before the POSIX language), and a program is read and relocated
whole for every task (loader.c caches only -fpic libraries): starting a
shell costs its parent about 0.8 s more at 20 MHz than the first shell
did, 80 ms at the page's 200 MHz.

**Variables the shell sets** (M4): `LINENO`, the line of the script the
command is on (a function's lines counted where it was defined, `-c`'s
and `.`'s from 1); `PPID`, looked up when first asked for; `OPTIND` 1;
`IFS` space, tab and newline; `PS1` (`$ `), `PS2` (`> `) and `PS4` (`+ `)
where not given. The prompt is the shell's own (`c4ix@NAME:DIR$`) until
`PS1` is set, by the person or the environment: then it is `PS1` with its
parameters expanded (M7), and `PS2` likewise for a line that goes on.

**Startup files** (M7, plan-shell D7): a login shell (its name begins
with `-`) reads `/etc/profile`, then `$HOME/.profile`; an interactive shell
(`sh -i -c` too) the file `$ENV` names, its parameters expanded. A script
and `sh -c` read none.

**The tests:** `make test-c4ix-sh`, part of `make test-c4ix`, runs
`src/c4ix/tests/shquote.sh` and `shlang.sh` through C4IX's `sh` on c4m and
holds their output against `shquote.txt` and `shlang.txt`. In shquote,
each case's words are printed in brackets by `args`
(`src/c4ix/user/args.c`, a host-side test program: `[a b][]` is `a b` and
an empty word); shlang goes through the language above, a section at a
time. `make test-ssh` checks the same through an SSH login: `ssh
root@HOST 'echo "a  b" c'` prints `a  b c`, and a quoted `sshd add` line
arrives whole. `make test-c4ix-shcompat` (2026-12-26, part of test-c4pc)
holds the shell to Busybox's ash: each case of
`src/c4ix/tests/shcompat/cases.txt` is run on C4IX by both, at 32 and 64
bits (c4pc-host with the MMU, three machines at once), and sh's stdout,
whether it wrote on stderr, and its status must be ash's. `gaps.txt` lists
what sh does not do yet, each with the step of the shell's plan that
mends it, and `differ.txt` where sh is meant to answer otherwise (held to
`pins/`). `make test-c4ix-ashtests` (plan-shell M6) runs Busybox's own ash
tests that ash passes on C4IX (294 of 356, copied into
`src/c4ix/tests/shcompat/ash`) by sh, each held to its `.right`;
`ash-known.txt` lists those sh does not pass yet.

**What the shell says** (M6) is as ash says it: at a prompt `sh: MSG`, in
a script `NAME: line N: MSG` (NAME its `$0`), a builtin's `NAME: BUILTIN:
line N: MSG`; `CMD: not found`, `CMD: Permission denied`, `syntax error:
unexpected "fi"`, `syntax error: unexpected end of file (expecting
"done")`, `syntax error: unterminated quoted string`, `can't create FILE:
nonexistent directory`, `VAR: parameter not set`, `syntax error: bad
substitution`. A here-document the end of the text closes is taken as it
is. A shell that ends does not wait for its background jobs.

### #! scripts (2026-12-23, kernel 1.1.0)

A file that begins `#!` is a script, and running it runs the interpreter its
first line names, as Linux's `binfmt_script` does. Both ways of running a
program do it: `SYS_EXECVE` (ash, Busybox, libc's `execv*`, an SSH login)
and `SYS_SPAWN` (C4IX's `sh`, libc4ix's `spawn`). `loader_shebang`
(`loader.c`) looks before `c4r_load` does, and hands it the interpreter
instead. What the kernel starts itself (init's programs, `task_spawn`) is
a program, never a script.

- **The line** is in the file's first 128 bytes: `#!`, maybe blanks (spaces
  and tabs), the interpreter's path, then after blanks one argument, the rest
  of the line less the blanks that end it. So `#!/usr/busybox/mmu/bin/sed -f`
  gives sed `-f`, and `#!/bin/x -a -b` gives one argument, `-a -b`, as on
  Linux. A carriage return is part of the line, as on Linux too.
- **The arguments** are `INTERP [ARG] PATH ARGV[1] ...`: PATH is the script
  as the caller named it, and the caller's own `argv[0]` goes. `./t.sh x`
  under `#! /bin/ash -e` is `/bin/ash -e ./t.sh x`.
- **An interpreter may be a script itself.** The rewrite is done again on
  the new argv, up to four scripts deep. A fifth is refused with ELOOP, so a
  script that names itself, or two that name each other, stop at once.
- **Who may run it.** The script needs an x bit for the caller (EACCES
  otherwise; root needs one too, as for a program with a mode). The
  interpreter is then loaded as any program is, its own x bit checked. Its
  setuid and setgid bits count, the script's do not, as on Linux.
- **The task** is named for the script, as Linux names it (`ps` shows
  `t.sh`, not `ash`). Its `/proc/self/exe` is the interpreter's.
- **What fails, and how**:

  | case | execve's errno | spawn's answer (C4IX's `sh`) |
  |---|---|---|
  | the interpreter is not there | ENOENT | SPAWN_BAD: "cannot load", and the kernel's line "SCRIPT: its interpreter X is not there" |
  | more than four scripts deep | ELOOP | SPAWN_BAD: "SCRIPT: scripts more than 4 deep" |
  | no x bit on the script | EACCES | SPAWN_ACCES: "permission denied" |
  | `#!` with no interpreter, or one past the 128 bytes | ENOEXEC | SPAWN_BAD: "no interpreter on its #! line" |
  | the interpreter is no program | ENOEXEC (libc: the file is there) | SPAWN_BAD, the loader's own reason |

  Spawn says SPAWN_BAD rather than SPAWN_NOENT for a missing interpreter:
  `sh` would read SPAWN_NOENT as "no such command" and try its next
  candidate name, when the script is there. The kernel logs why, and `sh`
  prints the log's line ("sh: the kernel says: ...").
- **Before 1.1.0** a script with `#!` was "not a .c4r" like any text. ash
  then ran it itself (execve's ENOEXEC: a shell runs such a file as its own
  script), whatever its line said, and C4IX's `sh` said "cannot load". Now
  the line decides. A file without `#!` is as before: ash runs it, and
  `sh` cannot.

**configure runs directly** (2026-12-23). An autoconf script begins `#!
/bin/sh`, and C4IX's `/bin/sh` is its own shell. Run directly, configure
starts there, fails autoconf's POSIX probe (`$as_required`), looks along
`/bin:/usr/bin:$PATH` for a better shell, finds `/bin/ksh` (Busybox's ash),
and runs itself again in it with `exec $CONFIG_SHELL "$as_myself" "$@"`. From
then on it is ash's, as under `c4configure`: `SHELL='/bin/ksh'` in
config.log. Before `sh` had `exec` (6.1, "exec"), that exec was "sh: cannot
find exec" and status 255. Before `#!` (1.1.0) ash ran a `./configure` itself,
by its ENOEXEC fallback. So `export
PATH=/usr/busybox/mmu/bin:/usr/busybox/bin:/bin; CC=c99 ./configure` in a
package whose config.guess and config.sub know C4IX goes to the end, as
`make test-c4ix-shexec` has pcre2's do. The `PATH` reaches ash because a
script keeps the `PATH` it was given. `c4configure` is unchanged and still
the short way: it puts C4IX's config.guess and config.sub in, sets `PATH`,
`CC=c99` and `--disable-dependency-tracking`, and runs ash itself.

**The test:** `make test-c4ix-shebang` (`src/c4pc/tests/test-c4ix-shebang.sh`, in
test-c4pc), at 32 and 64 bits. From ash and from C4IX's `sh` it runs a
`#! /bin/ash -e` script with arguments, a `#!/usr/busybox/mmu/bin/sed -f`
one on stdin and on a file, a script that runs both, and one whose
interpreter is a script given an argument. Busybox's `env` then says each
refusal's errno: a missing interpreter, a script that names itself, one with
no x bit, an empty `#!` line and an interpreter past 128 bytes.

## 6.2 The C4KE compatibility layer (2026-08-05)

C4KE's own binaries run as C4IX tasks, **unmodified** -- the same
files C4KE's suite runs. If one ever needs a rebuild to pass, the
layer is wrong, and that is the strongest check available.

    ./c4m load-c4r.c -- c4ix.c4r ps.c4r
    ./c4m load-c4r.c -- c4ix.c4r top.c4r -b -n 2
    ./c4m load-c4r.c -- c4ix.c4r innerbench.c4r -n 2

Working: `ps`, `top`, `spin`, `bench`, `benchtop`, `innerbench` --
including innerbench's default mode, where each "benchmark" is a whole
C4KE compiled from source inside a nested c4m.

### How it attaches

C4KE reaches its kernel through custom opcodes >= 128, which no VM
implements, so they arrive as `TRAP_ILLOP` -- the same door C4IX's own
`SYS_*` gateway uses, with the same argument shape. The hook is one
`else if` in `sched_trap`'s ILLOP gate, and one module, `c4ke.c`.

Only `OP_REQUEST_SYMBOL` (128) is a fixed number. u0 asks for every
other service **by name** at startup, so C4IX assigns its own
numbering and the binaries never need to know. Lookup uses `memcmp`
-- the `MCMP` opcode, one instruction -- over `len + 1` bytes, so the
match is exact rather than C4KE's prefix compare, with a length test
in front that rejects nearly every candidate in two instructions. A
hand-rolled comparator would be ~8 instructions per character, and u0
issues 27 lookups before `main`.

### Why it is slower, and why that is the right trade

`bench` scores about 72% of its C4KE figure, the nested kernel about
65%, with wall time within 6%. Under C4KE every `printf` goes straight
to the host; under C4IX each one traps and the kernel formats it onto
whatever fd the parent supplied. That is the tax for having pipes,
redirection and a VFS at all -- C4KE is faster the way DOS is faster,
by not offering the feature.

### The parts that were not obvious

- **Constructors must run in the task**, not at load time. C4IX ran
  them in the SPAWNING task's context, and u0's constructor caches its
  pid and its parent's and installs eight signal handlers -- all of
  which would have been wired to the wrong task. They now run from
  `task_shim`, which also made destructors possible for the first
  time, closing an X1 debt.
- **printf had to become real.** Both implementations knew five
  conversions; `ps` uses `%3ld`, `%4ld.%03d`, `%2d`, `%3d%%` and
  `%*s`. The last is the one that proves it: an unrecognised spec that
  does not *consume* its width argument shifts every conversion after
  it, so the output would be wrong rather than merely misaligned.
- **Signal delivery builds a trap frame by hand**, and two slots have
  no local symptom if omitted: `bp+6` mode (the garbage C4KE left
  there was its shutdown segfault) and `bp+9` interval (C4IX opted
  into `CONF_TRAP_RESTORES_INTERVAL`, so TLEV restores preemption from
  it).
- **The default action for an unhandled signal is IGNORE**, except
  KILL, TERM and INT. `top` signals its parent with SIGUSR1
  unconditionally and `innerbench` installs no handler for it, so a
  POSIX "terminate" default would kill innerbench the moment top
  started.
- **argv must be copied.** `benchtop` rewrites its own argv array
  between spawns and `innerbench` frees its argv while the spawned
  tasks still run.
- **Ctrl-C derives the foreground job** from the wait chain rather
  than being told. C4KE has programs declare themselves with
  `c4ke_set_focus`; the compat layer accepts that call and ignores it.
- **The image comes from `argv[0]`**, not from the `name` argument,
  which is a label -- innerbench passes the title "inner-kernel" with
  `argv[0] = "c4m"`.

### What a nested kernel does NOT do

It does not steal the host's trap handler. `c4m.c` never *calls*
`install_trap_handler`; its `ITH` case is a store to the interpreter's
own variable, so a nested C4KE's `ITH` is absorbed by the nested c4m
and never reaches the host. `c4m.c4r` emits no `ITH` and no `C4CF` at
all. The hazard is narrower: loading `c4ke.c4r` **directly** as a C4IX
task, with no c4m in between, would replace the handler -- the
documented "a child kernel disables its parent". Nothing in the target
set does that.

Running `c4ke.c4r` directly would need per-task trap handlers, which
C4IX could actually provide (unlike C4KE, it has per-task state: a
trapped `ITH` could go in the task struct and `sched_trap` could
dispatch faults to it). Not done, and not needed.

## 7. Measured results (2026-08-03)

All C4IX figures are VM cycles from the machine's own counter, taken
in a single run, so they are exact and repeatable rather than
wall-clock estimates.

| C4IX boot | cycles |
|---|---|
| loading the kernel image (load-c4r.c, before any C4IX code) | 311,615 |
| kernel init: main to handing off to init | 12,994 |
| spawn + load + run the first user program | 18,859 |
| **total, power-on to userland** | **343,468** |

| C4IX operation | cycles |
|---|---|
| syscall (getpid through the trap gateway) | 1,237 |
| yield (a full context switch) | 1,237 |
| spawn + wait a trivial program | 15,005 |
| pi100 (same code as C4KE's bench) | 165,896 |
| pi300 | 592,056 |
| factorial(10), recursive | 1,393 |

**Against C4KE.** End to end -- boot a kernel and run one trivial
program -- C4IX takes under 10ms of wall time where C4KE takes 0.31s.
Most of that gap is not efficiency: C4KE spends ~200ms at boot
deliberately measuring the host's instructions-per-second, which
C4IX does not do. C4KE's own report is "Kernel ready in 201ms after
897.7k cycles" (801.7k for the c4lc-compiled build), against C4IX's
324.6k cycles to the same point -- 2.8x fewer, though 96% of C4IX's
figure is the shared loader reading the image, so the kernel's own
initialization is only ~13k cycles.

One honest caveat on methodology: a probe task calling
`__c4_cycles()` under C4KE returns a number (159k) that cannot be
reconciled with either C4KE's own accounting or the wall clock, so
that measurement is NOT used for the comparison above. C4KE appears
to account cycles per task rather than exposing the raw counter.
Cross-kernel claims here rest on wall time and each kernel's own
boot report, both of which agree.
