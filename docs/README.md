# docs/

The design docs, trackers and histories behind the projects in [src/](../src/README.md).
Most readers want a project's own README first; the doc it links is the
detail behind it. Each doc is one of three kinds:

- **Reference**: how something works. Kept current.
- **Tracker**: a checkbox plan. A box is ticked only on green evidence. Open boxes are real.
- **History**: what happened, kept for the reasoning. It is not a description of the code today.

## Start here

| Doc | Kind | What it is |
|---|---|---|
| [internals.md](internals.md) | reference | How c4m, C4KE and C4IX work inside: traps, the cycle interrupt, custom opcodes, protected mode, the `.c4r` format, and how c4lm stalled |
| [MILESTONES.md](MILESTONES.md) | history | What was built, in order, per component |
| [windows.md](windows.md) | reference | Building and running the whole suite natively on Windows, under MSYS2 |

## Machines

| Doc | Kind | What it is |
|---|---|---|
| [quake-performance.md](quake-performance.md) | results | What each compiler and interpreter change gained Quake, by instructions and by the wall |
| [duke3d-port.md](duke3d-port.md) | design, results | Duke Nukem 3D's port: which source and why, the plan, what happened, and its speed work (2026-11-10 to 17) |
| [sw-port.md](sw-port.md) | design, results | Shadow Warrior's port, the way Duke's was done, and why Blood went its own way (c4cxx) |
| [accel.md](accel.md) | reference, results | Accelerators: a game's heaviest loops run by the host in the game's own JavaScript (`games/NAME/c4/accel.mjs`), loaded by libjs behind INFO's `C4I_ACCEL`; the games' (Duke's, Quake's, ROTT's, Doom's, Wolf3D's, Tyrian's, Super Blit Kart's and the Build games' after them), their menu switches, what they do to the frame rates; and C4IX's own (`src/c4ix/accel.mjs`: libarc's CRC-32 and inflater) |
| [framebench.md](framebench.md) | reference, results | `tools/framebench.mjs`: the games' frame rates, lows and instructions a frame; where the heavy frames go; hand-written code against a drawing opcode; input lag |
| [fused-opcodes.md](fused-opcodes.md) | reference | The ten fused opcodes (79–88), which host runs which, and `-mfuse` |
| [c4-16bit.md](c4-16bit.md) | reference | Opcodes 90–94: 16-bit loads and stores, a logical shift right and an unsigned byte load, in place of c4lc's and c4fc's helpers (2026-11-13) |
| [c4-32bit-access.md](c4-32bit-access.md) | reference | Opcodes 95–98: 4-byte loads and a store and a 4-byte sign extension (`LW LWU SW SXW`) for plan-lp64's `int` at a 64-bit word; on every machine, not yet emitted (2026-12-28) |
| [c4mpg-design.md](c4mpg-design.md) | tracker | c4mpg, the memory-protection guard (M4 and M6 open) |
| [oisc4-design.md](oisc4-design.md) | reference | oisc4, the one-instruction computer |
| [c4bb-design.md](c4bb-design.md) | reference | c4bb: memory map, devices, microcode, traps, firmware, the board |
| [c4bb-storage.md](c4bb-storage.md) | tracker (done) | Drives, the BIOS, media, the climb, and which rung may use which opcodes |
| [c4bb-uart-block.md](c4bb-uart-block.md) | reference | The UART block write |
| [c4bb-port.md](c4bb-port.md) | history | 2026-08-26: porting the c4m and c4mp opcode changes to the breadboard |
| [libjs-design.md](libjs-design.md) | tracker | libjs, c4m in JavaScript (a performance pass and a media panel open) |
| [c4pc.md](c4pc.md) | reference | c4pc: libjs's engine in C on a bare PC and on Linux, byte for byte as libjs: the MMU, several processors, the display, sound, disks, CDs, the ISO, the DOS loader, the speeds. The rest of C4PC is in its own section below |
| [c4or1k-design.md](c4or1k-design.md) | reference | c4or1k, jor1k ported to C, M0–M18 |
| [c4gpu-design.md](c4gpu-design.md) | investigation | A GPU-hosted VM: design and predictions only, no code |
| [c4gpu-bench-prompt.md](c4gpu-bench-prompt.md) | investigation | The benchmark brief that goes with it |

## C4PC and the hypervisor

