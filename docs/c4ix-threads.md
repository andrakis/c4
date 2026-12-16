# Threads in C4IX

C4IX's programs could run as several tasks at once, on several CPUs. Until
2026-12 they could not run as several threads: lines of execution in one
program's memory, side by side. A task could start another program
(`spawn`), or borrow its own memory for a child while it waited (`vfork`).
Nothing let a second function of the same program run beside the first
one with the same globals and heap. An httpd load tool (`hload`, with
`-t` threads, after Apache's `ab`) asked for it, and so will ports that
expect pthreads. Busybox does not: its NOMMU configuration uses vfork
(docs/busybox-port.md §4.1).

This is the design and what was built: branch `threads`, merged into c4pc.

## The model

A thread is a task in its **leader's** address space. The leader is the
program's first task, the one `spawn` started.

The vfork child was already most of one. It is a task whose `vfparent` is
the task whose memory it uses, and a dozen places follow `vfparent` to
find the memory that is really meant:
- `mmu_root`, `MMU_DIR` and `mmu_dir_of` find the page directory;
- `umem_alloc` and `task_ualloc` find the heap;
- `mmu_adopt` maps a stack into that space.

A thread sets `vfparent` to its leader, and a flag of its own, `TF_THREAD`,
says that the leader goes on running. Behaviour that is vfork's alone is
keyed by `TF_VFCHILD`, which a thread does not have.

| shared with the leader | its own |
|---|---|
| the address space and the heap | its stack (guarded; it does not page out) |
| the image and its libraries' data | its registers, its scheduling, its CPU |
| the descriptors and the cwd (`FDT(t)`) | its pending signals |
| the environment | its TLS word |
| privs | affinity and nice (inherited when made) |

**Lifetime**
- A thread ends when its function returns, or when it calls
  `uthread_exit`. Its value is its exit code, which `uthread_join` (that
  is, `SYS_WAIT`) returns. A thread no one joined is reaped as an orphan,
  and a join after that is answered from the ghost table.
- **A group's end:** any of these ends every thread of the program, as on
  Linux:
  - an exit from any thread;
  - a fault in any thread;
  - a fatal signal;
  - the leader's `uthread_exit` (for now).
- The leader's memory waits for its threads: `nthreads` keeps it from
  being freed while one is still on a CPU (`task_busy`).
- `waitpid` never sees a thread.
- **`execve` from a program with threads** (`sys_threads_end`,
  `sys_exec_takeover`):
  - Every other thread is ended first and released once it is off its CPU.
    The caller sleeps a millisecond at a time meanwhile, and its call runs
    again.
  - From the leader, the exec then goes on as ever.
  - From another thread, that thread takes the program over, as on Linux:
    - it gets the leader's id, so the program's parent's wait is its own;
    - it gets the leader's parent, descriptors and cwd;
    - it leaves the group, and the new image gets an address space of its
      own;
    - the old leader ends with no parent.
  - The thread's old stack is in the old leader's space, which stays until
    that stack is freed at the CPU's next trap (`stale_leader`).
  - An image that will not load returns -1 to the caller as before, but the
    other threads have been ended by then.

## The kernel

**`SYS_THREAD` (241)**

| op | arguments | what it does |
|---|---|---|
| 1 | START ARG | a thread of this program, running `START(ARG)`; START never returns (libc's ends the thread). Returns its id |
| 2 | CODE | this thread ends alone; CODE is its join's |
| 3 | | this task's id |
| 4 | V | sets this thread's TLS word |
| 5 | | reads this thread's TLS word |
| 6 | | the address user mode reads the TLS word at |

`task_thread` (task.c) is modelled on `task_vchild`:
- it gets a stack from `sched_forge`, mapped into the leader's space by
  `mmu_adopt`;
- it borrows the leader's libraries' data by pointer;
- it starts in `SV_REGS` at START, with a return address of 0 and ARG
  above it, as a call leaves them.

**`SYS_FUTEX` (268)**
- `1 ADDR VAL` waits while the word at ADDR holds VAL. It returns 0 once
  woken, or 1 if the word already held something else.
- `3 + 16 * MS ADDR VAL` is `1 ADDR VAL` for at most MS milliseconds. The
  waiter is asleep on the clock (`TS_SLEEPING`), with `EV_FUTEX` in
  `ev_wait`, so that a wake finds it and no other sleeper. It returns 0
  however it ended: the caller looks at its word, then at its clock.
- `2 ADDR N` wakes N of the tasks waiting on ADDR, or all of them if N is
  below 1. It returns how many it woke.
- The test and the wait happen together under the lock, so a wake that
  comes between a thread's look at the word and its wait is not lost.
- A waiter is `TS_WAITING` with `wait_for == FX_WAIT`, and is found by its
  `fx_addr`. A user address names one word on the machine (one user
  window, docs/c4ix-mmu.md §13).

**Atomics.** CAS, XCHG and FADD (opcodes 70-72) run in user mode on a
machine of several CPUs. On a machine of one CPU they are illegal opcodes,
and the kernel now does them in that trap (`sched_atomic`). Nothing else
runs while it does, which makes them atomic. A thread library can
therefore use them on any machine.

**TLS.** The TLS word lives in a slot that `loader_switch` sets to the
running task's `tls` at every switch:
- under SMP, a word of each CPU's local window, as a shared library's
  `__c4_dbase` is;
- on one CPU, a slot page's word (or a kernel word, with no MMU).

User mode reads it without a syscall, at the address `SYS_THREAD 6` gives.

**What had to change for two tasks of one space at once**
- **Unmapping:** a released region is shot down on every CPU that has its
  space loaded (`mmu_release` → `mmu_shootdown`). This was already a bug
  for single tasks: one that freed a block and moved to another CPU could
  read the freed frames there. See "What it found" below.
- **The slab allocator.** Two threads of one heap may want its last free
  block at once:
  - the free block is looked for again, and taken, under `mmu_ulock`;
  - a page is carved from the chunk under the same lock;
  - a new chunk is made with no lock held, because `mmu_region` may want
    the kernel lock, and a syscall holding that may want `mmu_ulock`.
    Holding a lock across it deadlocked, and libjs named the two locks.
- **Descriptors and cwd:** `FDT(t)` is the leader's for a thread. It is
  used in vfs.c's `fd_*` functions, in poll, in pipe readiness, by
  `SYS_CLOEXEC`, `vfs_cwd` and `chdir`. `fd_closeall` skips a thread.
- **Paging:** a thread's own regions (its stack) stay in memory
  (`TF_PAGEOK`). The leader's heap may go out, and page-out already shoots
  down per directory. Threads are not held (`TF_HOLDOK`).

## The library (libc4ix, linked into libc too)

**Threads**

```c
int  uthread_create(int fn, int arg, int stack);   // its id, or -1; stack 0: the default
void uthread_exit(int v);
int  uthread_join(int id, int *ret);
int  uthread_self();
```

**A mutex, a condition and a once:** each is an int that starts at 0.
- `umutex_lock`, `umutex_trylock` and `umutex_unlock` are Drepper's
  three-state futex mutex (0 free, 1 held, 2 held with waiters). An
  uncontended lock or unlock is one atomic, with no syscall.
- `ucond_wait`, `ucond_signal` and `ucond_broadcast` use a word that
  counts the signals. A waiter sleeps on the value it read before it let
  the mutex go.
- `ucond_timedwait(c, m, ms)` is `ucond_wait` for at most MS milliseconds:
  0 if the condition was signalled, else -1.
- `uonce(&once, fn)` runs `fn` once, for whoever asks first; the rest
  wait for it.
- A program that has made no thread takes and frees a mutex with a plain
  store: it has nothing to be atomic against, and on one CPU an atomic is a
  trap into the kernel. glib locks and counts references all the time,
  threads or not.

**`pthread.h`** (`src/c4ix/libc/include`) gives the POSIX names over
these: `pthread_create`, `join`, `detach`, `exit`, `self`, `equal`, and the
mutex, cond, once, rwlock and key calls. For glib (E6 of the editors' plan):
- A mutex is an int, 0 to begin with. A **recursive** one's int is the
  address of a block (the lock, its owner, how deep), which is never 0, 1
  or 2, so a program built before there were any is as it was.
- A condition's int counts its signals by 2. Its low bit is the clock its
  **timed waits** go by, `CLOCK_REALTIME` or `CLOCK_MONOTONIC`.
- **Keys** (`pthread_key_create`, 128 of them): each thread makes its table
  at its first `pthread_setspecific`. `uthread_exit` gives what it holds to
  the keys' destructors, through a pointer the first `pthread_key_create`
  sets, so a program without keys does not carry them.
- A **reader-writer lock** is a mutex, a condition and two counts. Readers go
  in whenever no one writes, as glibc's do by default.
- **Attributes** are an int each: a thread's stack size and whether it is
  detached, a mutex's type, a condition's clock.

Not there: cancellation, and what only a scheduler could keep (priorities,
affinity through pthread).

**What libc keeps per thread.** Each thread has a block that its TLS word
points at, holding:
- its varargs stack. Every variadic call gathers its arguments onto a
  stack (`__c4cc_make_va`), and two threads' `printf`s would otherwise
  mix theirs.
- what the thread runs.

- its `errno`. libc.h's `errno` is `*__c4ix_errno()`: the thread's
  block's word, or for the first thread `errno` itself, the symbol that
  programs built before threads still name. `fp.c` and `math.c` keep the
  program's `errno` for their range errors: the desktop links `fp.c`
  without libc, and their own tests compile each alone.

The first thread has no block and keeps the globals. A program that makes
no thread never reads the slot. `uprintf` and `ufprintf` hold a lock
round their buffer once threads exist, so one call is one write.

**stdio's FILEs** each have a recursive lock (`lk`, its owner and depth,
at the end of `FILE`). Every FILE call takes it round its body, so a call
made inside another (vfprintf's fputc, fclose's fflush) takes it again.
Nothing is locked until the program makes its first thread.

**Not per thread, as in POSIX:** `strtok`, `rand`, `localtime`,
`getenv`/`setenv` and `atexit`.

## What it found

- **A freed block stayed readable from another CPU.** `mmu_release`
  unmapped and freed with no shootdown, and `mmu_switch` does not flush a
  space it finds already loaded. A probe touched a block on CPU 1, freed
  it on CPU 0, then read the freed address on CPU 1. Under libjs
  `--parallel`, 2 rounds of 4 read the freed frames, one of them another
  task's data. Fixed (bbf3ec7) for every program, threads or not.
- **User-mode atomics were not atomic on parallel CPUs under the MMU.**
  libjs's `par.js` and c4pc's `par.c` took the word's virtual address for
  a physical one, missed the arena, and fell back to a plain load and
  store. They now ask the MMU for the frame first (`mmu.js` `phys32`,
  c4pc `mmu_phys`). Nothing had used user-mode atomics before.

## Tests

`threadtest` (`src/c4ix/user/threadtest.c`; its checks are in
`src/c4ix/tests/threadtest.txt`) runs in test-libjs and test-c4ix-smp. It
checks that:
- four threads count to 8000 under a mutex, with yields inside it, and to
  8000 by FADD;
- joins give each thread's value;
- four threads print 200 lines at once, every one whole;
- malloc and free work from four threads at once;
- a condition hands over 100 values;
- a thread reads a descriptor the first thread opened;
- `uonce` runs its function once;
- a program whose threads spin ends with its first thread;
- a thread's fault ends its program (with the MMU);
- an exec from the first thread ends the others and runs the new image;
- an exec from another thread takes the program over, and the parent's
  wait is the new image's.

`pthreadtest` (`src/c4ix/libc/tests/pthreadtest.c`, built against libc,
with `pthreadtest.txt`) checks that:
- (E6) keys and their destructors, a recursive mutex, a reader-writer lock,
  a stack size, timed waits that end at their time and at a signal;
- pthread.h's names work: a mutex, a condition (as a barrier), once and
  join;
- `errno` is each thread's own, the first thread's included;
- four threads print 200 lines at once through `printf`, every one whole;
- four threads write 200 lines into one `FILE`, every one whole when read
  back.
