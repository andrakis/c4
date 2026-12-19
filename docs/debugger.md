# The debugger

A debugger built into the engines: libjs (node, and later the page) and
c4pc (c4pc-host, and later the bare PC). One debugger sees the C4IX
kernel, every task, every CPU and the devices, and needs nothing from the
guest to stop it. The plan, with what is still to come (watchpoints, the
page's panel, VS Code, COM2 on the bare PC, variable names), is
`~/gate/plans/plan-debugger.md` on helios.

What is built (D0-D3): breakpoints, stepping by instruction and by source
line, finish, backtraces, registers and memory, on both engines, and
C4IX's tasks, programs and shared libraries under its MMU.

## Using it

Start the machine with its debugger listening, then attach the command
line:

    node libjs/cli.js --debug 0 --debug-wait .dbg/fact32.c4r
    ./c4pc-host --debug 0 --debug-wait .dbg/fact32.c4r
    #   ... says "debugger on 127.0.0.1:PORT" on stderr
    node tools/c4dbg.mjs --port PORT

- `--debug PORT` listens on 127.0.0.1:PORT (0: any free port).
  `--debug-wait` keeps the machine before its first instruction until the
  debugger says go. Without it, attaching stops the machine where it is,
  as gdb's attach does.
- c4dbg reads the program's symbols and source map from the image the
  machine booted (`--image FILE` for another), and sources from the
  current folder and `--dir DIR`. Compile with `-g` to have lines.
- `-x FILE --batch` runs a script: the tests do.

Commands are gdb's: `break`/`b` and `tbreak` (FILE:LINE, FILE:FUNC, FUNC,
LINE, *ADDR), `delete`, `continue`/`c`, `step`/`s`, `next`/`n`,
`stepi`/`si`, `nexti`/`ni`, `finish`, `backtrace`/`bt`, `info
registers|breakpoints|threads|tasks|sharedlibrary|line`, `x/Nx|d|b|s`,
`print`/`p` (`/x`), `set $reg = v`, `list`, `disassemble`, `thread N`,
`quit`. Ctrl-C stops a running machine.

### C4IX

The kernel has a descriptor, `c4ix_dbg` (src/c4ix/loader.c), with where
its tasks, CPUs and shared libraries are and the offsets of the fields the
debugger reads. When the booted image has it, c4dbg knows C4IX:

- `info tasks` lists the tasks, `*` the one the current CPU runs; `info
  threads` gives each CPU's mode and task; stops say the task, `[task 6
  ls]`.
- `break ls.c:main` before ls runs waits for it: the kernel calls
  `c4ix_dbg_loaded` when a program's image is in place, and the debugger
  sets the breakpoint then (one stop it continues through).
- `break LOC task N` stops only for task N (`task $task`: the one running
  now). A breakpoint in a shared library (`break __c4ix_syscall`) is in
  every task that maps it unless it is limited so.
- `bt` from the kernel goes through the trap into the task: `sys_dispatch
  <- sched_trap <- <trap from user mode> <- __c4ix_syscall <- uclock <-
  main`.
- Programs are found on the host under the disk's folder (`--sysroot`,
  default the image's folder's `disk/`): `/bin/NAME` is `c4ix-NAME.c4r`,
  `/lib/NAME.c4s` `c4ix-NAME.c4s`.
- `next` and `step` over a syscall, or through an interrupt, go on to the
  same task's return, whatever else runs meanwhile.

### Several CPUs

Each CPU is a thread (`info threads`, `thread N`), and when one stops
they all do.

- On the round robin (`--cpus N`, smp.js and smp.c) a stop ends the round
  where it is, the other CPUs between their turns, and the round goes on
  from there: a run that was stopped is the same run, to the cycle, as
  one that was not. This is the mode for chasing races.
- On threads (`--parallel`, par.js and par.c) the CPU that stops asks the
  others to park, and each does at the end of its slice (up to 64K
  instructions; CPU 0's, 16K). One parked in CWAI, or asleep, is woken
  to park, as an IPI would wake it: its CWAI returns and its caller looks
  again, its sleep ends early.
- `stepi` steps the current CPU alone. On threads it runs on that CPU's
  own thread. A CPU halted, never started, or (on the round robin)
  parked in CWAI cannot be stepped.
- `info threads` says when a CPU is not simply stopped: parked in CWAI,
  asleep, halted, off, or (on threads) not parked in time.
- `break LOC cpu N` stops only on CPU N.

Under the MMU a breakpoint is in one of two spaces: kernel mode's
physical addresses, or a task's virtual ones (user addresses are a window
from 256 MB, each region at its own address in every space). Without the
MMU everything is physical.

## How it works

**No code is patched.** Code is shared between tasks, moves with swap,
and is read by programs that check it. While a breakpoint is set the
engine runs a copy of each of its loops with a look before every
instruction: a byte of a page table of breakpoints (a byte for each 4 KB
page of addresses) and a call only on a page that has one. With none set,
the loops run as they always did.

- libjs (`libjs/dbg-loops.js`) makes the copies from the loops' own text,
  as `mmu.js` makes `runUserId`: `runPlain`, `runUser`, `runUserId` and
  `Mmu.run`'s dispatcher. Each edit names the text it expects, and making
  a copy throws if one no longer matches, or if the copy names something
  dbg-loops.js does not supply.
- c4pc includes each loop twice: `engine-loop.h` (`eng_run_plain`,
  `eng_run_plain_dbg`) and `mmu-loop.h` (`run_user`, `run_user_dbg`).
- `Machine.run` / `machine_run` test once per run whether a debugger is
  attached. Nothing is added per instruction to the plain loops.
- The look is before the cycle is counted and before `boundary()`: a stop
  leaves the machine exactly as a run that ended there on its budget. So
  breakpoints do not change cycle counts, and a run with breakpoints is
  the same run, to the cycle.

A stop leaves the CPU before the instruction at its pc. Its next run runs
that instruction without looking (the skip), as gdb steps over the
breakpoint it stopped at.

On threads each CPU past 0 has its own debugger state in its worker
(libjs) or shares CPU 0's under a lock (c4pc). In libjs the breakpoints,
their counts, the stop word and each CPU's registers are in a small
SharedArrayBuffer (`libjs/dbg-share.js`); a worker rebuilds its
breakpoints from it between slices when they change.

## The wire

gdb's framing, `$payload#checksum` with `+`/`-` acks until
`QStartNoAckMode`, `^C` to stop; gdb's commands where one fits and c4's
own (`qC4.*`) where none does. Numbers are hex. Threads are CPUs, from 1.
`libjs/dbg-server.js` and `src/c4pc/dbg.c` answer the same.