| Doc | Kind | What it is |
|---|---|---|
| [c4pc-64.md](c4pc-64.md) | tracker, reference | The 64-bit machine (`C4PC_W64`, c4pc-host64w, c4pcw64.elf) and the 64-bit C4IX on it |
| [c4pc-hypervisor.md](c4pc-hypervisor.md) | reference | c4pc as a hypervisor: VM 0 and its guests, the machine manager's commands, `vm` and Machines, both words at once, Linux on OpenRISC, sparse images, and the hypervisor in the browser |
| [c4pc-network.md](c4pc-network.md) | design, reference | The network: the card, the switch, C4IX's TCP/IP and sockets, the router and NAT, bridged guests, named networks, FTP, the card under load, long round trips, and trying it from the ISO |
| [c4pc-hvweb.md](c4pc-hvweb.md) | reference | hvweb: the hypervisor in a browser on the LAN, behind a password: its login, the guests' screens, the admin pages, nginx in front |
| [c4ix-install.md](c4ix-install.md) | reference | The installer (`c4si`): C4IX or the hypervisor from the ISO onto a PC's disk, with GRUB, and the boot menu it writes |
| [c4ix-pi.md](c4ix-pi.md) | reference | C4IX headless on a Raspberry Pi, on c4pc-host-pi, bridged onto the LAN |

## Testing

| Doc | Kind | What it is |
|---|---|---|
| [testing.md](testing.md) | reference | `make check` and `make check-full`: one verdict on a tree, what makes it fail, the tiers, and how a test is added |

## Operating systems

