# The projects

Every project in the tree, grouped by what it is. For each: what it does, why
it exists, how to build and test it, how it behaves on a lesser host, and
where its own README and design doc are. The top-level
[README](../README.md) has the overview. Each linked README has the detail.

- [Machines](#machines): [c4m](#c4m-and-its-loaders), [c4mpg](#c4mpg), [c4mp](#c4mp), [oisc4](#oisc4), [c4bb](#c4bb), [libjs](#libjs), [c4pc](#c4pc), [c4or1k](#c4or1k)
- [Operating systems](#operating-systems): [C4KE](#c4ke), [C4IX](#c4ix), [C4DOS](#c4dos)
- [Toolchain](#toolchain): [c4cc and `.c4r`](#c4cc-and-the-c4r-format), [cpp](#cpp), [c4sp and c4lc](#c4sp-and-c4lc), [c4sc](#c4sc), [c4fp](#c4fp), [c4th](#c4th), [c4fc](#c4fc), [c4cxx](#c4cxx)
- [Libraries and programs](#libraries-and-programs): [c4sh](#c4sh), [c4tui](#c4tui), [grin and winkit](#grin-and-winkit), [games](#games), [ports](#ports), [third_party](#third_party), [packages](#packages), [include/](#include), [tests and benchmarks](#tests-and-benchmarks)
- [Shelved](#shelved): [c4lm](#c4lm), [c4gpu](#c4gpu)
- [Who compiles whom](#who-compiles-whom)


## Machines

### c4m and its loaders

**Files:** [`c4m.c`](../c4m.c), [`c4m_float.c`](../c4m_float.c), [`load-c4r.c`](../load-c4r.c), [`c4l.c`](../c4l.c).

`c4m.c` is c4 plus traps, a cycle interrupt, custom opcodes, protected mode,
function pointers, `switch`, multi-file loading and library opcodes. It is
written in the c4 subset, so unmodified c4 can run it:

	$ ./c4 c4m.c load-c4r.c -- src/tests/hello.c4r
	yello

Compiled natively (`gcc -O2 -o c4m c4m.c`), the same source runs much faster
and picks up signals, floats and a real clock. What it adds over c4:

| Area | Additions |
|---|---|
| Compiler | Reads several `.c` files as one program (the last definition wins). `&func` gives a function's address, and any `int *` can be called (`JSRI`/`JSRS`). `switch`/`case`/`break` compile to a jump table (`JMPA`). `static`, `extern` and `__attribute__((…))` are accepted. |
| Traps | `install_trap_handler()` runs C code on an unknown opcode, a cycle interrupt, a signal, a segfault, or a protected-mode violation. The handler receives `mode, a, bp, sp, returnpc` as parameters. **Assigning to them changes where execution resumes**, which is all a task switch needs. |
| Cycle interrupt | `__c4_configure(CONF_CYCLE_INTERRUPT_INTERVAL, n)` gives preemption. `CONF_TRAP_RESTORES_INTERVAL` keeps the interrupt masked for the whole handler. |
| Custom opcodes | `__c4_opcode(args…, OP)` executes any opcode number. Unknown ones trap, so an OS can define its own system calls as opcodes. |
| Protected mode | I/O opcodes executed in user mode trap to the kernel. |
| Library opcodes | `putchar`, `puts`, `memcpy`, `realloc`, `stacktrace`. |
| Introspection | `__c4_info()` returns capability bits (plain c4 underneath, high-resolution timer, signals, float, protected mode, trap handler installed). `__c4_cycles()`, `__time()` and `__opcode("NAME")` are also available. |
| Other | `__c4_jmp`, `__c4_adjust`, and `__c4_invoke` (function pointers on a VM with none, by rewriting a stub). Fused `LDL`/`STL`/`POPA`. `FLT` (binary32 float, native builds only). |

**One source, two arms.** Plain c4 skips `#` lines but compiles everything
between them. c4m.c puts its fallbacks in an `#if C4_ONLY` arm, so plain c4
compiles the fallbacks. A real preprocessor takes the `#else` arm and binds the
host's clock, signals and `memcpy` instead. Programs check `__c4_info()`'s bits
before relying on a feature: C4KE, for example, turns protected mode on only
when `C4I_PROT` is set.

- `c4m_float.c` is the native-only handler for the `FLT` opcode. Under plain
  c4, `FLT` traps as an illegal opcode, so a guest can emulate floats itself.
- `load-c4r.c` loads and runs a [`.c4r`](c4cc/README.md) image under c4m:
  `./c4m load-c4r.c -- prog.c4r`. C4KE includes it as its program loader.
- `c4l.c` is a `.c4r` loader for **plain** c4: `./c4 c4l.c prog.c4r`. It
  refuses an image that needs an opcode past c4's `EXIT` and names the
  instruction.

**Build:** `make c4m`, or `make c4m32` for the 32-bit build the breadboard is
checked against.

**Test:** `make test-c4m-mem` (the same program under c4m and under plain c4)
and `make test-c4l` (where plain c4's ability stops). Both are part of
`make test`.

**Hosts:**

- A native build has a real clock, signals and `FLT`.
- Under plain c4, the clock is `/proc/uptime`. C4IX and C4KE have one, and
  so do c4bb and libjs. There are no signals, and `memcpy` is written in C.
- **Time on Windows.** A plain c4 built with MSVC or MinGW has no
  `/proc/uptime`. Under it, c4m prints `c4m: unable to open uptime file` once,
  and `__time()` returns 0 from then on. C4KE then hangs at boot measuring
  its instructions a second, unless it is started with `-m` (skip the
  measurement) or `-c N` (a fixed cycle interval). MSYS2's own gcc builds on
  the Cygwin runtime, which has the file ([docs/windows.md](../docs/windows.md)).
  A natively compiled c4m has a real clock (`clock_gettime`, or
  `timespec_get` under MSVC): on Windows, build c4m natively.

**Docs:** [docs/internals.md](../docs/internals.md) Part 3,
[docs/fused-opcodes.md](../docs/fused-opcodes.md).

### c4mpg

**Files:** [`c4mpg.c`](../c4mpg.c).

A marked fork of `c4m.c` that checks every load, store and syscall buffer
against a region table, and raises `TRAP_MPG_VIOLATION` on a miss. It is a
fork rather than an `#ifdef` because plain c4 reads `c4m.c` as source and
compiles both arms of every `#if`. [`src/tests/mpg/check-fork.sh`](tests/mpg/check-fork.sh)
strips the `//>>> c4mpg` blocks and requires the rest to match `c4m.c` byte
for byte. It costs about 1.23× over c4m on innerbench.

**Build:** `make c4mpg`, `make c4mpg32`.

**Test:** `make test-mpg`.

**Docs:** [docs/c4mpg-design.md](../docs/c4mpg-design.md). Per-task regions in
C4KE are not built yet.

### c4mp

**Folder:** [c4mp/](c4mp/).

"C4 MultiProcessor": a c4m-compatible VM with no compiler. It only loads
`.c4r` images. Because it is compiled by c4lc rather than read by plain c4,
it is free to use structs and a preprocessor. It has:

- a deterministic simulated SMP round robin
- atomics and park/wake opcodes
- all ten fused opcodes, and the CISC array opcodes `LXI`/`SXI`
- a raw terminal

It runs c4or1k about 18–20% faster than c4m does. It builds two ways: natively
as `./c4mp`, and as `c4mp.c4r`, which c4m can host.

**Build:** `make c4mp`, `make c4mp.c4r`.

**Test:** `make test-c4mp`.

### oisc4

**Folder:** [oisc4/](oisc4/).

A one-instruction computer: `add [src], literal, [dst]` with sign flags. It
translates any `.c4r` onto that instruction and runs it bit-identically to
c4m. The self-hosted c4 and the c4sp Lisp both run inside it. A c4lc-built
oisc4 runs nested under c4m, under plain c4, and under itself.

**Build:** `make oisc4`.

**Test:** `make test-oisc4`, `make test-oisc4-nested`.

**Docs:** [docs/oisc4-design.md](../docs/oisc4-design.md).

### c4bb

**Folder:** [c4bb/](c4bb/).

The c4m VM rebuilt as a microcoded 32-bit breadboard computer, in the spirit
of Ben Eater's. The microcode ([`hw/microcode.uc`](c4bb/hw/microcode.uc))
defines the CPU one bus transfer at a time. A JavaScript simulator runs it,
checked instruction for instruction against native `c4m32`, and the browser
draws the board lit by the signals.

Boot firmware in guest code ([`fw/`](c4bb/fw/)) provides malloc and printf.
The board boots C4DOS, C4KE and C4IX, with drives, a keyboard and preemption.
It is the machine the ladder climbs on.

**Build:** `make c4bb-32bit c4bb-images`.

**Run:** `make serve-c4bb`, then open http://localhost:8471/src/c4bb/web/index.html.
For a headless run, use `node src/c4bb/sim/cli.js`.

**Test:** `make test-c4bb` and its `test-c4bb-*` siblings.

**Docs:** [docs/c4bb-design.md](../docs/c4bb-design.md).

### libjs

**Folder:** [../libjs/](../libjs/).

c4m as a direct JavaScript interpreter: a single switch over an
`Int32Array`, at 106–190M instructions per second in Node. It boots the
32-bit C4DOS, C4KE and C4IX images in Node (`libjs/cli.js`) or in a browser
Web Worker. The page has a terminal, a display that the guest draws into
through [`guest/gui.h`](../libjs/guest/gui.h), and a sound card. C4IX's
windowed desktop runs on that display. It reuses c4bb's memory, devices and
loader.

It has C4IX's MMU (`--mmu`; on by default on the page), and several CPUs
taking turns or each on a thread of its own (`--cpus N`, `--parallel`). It
is the oracle c4pc is held to, byte for byte.

It runs the C4 Hypervisor as c4pc does: the page's **C4PC hypervisor**
system (`?system=hv`) or `cli.js --hv`. VM 0 is the control C4IX, with `vm`,
`vmd` and Machines, and each guest is a machine on a thread of its own. The
PC's disk is the browser's storage. Its network is c4pc's: the same card,
learning switch, networks and router (NAT, DNS, forwards, `vm network`),
with a relay as the way out, a WebSocket to a websockproxy (`?relay=URL`,
`cli.js --net relay:URL`). The page's own C4IX has a card on the relay too.

**Run:** `make c4bb-images serve-libjs`, then open http://localhost:8472/libjs/web/.

**Test:** `make test-libjs`, and `make test-libjs-web` in a real browser over
CDP.

**Docs:** [docs/libjs-design.md](../docs/libjs-design.md).

### c4pc

**Folder:** [c4pc/](c4pc/).

libjs's engine in C, for a PC with no operating system under it,
followed function by function: the interpreter, the MMU, several CPUs (on
the PC's own processors), the devices, the heap, the formatter and the FPU.
C4IX's images run on it unchanged.

- `c4pc.elf` is a multiboot kernel for an i386 PC (GRUB, QEMU, Bochs), and
  `c4pc64.elf` the same 32-bit machine for x86-64.
- `c4pcw64.elf` is the 64-bit machine, for the 64-bit C4IX. Its hypervisor
  runs 32-bit and 64-bit guests side by side.
- `c4pc-host` and `c4pc-host64w` are the engine as a Linux program with
  libjs/cli.js's flags, at about twice libjs's speed. `c4pc-host-pi` is the
  same for a Raspberry Pi.
- `C4PC.COM` boots `c4pc.elf` from DOS, for DOSBox and DOSBox-X.
- `c4pc.iso` is the boot disc: GRUB for BIOS and UEFI, C4IX's 32-bit and
  64-bit systems, the installer, and the hypervisor.

On the PC it drives IDE, SATA, virtio and Hyper-V disks, an e1000, 21140 or
Hyper-V network card, the framebuffer and mouse, and a Sound Blaster 16,
HD Audio or AudioPCI. With `--hv` it is a hypervisor: VM 0 is a control
C4IX, and it runs guests (C4IX, C4KE, C4DOS, or Linux on OpenRISC) with
their own disks, screens and processors, on a switch behind a NAT router or
bridged onto the LAN. That is the hypervisor libjs runs too, with the PC's
parts (its cards, bridging onto a real LAN, hvweb, both words at once) c4pc's
own. hvweb serves it to a browser. It has run under QEMU,
VirtualBox, VMware, Hyper-V, Bochs and DOSBox-X; no real PC has been tried
yet.

**Build:** `make c4pc-host c4pc.elf c4pcw64.elf C4PC.COM .c4pc/disk.tar`,
`make c4pc.iso`.

**Test:** `make test-c4pc`: C4IX byte for byte against libjs on c4pc-host
and in QEMU, without an MMU and with one. Then the `test-c4pc-*`,
`test-c4ix-*` and `test-pkg-*` targets
([c4pc/tests/README.md](c4pc/tests/README.md)).

**Docs:** [c4pc/README.md](c4pc/README.md), [docs/c4pc.md](../docs/c4pc.md),
[docs/c4pc-64.md](../docs/c4pc-64.md),
[docs/c4pc-hypervisor.md](../docs/c4pc-hypervisor.md),
[docs/c4pc-network.md](../docs/c4pc-network.md),
[docs/c4pc-hvweb.md](../docs/c4pc-hvweb.md), and the study behind it,
[docs/c4ix-i386-port.md](../docs/c4ix-i386-port.md).

### c4or1k

**Folder:** [c4or1k/](c4or1k/).

An OpenRISC (OR1000) emulator ported from jor1k to the C dialect c4lc
compiles. It has 9p root, UARTs, ethernet with a synthetic LAN, and an FPU,
and it boots an unmodified Linux kernel to a shell.

It runs hosted under c4m or c4mp. It also builds natively with gcc, and
there is a JIT build that emits c4m bytecode. Its own boot targets take the
kernel and filesystem from a separate jorconsole checkout next to this repo.

c4pc compiles it in as the hypervisor's Linux guest (`vm create NAME 64 0
linux-openrisc1000`), with a kernel and gcc built from named sources
([c4pc/or1k/](c4pc/or1k/README.md)).

**Build:** `make c4or1k.c4r` or `make c4or1k-native`.

**Run:** the `c4or1k-boot*` targets.

**Docs:** [docs/c4or1k-design.md](../docs/c4or1k-design.md).


## Operating systems

### C4KE

**Folder:** [c4ke/](c4ke/).

The C4 Kernel Experiment, and the original project: "an exploration in
over-extending minimalism". It is a preemptive multitasking kernel written in
plain c4. c4m's cycle interrupt and unknown-opcode traps enter the kernel.
The kernel switches tasks by assigning another task's registers to the trap
handler's own parameters.

It comes with init, a service manager, a RAM filesystem, IPC, a mailbox,
[c4sh](#c4sh), and a userland of `.c4r` programs including a line editor and
the toolchain. `c4ke.c` must still compile without a preprocessor, because
innerbench compiles it from source inside a nested c4m.

**Run:** `make run` (native c4m) or `make run-c4` (unmodified c4 → c4m).

**Test:** `make test`, plus `test-c4ke-ramfs`, `test-task-mem`, `test-link`
and `test-b4ke`.

**Docs:** [docs/internals.md](../docs/internals.md) Parts 4 and 7,
[docs/task-memory.md](../docs/task-memory.md).

### C4IX

**Folder:** [c4ix/](c4ix/).

A Unix-like second-generation OS, written in c4lc's C (structs, typedef) as
seventeen modules linked by c4rlink. System calls own all I/O through
protected-mode traps. It is 32-bit on libjs and c4bb, and 32-bit or 64-bit on
c4pc and native c4m.

It has users and permissions, paged memory with protection (an MMU), several
CPUs and threads, `fork`, `mmap`, signals, ptys, ext2 on disks, symbolic
links, FIFOs and locks, and a TCP/IP network with BSD sockets. Busybox's
tools, Dropbear's SSH and SFTP, `doas`, HTTPS (BearSSL), FTP, `pkg` for
packages, and an installer (`c4si`) that puts it on a disk run on it.

A compatibility layer runs C4KE's binaries unmodified. On the libjs display it
has an NT-style desktop: windows, a taskbar with a Go menu, Terminals, Files,
Text Editor, an IDE, Calculator, System Monitor, Settings, Run... and the
games. Compilers run inside it (`cc` is c4lc,
compiled), and it rebuilds itself from the repo its disk unpacks at `/usr`
(`b4ke -C /usr`, into `/build`).

**Run:** `make run-c4ix`, or `make run-c4ix-c4` under unmodified c4 → c4m.

**Test:** `make test-c4ix`, `test-c4ix-c4ke`, `test-c4ix-rebuild`, and the
`test-c4ix-*` targets on c4pc ([c4pc/tests/README.md](c4pc/tests/README.md)).

**Docs:** [docs/internals.md](../docs/internals.md) Part 10,
[docs/c4ix-design.md](../docs/c4ix-design.md),
[docs/c4ix-desktop.md](../docs/c4ix-desktop.md), and the
[docs index](../docs/README.md) for the rest (users, files, ext2, SSH, TLS,
packages, the installer).

### C4DOS

**Folder:** [c4dos/](c4dos/).

A single-tasking, trap-free DOS: `CONFIG.SYS`, `AUTOEXEC.BAT`, an `A:\>` prompt,
a RAM disk and transient programs. It uses nothing beyond c4's own opcodes,
so its clockless build runs under plain c4 through `c4l.c`. It is the
ladder's first rung.

Its floppies rebuild its own compiler, compile C4KE from source, and hand
over to it with `dosload`. Since 1.1 it has a network: NET.SYS, with PING,
FETCH (over HTTPS too), FTP, FTPD and the rest
([docs/c4dos-net.md](../docs/c4dos-net.md)). grin, its graphical shell, runs
on it.

**Run:**

- `make run-c4dos`
- `make run-c4dos-c4` (plain c4)
- `make run-c4dos-bb` (breadboard)
- `make run-c4dos-build` (C4DOS builds C4KE)

**Test:** `make test-c4dos`, `test-cpp`, `test-dosload`. The slow ones are
`test-ladder` and `test-c4dos-c4ix32`.

**Docs:** [docs/c4dos-design.md](../docs/c4dos-design.md),
[docs/climbing-the-ladder.md](../docs/climbing-the-ladder.md).


## Toolchain

### c4cc and the `.c4r` format

**Folder:** [c4cc/](c4cc/).

c4cc is c4's front end with a pluggable back end. It adds `for`, `continue`,
`switch`, variadics, `static`/`extern` and constructor attributes. It writes
**`.c4r`**, a relocatable image with code, data, a patch table, symbols, and
constructor and destructor lists. The patch table is what lets a kernel load
an image anywhere without guessing, and what lets `c4rlink` link objects
(`.c4o`) and archives (`.c4l`).

The companion tools live in [c4ke/bin/](c4ke/bin/) and run both natively and
inside the OSes:

- `c4rlink`: the linker
- `c4rstrip`: the same program under another name
- `c4rdump`: dumps an image

c4cc has no preprocessor: builds run `gcc -E` or [cpp](#cpp) first. It is
fast, compiling C4KE in about 124M instructions.

**Build:** `make c4cc`, `make c4cc32`, `make c4cc.c4r`.

### cpp

**File:** [`c4dos/cpp.c`](c4dos/cpp.c).

A C preprocessor written in c4, byte-for-byte with `gcc -E` on this tree. It
is the toolchain's preprocessor inside C4DOS and C4KE.

**Build:** `make cpp` (native), `make cpp.c4r`.

**Test:** `make test-cpp`.

### c4sp and c4lc

**Folder:** [c4sp/](c4sp/).

**c4sp** is a Lisp written in c4. It has a mark-and-sweep collector, a CEK
evaluator with `call/cc`, and binary32 floats.

**c4lc** is an optimizing C compiler written in that Lisp. It supports
structs, typedef, its own preprocessor, separate compilation, tree passes and
a peephole optimizer, and it has flags for the fused and CISC opcodes and for
inlining. It has the integer types, `long long`, and `float` and `double`, in
software or, with `-mfpu`, as the FPU opcode
([docs/c4-float.md](../docs/c4-float.md)). Its images are 18–27%
smaller than c4cc's.

c4lc compiles C4IX, C4DOS, grin, the games, c4mp, c4or1k, c4tui and the
32-bit c4th. The
standard way to build an image is per-module `c4lc -c` into `.c4o` units,
then `c4rlink` (`-s` to strip).

**Build:** `make c4sp`.

**Test:** `make test-c4sp`, `make test-c4lc`.

**Docs:** [docs/c4sp-design.md](../docs/c4sp-design.md),
[docs/c4lc-design.md](../docs/c4lc-design.md).

### c4sc

**Folder:** [c4sc/](c4sc/).

Transliterates c4lc's Lisp into C over c4sp's runtime, giving "c4lc,
compiled". This cut the in-machine C4IX build on the breadboard from about
30 minutes to about 4.6. Inside C4IX it is `/bin/c4sc`, which the
BUILD.B4K files and `cc` run.

On the host it is `c4sc-host` and `c4sc-host32`, the c4lc the Makefile's
builds run (`$(call lc64)`, `$(call lc32)`, `tools/c4lc.sh`). `C4LC=interp`
runs the Lisp instead. Tests that hold c4lc to its goldens still run the
Lisp.

**Build:** `make c4sc-host c4sc-host32 c4sc.c4r`.

**Test:** `make test-c4sc`.

**Docs:** [docs/c4sc-design.md](../docs/c4sc-design.md).

### c4fp

**Folder:** [c4fp/](c4fp/).

IEEE binary32 and binary64 in software, correctly rounded, written in the C
c4lc compiles. It is what c4lc's `float` and `double` compile to: c4lc
splices the helpers a unit calls into that unit (`p:fpsrc`, generated from
`softfp.c` by `mkfpsrc.py`).

**Test:** `make test-c4fp`.

**Docs:** [docs/c4-float.md](../docs/c4-float.md).

### c4th

**Folder:** [c4th/](c4th/).

Forth-2012 CORE with indirect threading. Its Forth library adds an assembler,
a peephole optimizer, a native back end, a `.c4r` metacompiler, and a
self-hosting Forth compiler that reaches a fixed point.

**Build:** `make c4th`.

**Test:** `make test-c4th`.

**Docs:** [docs/c4th-design.md](../docs/c4th-design.md),
[docs/c4th-selfhost.md](../docs/c4th-selfhost.md).

### c4fc

**Folder:** [c4fc/](c4fc/).

A C99 compiler written in Forth as a table-driven DSL on c4th. Its output is
byte-identical to c4lc's. It exists so that every system that runs c4th has
a C compiler that doesn't need Lisp.

**Test:** `make test-c4fc`.

**Docs:** [docs/c4fc-design.md](../docs/c4fc-design.md).

### c4cxx

**Folder:** [c4cxx/](c4cxx/).

A translator from a C++ subset to C, whose output c4lc compiles. It exists for
Blood, whose game code is Watcom C++ written as "C with classes". It is plain
C, built by gcc on the host (`make c4cxx`).

**Docs:** [c4cxx/README.md](c4cxx/README.md),
[docs/c4cxx-plan.md](../docs/c4cxx-plan.md).


## Libraries and programs

### c4sh

**Folder:** [c4sh/](c4sh/).

C4KE's shell. It has builtins, `&` background jobs, quoting, and
non-blocking input.

### c4tui

**Folder:** [c4tui/](c4tui/).

A character-cell UI library in strict c4, with damage tracking and one write
per frame.

**Test:** `make test-c4tui`.

**Docs:** [docs/c4tui-design.md](../docs/c4tui-design.md).

### grin and winkit

**Folders:** [grin/](grin/), [winkit/](winkit/).

grin is C4DOS's graphical shell in the manner of Windows 3.1. It has
Program Manager with its groups (the games among them), File Manager, a DOS
Prompt, Control Panel, Notepad, Calculator and Clock. It is a C4DOS program
built by c4lc at 32 bits with the bare libc, and the page's C4DOS disk boots
into it. winkit is the window kit it shares with C4IX's desktop.

**Build:** `make grin-objs grin-apps` (part of `make c4bb-images`).

**Test:** `make test-grin`.

**Docs:** [docs/grin.md](../docs/grin.md).

### games

**Folder:** [../games/](../games/README.md).

Fourteen games and PDCurses, each an optional submodule: its own repository
with c4's port on top. They are Wolfenstein 3D, Doom, OpenTyrian, Rise of
the Triad, Quake, Duke Nukem 3D, Shadow Warrior, Blood, Super Blit Kart,
Frotz with Zork, Open Adventure, Simon Tatham's Puzzles, the Ace of Penguins
and the BSD games. c4lc compiles them at 32 bits. They run in C4IX (the Go
menu's Games, or a shell), under C4DOS (grin's game groups) and on the bare
machine, on libjs and on c4pc. The action games take the whole display. Nine
ship accelerators (`c4/accel.mjs`, docs/accel.md), which c4pc has in C
([c4pc/games/](c4pc/games/README.md)).

**Build:** `git submodule update --init --checkout games/NAME`,
`make NAME-data`, then `make c4bb-images`.

**Test:** `make test-NAME`.

**Docs:** [games/README.md](../games/README.md),
[docs/c4ix-wolf3d.md](../docs/c4ix-wolf3d.md), [docs/accel.md](../docs/accel.md).

### ports

**Folder:** [../ports/](../ports/README.md).

Programs and libraries from elsewhere that C4IX runs as its own, built by
c4lc against C4IX's libc. Each, like a game, is an optional submodule: a fork
of its upstream with c4's port on a branch `c4`. They are btop, GNU nano,
vim, neatvi, Midnight Commander, NetSurf (the web browser), pdpmake, and the
libraries under them: ncurses, glib, PCRE2, zlib and libcurl.

### third_party

**Folder:** [../third_party/](../third_party/).

Upstream sources vendored with C4IX's changes: Busybox, Dropbear, OpenSSH's
sftp-server, OpenDoas, BearSSL, and the CA certificates. Most have a
`README.c4` that says what was changed for C4IX.

### packages

**Folder:** [../pkgs/](../pkgs/README.md).

How the games and ports are cut into C4IX's packages (`make c4ix-pkgs`,
`tools/mkpkg.py`), which `pkg` installs, upgrades and reverts
([docs/c4ix-packages.md](../docs/c4ix-packages.md)).

### include

**Folder:** [../include/](../include/).

The headers every build shares:

- libc shims
- VM detection (`c4.h`, `c4m.h`)
- `u0.h`, the C4KE user runtime, and `u0lite.h` for programs that must also
  run on C4DOS
- the C4DOS, breadboard and mailbox APIs

### Tests and benchmarks

**Folders:** [tests/](tests/), [bench/](bench/).

`src/tests` holds the VM corpus. Every machine (c4bb, oisc4, c4mp, libjs) is
checked against it for identical output. It also holds the
compiler-in-the-machine tests, c4lc's tests, the linker tests, a raycaster,
and a Mandelbrot. `src/bench` has `bench`, `benchtop` and `innerbench`
(nested c4m instances, one of them compiling C4KE from source).


## Shelved

### c4lm

**Folder:** [c4lm/](c4lm/).

An early attempt at multitasking under plain c4, without c4m. It could not
switch tasks more than twice. The diagnosis became `c4l.c`'s invoke stub.

### c4gpu

[docs/c4gpu-design.md](../docs/c4gpu-design.md): an investigation into
running many VMs as GPU lanes. There is no code.


## Who compiles whom

- **c4** (unmodified) interprets **c4m.c**, which runs everything below.
- **c4cc** builds C4KE (after `gcc -E`), its userland, c4sh, `c4th.c4r`,
  `cpp.c4r`, and `c4cc.c4r`. `c4cc32` builds the 32-bit userland.
- **c4lc** builds C4IX, C4DOS, grin, the games, `c4sp.c4r`, c4th32, c4tui,
  c4mp, c4or1k and oisc4's self-hosted image. On the host it runs compiled
  (`c4sc-host`, `c4sc-host32`), or on **c4sp** with `C4LC=interp`.
- **c4sp + c4sc** turn c4lc into C, which builds `c4sc-host` and
  `c4sc-host32` for the host and `c4sc.c4r` for the fast in-machine C4IX
  build.
- **c4rlink** links C4IX, `libc4ix.c4l`, c4sc, c4mp, c4or1k and the desktop.
- **c4th** hosts **c4fc**, which can compile c4th itself, C4KE, C4DOS and
  C4IX modules.
- **c4cxx** turns Blood's C++ into C for c4lc.
- **gcc** builds the host programs, and **c4pc**: its kernels, c4pc-host and
  the DOS loader.
- **The ladder:**
  1. **C4DOS**, using `cpp.c4r` and `c4cc.c4r`, builds **C4KE**, then hands
     over with `dosload`.
  2. **C4KE**, using `tar`, `b4ke`, `c4sc.c4r` and `c4rlink`, builds **C4IX**.
