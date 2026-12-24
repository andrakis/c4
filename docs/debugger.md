# The debugger

A debugger built into the engines: libjs (node, and the page) and
c4pc (c4pc-host, and c4pc.elf on the bare PC). One debugger sees the C4IX
kernel, every task, every CPU and the devices, and needs nothing from the
guest to stop it. The plan, with what is still to come (variable
names), is `~/gate/plans/plan-debugger.md` on helios.

What is built (D0-D9): breakpoints, stepping by instruction and by source
line, finish, backtraces, registers and memory, on both engines; C4IX's
tasks, programs and shared libraries under its MMU; several CPUs;
watchpoints, tracepoints, the machine's halts caught, and the ring of the
last branches; time that stands still while the machine is stopped; the
bare PC, its debugger on COM2; a panel in the page; and VS Code.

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
`quit`; and `watch`, `rwatch`, `awatch`, `trace`, `catch`, `info ring`
(below). Ctrl-C stops a running machine.

**Variables** (D10): a program compiled `-g` by c4lc carries its
functions' parameters and locals by name, type and place (the SVAR
chunk, docs/c4-explorer.md 2.6). `info args` and `info locals` list the
stopped frame's with their values, `print NAME` prints one as its type
has it (a `char[]` as a string, a pointer in hex), `watch NAME` watches
where it is, and a name is its value in an expression (`print n - 1`,
a watch or a hover in VS Code).
VS Code shows them as the frame's Arguments and Locals, and the page's
panel as its Locals (a frame's, when the backtrace's frame is clicked).
Without them (`-g0`, c4fc, c4cc) the arguments are the words the caller
pushed, unnamed, as before.

### Watchpoints, tracepoints, catches, the ring

- `watch EXPR` stops after a write to the word there (`rwatch` a read,
  `awatch` either), and says what wrote it and where: an instruction
  (`SI at 0x... in main () at x.c:33`), a block opcode (`MCPY`), a device
  (`READ (disk DMA)`, `disk DMA (block device)`, `network DMA`, `swap
  in`), an accelerator (`accelerator os/c4ix op 0`), an atomic; and the
  old and new values. `len N` watches N bytes, `task N` and `cpu N` only
  that task's or CPU's accesses.
- Watchpoints are on physical memory. In user mode under C4IX the address
  is the stopped task's, made physical when it is set (`phys`: take it as
  physical); a page that is not in memory then cannot be watched. Kernel
  races are about physical words.