| Doc | Kind | What it is |
|---|---|---|
| [task-memory.md](task-memory.md) | reference | What a C4KE task owns, and who gives it back |
| [c4ix-design.md](c4ix-design.md) | reference | C4IX: why it exists, its modules, syscalls and milestones |
| [c4ix-desktop.md](c4ix-desktop.md) | tracker (done) | The C4IX desktop on libjs |
| [c4ix-cpu.md](c4ix-cpu.md) | tracker (done) | Where C4IX's cycles go: the profiler, CPU accounting, the idle task, and the eleven steps that made it cheaper |
| [c4ix-wolf3d.md](c4ix-wolf3d.md) | design | Wolfenstein 3D on C4IX's whole display (a Terminal window with `--window`): Wolf4SDL by c4lc, the shareware zip unpacked at first run, 8-bit frames through `GUI_BLIT8`, sound through libjs's sound card, and how fast |
| [c4ix-smp.md](c4ix-smp.md) | tracker (done) | Multiprocessing: libjs running several CPUs (simulated, and on workers sharing memory with `Atomics`), a CPU-local window for shared libraries' data, and C4IX on them under one kernel lock (S1–S4) |
| [c4ix-mmu.md](c4ix-mmu.md) | reference, results | C4IX's MMU in libjs (`?mmu=1`): paged virtual memory, a space per task, swap, and what it costs |
| [c4ix-users.md](c4ix-users.md) | tracker, reference | Real users (plan U): each task's user and group ids, libc's setuid family, permissions, the kernel's boundary, su, doas and logins |
| [c4ix-files.md](c4ix-files.md) | reference | C4IX's Unix file features: symbolic links, file times, modes and owners, descriptors and the `*at` calls, `/dev`, FIFOs, pipes, socket pairs, locks, `/proc/N` |
| [c4ix-ext2.md](c4ix-ext2.md) | reference | C4IX on a disk: block devices, ext2 in the kernel, devices as files, modes, the system installed on a disk, files mapped into memory |
| [c4ix-lfs.md](c4ix-lfs.md) | reference | 64-bit file positions: files past 2 and 4 GB on a 32-bit C4IX |
| [c4ix-ssh.md](c4ix-ssh.md) | tracker, reference | SSH into C4IX: Dropbear, `sshd`, host keys, logins by password and key, scp, port forwarding, sftp |
| [c4ix-tls.md](c4ix-tls.md) | tracker, reference | TLS: BearSSL and libtls, the CA roots, the date and random numbers under them, `/bin/fetch` |
| [c4ix-packages.md](c4ix-packages.md) | reference | C4IX's packages: what one is, how the build makes them, the `pkg` command and its repositories, the kernel as a package |
| [c4ix-metrics.md](c4ix-metrics.md) | reference | c4exporter: a C4IX machine's numbers for Prometheus |
| [codeengine.md](codeengine.md) | reference | The code engine: the Code Explorer's data in a database behind a JSON API, served by C4IX machines on the hypervisor |
| [c4ix-threads.md](c4ix-threads.md) | design, reference | threads: tasks in one program's memory (SYS_THREAD), a futex, TLS, libc4ix's uthread_*, umutex_*, ucond_* and pthread.h |
| [c4ix-terminal.md](c4ix-terminal.md) | reference | C4IX's three terminal emulators (the page's pane, the desktop's Terminal, the c4pc console): the escape sequences and keys they share, the `c4ix` terminfo entry, `TERM`, the console's size, and test-vt |
| [c4ix-i386-port.md](c4ix-i386-port.md) | investigation | C4IX on a real PC (2026-11-21): a native host that runs C4IX unchanged, a native kernel built by gcc, and translated images compared; milestones, testing in DOSBox and QEMU, x86-64, and a Linux-like layout for the kernel source |
| [c4-explorer.md](c4-explorer.md) | tracker | Source maps in C4R (S0–S3 built), Code Explorer (C source beside the VM code it became), windowed programs on the C4IX desktop with the IDE as one, and Wolfenstein 3D as an optional repository |
| [debugger.md](debugger.md) | reference | The debugger in the engines (libjs and c4pc): breakpoints by line or address, stepping, backtraces, registers and memory, C4IX's tasks and shared libraries under its MMU, tools/c4dbg.mjs, and its wire (gdb's framing) |
| [busybox-port.md](busybox-port.md) | tracker | Busybox compiled by c4lc for C4IX: the measured compiler, kernel and libc gaps, and the order of work |
| [c4dos-design.md](c4dos-design.md) | reference | C4DOS: the trap-free DOS, its API table and floppies |
| [c4dos-net.md](c4dos-net.md) | reference | C4DOS's network (C4DOS 1.1): NET.SYS, the programs in `\NET`, grin's windows, where the card and address come from, rates and tests |
| [grin.md](grin.md) | reference | grin, C4DOS's graphical shell in the manner of Windows 3.1: how it is built and works, G0–G7 as built, the games' groups since (2026-11-19 and 20: five groups, game windows with the game's menu bar, the Uploads on B:), and G8 (a system monitor) and G9 (two games at once) planned |
| [grin-plan.md](grin-plan.md) | history | The plan grin was built from, with each milestone's results and measurements |
| [c4dos-ladder.md](c4dos-ladder.md) | reference | The Build Ladder on the page (`?system=c4dos-ladder`): C4DOS builds and boots C4KE, C4KE builds C4IX and boots it with `kboot`, games at each rung, in one session; what each step costs |
| [climbing-the-ladder.md](climbing-the-ladder.md) | reference | The ladder by hand on the breadboard: C4DOS → C4KE → C4IX, each built by the one before |
| [ladder-plan.md](ladder-plan.md) | history | The completed plan for the ladder: the DOS → C4KE hand-over and C4IX built in the machine |
| [dos-rung-fixes.md](dos-rung-fixes.md) | history | The fixes the DOS rung needed on the board |
| [compiler-on-the-board.md](compiler-on-the-board.md) | tracker (done) | Compiling C4KE on the breadboard: c4cc32 against c4fc |

## Compilers and languages

| Doc | Kind | What it is |
|---|---|---|
| [c4sp-design.md](c4sp-design.md) | reference | c4sp, the Lisp: cells, the collector, the CEK evaluator |
| [c4lc-design.md](c4lc-design.md) | reference | c4lc, the C compiler in that Lisp, and how images are built (§13) |
| [c4sc-design.md](c4sc-design.md) | tracker (done) | c4sc: c4lc's Lisp compiled to C, and since 2026-11-17 the host's c4lc (`c4sc-host`, `c4sc-host32`, `C4LC=interp`) |
| [link-fold.md](link-fold.md) | reference | c4rlink keeps one copy of the helpers c4lc puts in every object: how, what must still match, and what it saves per image |
| [c4-float.md](c4-float.md) | tracker (done) | `float` and `double`: softfp (F1), c4lc (F2), the FPU opcode (F3), libc's printf, strtod and math.h (F4), the Calculator (F5), soft against hard (F6) |
| [compiler-speed.md](compiler-speed.md) | tracker | Making the C4IX build fast. Tracks 0 and A1 are mostly done; track A2 (a hand port of c4lc to C) was retired on 2026-08-26, answered by c4fc |
| [gcc-port.md](gcc-port.md) | investigation | Whether porting an old gcc beats growing c4lc (2026-10-24) |
| [inline-small-functions.md](inline-small-functions.md) | tracker | `-minline` in c4lc and c4fc (I6, the fixed point after inlining, is open) |
| [c4th-design.md](c4th-design.md) | reference | c4th, Forth-2012 CORE, and its B-stages |
| [c4th-selfhost.md](c4th-selfhost.md) | tracker (done) | c4th's self-hosting fixed point |
| [c4fc-design.md](c4fc-design.md) | reference | c4fc, the C99 compiler in Forth, and its DSL |
| [c4cxx-plan.md](c4cxx-plan.md) | tracker | c4cxx, the C++-subset front end for Blood: its subset, milestones, and what is built |
| [c4tui-design.md](c4tui-design.md) | reference | c4tui, the character-cell UI library |

## History only

| Doc | What it is |
|---|---|
| [next-session.md](next-session.md) | What was open on 2026-09-06 |
| [DOCS-PLAN.md](DOCS-PLAN.md) | The documentation pass of 2026-09-26 to 10-24, for `pm-investigation` (superseded) |
| [ports-feasibility.md](ports-feasibility.md) | What the compilers needed for the ports after Wolfenstein 3D |
| [FULL_STACK_ACHIEVEMENT.md](FULL_STACK_ACHIEVEMENT.md) | An early essay. Several of its claims are inaccurate; use MILESTONES.md instead |