| packet | answer |
|---|---|
| `?` | the last stop; of a running machine, it stops it and answers when stopped |
| `qSupported`, `QStartNoAckMode` | as gdb's |
| `qfThreadInfo`, `qsThreadInfo`, `qC`, `Hg N` | the CPUs, the current one, choose one |
| `qC4.Info` | `engine:libjs|c4pc;word:4|8;cpus:N;mmu:0|1;loops:0|1;` |
| `qC4.Regs` | the names, in `g`'s order: `pc,sp,bp,a,mode,cpu,cycle,traph,interval,ptbr,udir,task` |
| `qC4.Cpus` | each CPU's state: `run`, `wait` (parked in CWAI), `sleep`, `halt`, `off`, `busy` (did not park) |
| `qC4.Image` | `path:HEX;code:ADDR;data:ADDR;` of the booted image |
| `g`, `p N`, `P N=V` | registers, each a word low byte first (cycle 8 bytes) |
| `m A,N`, `M A,N:HEX` | physical memory |
| `qC4.Vm:DIR,A,N` | memory through a page directory, `--` a byte not there |
| `qC4.Break:A[;cpu=N;mode=N;bpmin=X;ignore=N;temp=1;space=1;task=N]` | a breakpoint's id; space 1 a task's virtual address |
| `qC4.Delete:ID`, `qC4.Breaks` | delete; list `id,addr,hits;...` |
| `Z0,A,K`, `z0,A,K` | gdb's breakpoints, no conditions |
| `qC4.TaskAt:CUR,OFF` | where the running task's id is (the word pointing at it, as the CPU sees it, and the id's offset) |
| `c`, `s`, `vCont;c`, `vCont;s` | continue (the answer is the next stop), one instruction |
| `D`, `k` | detach (breakpoints go, the machine runs on), kill |

A stop is `T05thread:N;reason:bp|step;id:ID;cycle:C;`, `T02...reason:pause`
for ^C, `W00` the machine ended with that status.

## Tests

- `test-dbg-core`: libjs's core: breakpoints, conditions, stepping, and
  C4IX run to the same cycle with breakpoints, with and without the MMU.
- `test-dbg-cli`: a scripted session on factorial (`src/tests/factorial.c`
  compiled -g), the map, and ^C on a running C4IX.
- `test-dbg-c4pc`: the same session on c4pc-host, the same transcript,
  and the two engines stepped side by side, every register compared at
  every instruction (`tools/dbg-lockstep.mjs`).
- `test-dbg-c4ix`: a session on C4IX with its MMU, on both engines.
- `test-dbg-smp`: C4IX on 4 CPUs: stops, steps and the same run on the
  round robin, in process; a session on both engines, round robin (the
  same transcript) and on threads.