- Not watched: pushes and the stack words the loops keep to themselves
  (`PSH`, `ENT`, `JSR`, the fused `STL`, a trap's frame), a double's
  operands, and what a device reads.
- `trace LOC` is a breakpoint that logs each hit and goes on; `watch ...
  log` a watchpoint that does. A hit is a line: `[trace 3] cpu 0 cycle N:
  wrote 0x...: 0x0 -> 0x1  (bump < main)`, with the callers.
- `catch` lists what is caught; `catch wild guard tlev rom dbg` (or `all`,
  `none`) chooses. Caught, the machine stops where it would have halted:
  a jump into the null guard (`wild`), the boot stack's guard (`guard`), a
  TLEV that restores its own address (`tlev`), a store into the ROM
  (`rom`, which does not halt, and is dropped), the DBG opcode (`dbg`,
  which then does not trap into the guest's own debugger). A client has
  the first four caught from when it comes. `continue` after a halt that
  was caught halts, with its message.
- `info ring [N]` shows the current CPU's last N control transfers, newest
  first: the jumps, calls, returns, taken branches and traps the debug
  loops saw (64 kept a CPU). After a wild jump it goes back to the bad
  call. The ring is kept while anything is set, a catch included.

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

### The bare PC

c4pc.elf's debugger is on COM2 (COM1 is the console), at 115200:
`--debug com2` on its command line, `--debug-wait` as above. In QEMU,
COM2 can be a TCP port, which c4dbg attaches to as to c4pc-host's:

    qemu-system-i386 -accel kvm -cpu host -m 512 -display none \
      -serial file:com1.txt -serial tcp:127.0.0.1:4444,server=on,wait=on \
      -kernel c4pc.elf -append "--mmu -m 64 --debug com2 --debug-wait" \
      -initrd "src/c4bb/images/c4ix32.c4r,disk.tar drive"
    node tools/c4dbg.mjs --port 4444

- `wait=on` starts the PC when c4dbg comes, so nothing it sends is lost
  to a PC not yet listening. VirtualBox's and VMware's COM2 can be a TCP
  server or a pipe too; a real PC's is a cable, to a host's serial port
  (`socat TCP-LISTEN:4444 /dev/ttyS0,raw,b115200` makes it a port).
- On GRUB's ISO the image's path is GRUB's (`/boot/...`): give c4dbg
  `--image` with the host's copy.
- A line has no client coming or going. c4dbg says `D` (detach) when it
  quits, so the machine runs on with nothing set; a client that comes,
  after one that died without saying so, starts clean (`qSupported`).
- The hypervisor's guests wait while VM 0 is stopped. The debugger sees
  VM 0 alone (D12, guest machines, is still to come).
- Memory comes at 11 KB a second: `x` of a large range, or a first `bt`
  under C4IX (its tasks' tables), takes a moment.

### The page

`?debug` on the page (`libjs/web/`; Configuration, Debugger) puts the
debugger's panel below the terminal and the display, under a divider
that is dragged to share the height (kept for the next visit,
double-click to reset); `?debug=wait` boots
the machine stopped before its first instruction. The server runs in the
page's worker (worker.js), its wire the page's messages; the panel
(`libjs/web/debug.js`) is the client, on the same library as c4dbg.

- Pause, Continue, Step, Next, Step insn and Finish.
- The source: the program list holds the kernel (or the bare program)
  and, under C4IX, every program and library on the disk; a click on a
  line sets a breakpoint there (on the first line from there with code),
  a click on a marked line takes it away. A breakpoint in a program not
  yet running waits for it, as `break` does in c4dbg. A click while the
  machine runs pauses it unseen, sets the breakpoint, and lets it go on.
- At a stop: where (the task, under C4IX; the CPU, with several), the
  line marked, the backtrace (a frame's click shows its line), the
  registers, the CPUs and C4IX's tasks, the breakpoints, and memory
  (`$sp`, a symbol, an address; a user address through the stopped task's
  page table). With several CPUs (`?cpus=N`, and `?parallel`, each on a
  worker of its own) all stop together, the panel shows the one that
  stopped, and a click on another CPU shows that one's registers,
  backtrace and line (`thread N`).
- A box for gdb's commands, as c4dbg reads them, and what they print.

`?debug=ws` gives the page's machine to c4dbg or VS Code instead of the
panel: the page's server (serve.mjs, `/dbg`, libjs/wsdbg.mjs) opens a
port on 127.0.0.1 of its host for it, `&dbgport=N` or any, and the bar
says which. Attach as to cli.js's `--debug PORT`, on the server's host:

    node tools/c4dbg.mjs --port PORT --image src/c4bb/images/c4ix32.c4r

(`--image`, since the page booted its image by URL), or VS Code's
`attach` with that port. One client at a time; when it goes, its
breakpoints go and the machine runs on, as with cli.js. A static host
(GitHub Pages) has no `/dbg`, and the bar says so.

The programs' images are fetched from the disk as a stop needs them
(`/bin/ls` is `c4ix-ls.c4r`), the sources from the page's server by the
paths the maps give. Serve the page from the tree (`node libjs/serve.mjs
PORT`) and open it over https, through the proxy: a plain http address
on another host is no secure context, and the page's worker does not
run there.

### VS Code

`tools/c4dbg-dap.mjs` is a Debug Adapter Protocol server: VS Code's own
debugger, with breakpoints in the editor, the call stack, the CPUs as
threads, the registers, the disassembly view and the memory view. VS
Code finds it through a small extension, `tools/vscode-c4dbg`, which
names the `c4` debug type. Link that folder into the extensions folder
of the VS Code that has the tree open, then reload the window:

    ln -s "$PWD/tools/vscode-c4dbg" ~/.vscode-server/extensions/c4dbg    # Remote-SSH
    ln -s "$PWD/tools/vscode-c4dbg" ~/.vscode/extensions/c4dbg           # a local VS Code
    ln -s "$PWD/tools/vscode-c4dbg" ~/.local/share/code-server/extensions/c4dbg   # code-server

A link, not a copy: the extension loads the adapter from the tree. Then
`.vscode/launch.json` (the extension's snippets make these):

    {
      "version": "0.2.0",
      "configurations": [
        { "type": "c4", "request": "launch", "name": "factorial on libjs",
          "program": ".dbg/fact32.c4r", "engine": "libjs", "root": "${workspaceFolder}" },
        { "type": "c4", "request": "launch", "name": "C4IX on c4pc-host",
          "program": "src/c4bb/images/c4ix32.c4r", "engine": "c4pc-host", "mmu": true,
          "mem": 64, "hz": 100, "disk": "src/c4bb/images/disk", "input": "ls /\n",
          "root": "${workspaceFolder}" },
        { "type": "c4", "request": "attach", "name": "attach to port 4444",
          "port": 4444, "root": "${workspaceFolder}" }
      ]
    }

- `launch` starts the engine (`libjs` or `c4pc-host`) with `--debug 0
  --debug-wait`: `program` the image (`-g` for lines), and `args`, `mmu`,
  `mem`, `cpus`, `hz`, `disk` as the engine's flags; `input` is its
  stdin; `stopOnEntry` stops before the first instruction. Its output is
  the Debug Console's.
- `attach` connects to a machine already listening: `cli.js` or
  `c4pc-host --debug PORT`, or c4pc.elf's COM2 as QEMU's TCP port (the
  bare PC, above). Attaching stops it, as gdb's attach does; disconnecting
  detaches, and the machine runs on with nothing set.
- `root` is the tree the images' maps name their sources from (the
  workspace folder); `image` the image to read symbols from, if not the
  one booted; `sysroot` C4IX's programs (the image's folder's `disk/`).
- The Debug Console takes c4dbg's commands (`bt`, `info tasks`, `x/8x
  $sp`, `watch counter`); a watch or a hover, an expression (`$sp`, a
  symbol, a number). A frame's scopes are its arguments (as `bt` shows
  them) and, for the innermost, the registers.
- A breakpoint in a C4IX program not yet running waits for it (hollow in
  the editor), and is set when the program starts.

### Time while stopped

A stopped machine's clocks stand still, as if no time had passed: when it
goes on, its time goes on from where it stood.

- The cycle clock (TIME, `/proc/uptime`, timers) stands still by itself.
- The real-time clocks leave the pauses out: wall-clock TIME (c4pc-host
  with `--net`), RTC_MS, the PIT's next tick, the display's TICKS, the
  sound's clock. A PIT due in 4 ms when the machine stopped is due 4 ms
  after it goes on, not at once.
- The pacing (cli.js, `--net` or `-i`) counts a stop as time parked, so a
  paced machine does not run fast after it to catch up.
- Not the network: the peers keep their own clocks, and a long stop may
  time out a TCP connection to the outside, or a lease.

A step runs with the clocks still stopped, so a PIT tick does not come in
the middle of one.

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

**Watchpoints look on the slow paths.** A byte a 4 KB page of physical
memory says a page is watched for writes, another for reads. Every way
memory changes that is already slow looks there: the machine's slow
loads and stores, the kernel's through the user window, the MMU's, the
block opcodes, the devices' DMA, the accelerators' kit, the atomics on
threads. The debug loops send a watched page's loads and stores the slow
way instead of doing them inline, and the MMU keeps a watched frame out of
its arrays, so the user loops do too. With no watchpoint each of those
paths costs one test of a null pointer more. A watched access is noted
with the value before it, and the CPU stops at its next look, after the
instruction: one byte more each look (`wst`, which a catch sets too). The
debug loops also keep the ring at each fetch: a pc that is not the last
instruction's next is a transfer.

**Time while stopped.** Each machine keeps one count of paused real
milliseconds (`Devices.pause`, devices.js; `guest_pause`, dev.c). The
server starts a pause when the machine stops (or waits for its client
before it starts) and ends it when it goes on. The real-time clocks read
the platform's clock less that count, `hostNow` and `guest_now_ms`, which
stand still at the pause's start while one is on.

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
| `qSupported`, `QStartNoAckMode` | as gdb's; `qSupported` is a client beginning: what one before it set goes |
| `qfThreadInfo`, `qsThreadInfo`, `qC`, `Hg N` | the CPUs, the current one, choose one |
| `qC4.Info` | `engine:libjs|c4pc;word:4|8;cpus:N;mmu:0|1;loops:0|1;` |
| `qC4.Regs` | the names, in `g`'s order: `pc,sp,bp,a,mode,cpu,cycle,traph,interval,ptbr,udir,task` |
| `qC4.Cpus` | each CPU's state: `run`, `wait` (parked in CWAI), `sleep`, `halt`, `off`, `busy` (did not park) |
| `qC4.Image` | `path:HEX;code:ADDR;data:ADDR;` of the booted image |
| `g`, `p N`, `P N=V` | registers, each a word low byte first (cycle 8 bytes) |
| `m A,N`, `M A,N:HEX` | physical memory |
| `qC4.Vm:DIR,A,N` | memory through a page directory, `--` a byte not there |
| `qC4.Break:A[;cpu=N;mode=N;bpmin=X;ignore=N;temp=1;space=1;task=N]` | a breakpoint's id; space 1 a task's virtual address |
| `qC4.Delete:ID`, `qC4.Breaks` | delete (a breakpoint or a watchpoint); list `id,addr,hits;...` |
| `Z0,A,K`, `z0,A,K` | gdb's breakpoints, no conditions |
| `qC4.Watch:A,N,w|r|a[;cpu=N;task=N;ignore=N;log=1]` | a watchpoint's id, on N bytes of physical memory |
| `qC4.Watches` | `id,addr,len,w|r|a,hits;...` |
| `Z2`/`Z3`/`Z4,A,N`, `z2`... | gdb's write, read and access watchpoints |
| `qC4.Phys:DIR,A` | a virtual address's physical one through a page directory, `E01` if not there |
| `qC4.Catch:NAME,...`, `qC4.Catches` | the catches (`wild,guard,tlev,rom,dbg`); `qSupported` sets the first four |
| `qC4.Ring`, `qC4.RingOn:0|1` | the current CPU's ring, `from,to;...` newest first; keep the ring with nothing set |
| `qC4.TaskAt:CUR,OFF` | where the running task's id is (the word pointing at it, as the CPU sees it, and the id's offset) |
| `c`, `s`, `vCont;c`, `vCont;s` | continue (the answer is the next stop), one instruction |
| `D`, `k` | detach (breakpoints go, the machine runs on), kill |

A stop is `T05thread:N;reason:bp|step;id:ID;cycle:C;`, `T02...reason:pause`
for ^C, `W00` the machine ended with that status. A watchpoint's adds
`addr:A;len:N;acc:w|r;wpc:PC;old:HEX;new:HEX;how:HEX;` (the writer's pc;
the bytes, low first; what wrote, hex text, if not an instruction); a
catch's `reason:catch;catch:NAME;addr:A;wpc:PC;`. A tracepoint's hit,
while the machine runs, is an `Oc4log;id:..;cpu:..;task:..;cycle:..;pc:..;`
packet with the watchpoint's fields and `bt:RET,...;`.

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
- `test-dbg-watch`: watchpoints, catches, tracepoints and the ring
  (`src/tests/dbgwatch.c`): a global written by a store, memcpy and
  read(), each writer named; a store to the ROM and DBG caught; five hits
  logged by a tracepoint and by a watchpoint; a wild jump, a TLEV wedge
  and the boot stack's guard caught, `info ring` back to the cause. Then
  C4IX: a kernel word's one writer, and crc32's buffer read by the CRC
  accelerator and written by the kernel's read through the user window.
  On both engines, the transcripts the same.
- `test-dbg-time`: time while stopped (`src/tests/dbgtime.c`): stopped
  5 s at a breakpoint, a bare program's RTC_MS moves on less than 100 ms
  and the PIT then ticks every 10 ms; C4IX on the real clock (`--net`)
  reads /proc/uptime less than 100 ms apart across a 5 s stop, and a 4 s
  wait after it (`top -b -n 2 -d 2`) takes 4 real seconds, less only
  what the machine was behind the real clock before the stop (a start
  slowed by a busy host, which libjs's pacing makes up; a wait before the
  stop lets it make up most of that first). On both engines.
- `test-dbg-bare` (needs KVM): the bare PC. test-dbg-c4ix's session on
  c4pc-host and on c4pc.elf in QEMU, its debugger on COM2 as a TCP port;
  at the end a stop in the kernel, a watchpoint there on its `sched_wake`,
  which the scheduler writes on the way back to cat, `bt` and `stepi`
  there, and the machine off. Both on the machine's own clock, the
  transcripts the same.
- `test-dbg-page` (a browser): the page's panel. C4IX booted with
  `?debug`; the line of ls's `main` clicked in its source (a breakpoint
  that waits for ls), then `ls /` at the shell: the stop in ls's task, the
  backtrace, the registers, the line marked; Next, the breakpoint clicked
  away, Continue (ls's listing), Pause. Over CDP in a tab of the user's
  Chrome (`CDP_URL`), the page served on `DBG_PAGE_PORT` through the https
  proxy, where that Chrome is signed in. Then the same on two CPUs on
  threads (`?cpus=2&parallel`): the stop on the CPU that ran ls, named; a
  click on the other CPU and back; ls finishing. Then `?debug=ws`: no
  panel, the bar giving the port; c4dbg attached there sets a breakpoint
  that waits for ls, `ls /` typed in the page stops it, `bt`; c4dbg
  leaves, and ls finishes. Screenshots in `.dbg/page/`.
- `test-dbg-dap`: the adapter, spoken to as VS Code speaks it, against
  `src/tests/factorial.c` on both engines: initialize, launch, a line and
  a function breakpoint, configurationDone and the stop; threads,
  stackTrace, scopes, variables (the registers, a frame's argument);
  next, stepIn, stepOut; disassemble and readMemory; the Debug Console's
  `bt` and a watch; continue to the function breakpoint, the breakpoints
  cleared, and continue to the end: exited, terminated, the program's
  output. Then C4IX on c4pc-host: a breakpoint in ls's `main` before ls
  runs, not verified until the shell starts ls (a breakpoint event), the
  stop in ls's task, `info tasks`.
- `test-svar`: the variables. factorial.c's by name, kind, place and
  type at 32 and 64 bits; `-g0` has no trailer and the `-g` image is the
  `-g0` one with it; srcmap-link.sh's objects linked by c4rlink, with
  `--no-gc` exactly their SVAR moved, and as it links by default only the
  live functions', at the functions its map names. test-dbg-cli
  (`info args`, `info locals`, `print n`) and test-dbg-dap (Arguments
  and Locals by name, a watch on a parameter, ls's `argc` and `argv` in
  its own task) read them too.
