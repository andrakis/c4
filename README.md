c4, over-extended
=================

[c4](https://github.com/rswier/c4) is "C in four functions": a self-hosting
C subset compiler and VM in about 500 lines. It was an exercise in minimalism.

This fork is an exercise in over-extending it. Starting from a VM that
unmodified c4 can still run, it has grown a whole stack: compilers, virtual
machines, several operating systems, and a great deal of software written for
them or ported to them. The systems run in a browser, on a bare PC or a virtual
machine, under a hypervisor of their own, and as a Linux program. Each OS on
the ladder can build the next from source.

[`c4.c`](c4.c) itself is kept as upstream wrote it. The only changes are a
portability shim and a little more `-d` debug output.

**[Try it in your browser](https://andrakis.github.io/c4/libjs/web/).** The page boots C4IX's desktop on
[libjs](libjs/). Its System menu also has C4KE, C4DOS with grin, and the
shareware episodes of Wolfenstein 3D, Doom and Rise of the Triad.
[`?cpus=4&parallel`](https://andrakis.github.io/c4/libjs/web/?cpus=4&parallel) gives C4IX four processors,
each on a thread of its own. The [Code Explorer](https://andrakis.github.io/c4/libjs/web/explore.html) takes the
images apart, instruction by instruction and line by line.


One stack, many systems
-----------------------

Everything is built from the same few pieces, and every system runs on every
machine that runs the pieces:

	   compilers   c4cc · c4lc (Lisp, and compiled: c4sc) · c4fc (Forth) · cpp · c4cxx (C++ to C)
	                │ write
	   images      .c4r: relocatable code for the c4 machine, linked by c4rlink
	                │ run on
	   machines    c4m (native, or under unmodified c4) · libjs (JavaScript) · c4pc (bare PC, Linux)
	               c4bb (microcoded breadboard) · c4mp (SMP) · oisc4 (one instruction)
	                │ boot
	   systems     C4IX (Unix-like) · C4DOS (single task, grin's windows) · C4KE (multitasking kernel)

- **One instruction set.** The c4 machine is c4's VM, extended by
  [c4m](c4m.c) with traps, a cycle interrupt, custom opcodes, protected mode
  and function pointers. Every machine below runs the same images, and is held
  to the others byte for byte.
- **One set of compilers.** [c4lc](src/c4sp/) is an optimizing C compiler
  written in a Lisp written in c4, and [c4sc](src/c4sc/) is the same compiler
  turned into C. [c4fc](src/c4fc/) is a C99 compiler written in Forth whose
  output is byte-identical to c4lc's. They build the systems, the libraries and
  the ported software, on the host and inside the systems.
- **One set of systems.** C4IX, C4DOS and C4KE run unchanged on libjs, on
  c4pc, on native c4m and on the breadboard. C4IX and C4KE build in 32-bit
  and 64-bit versions, and C4DOS has a 64-bit build too.

[src/README.md](src/README.md) describes every project, and who compiles whom.


Where the systems run
---------------------

There are three platforms:

| Platform | What it is | Where |
|---|---|---|
| [libjs](libjs/) | The c4 machine in JavaScript, in a Web Worker or in Node (`libjs/cli.js`): a terminal, a display, a sound card, a network card, an MMU and several CPUs, and the C4 Hypervisor | Any modern browser, Node |
| [C4PC](src/c4pc/) | The same engine in C, booted on a PC with nothing under it (`c4pc.elf`, `c4pc64.elf`, `c4pcw64.elf`, the `c4pc.iso` disc). It drives the PC's processors, disks, network card, screen and sound | A PC or a virtual machine |
| [c4pc-host](src/c4pc/host.c) | C4PC's engine as a Linux program with libjs's flags, so the two can be held to each other | Linux, and a Raspberry Pi (`c4pc-host-pi`) |

They are joined by native `c4m` (and `c4m` under unmodified c4, slowly) and by
the [breadboard](src/c4bb/), a microcoded CPU simulated and drawn in the
browser.

### 32 and 64 bits, and both at once

The c4 machine's word is 32 bits on libjs and the breadboard, and 32 or 64
bits on c4pc and native c4m. C4IX is compiled at both words, with its kernel,
libraries, programs, desktop and compilers. The games stay 32-bit. `c4pcw64.elf`
carries both engines, so its hypervisor runs 32-bit and 64-bit machines side by
side: the 64-bit control C4IX can start C4DOS with grin and the games beside a
64-bit C4IX ([docs/c4pc-64.md](docs/c4pc-64.md),
[docs/c4pc-hypervisor.md](docs/c4pc-hypervisor.md#two-words-plan-mixedword-2026-12-26)).

### The C4 Hypervisor

The hypervisor runs several c4 machines at once, on both platforms: on C4PC,
and on libjs in a browser or under Node. On both, VM 0 is a control C4IX.
From its desktop's **Machines** window, or the `vm` command, it makes guests
and gives them memory, CPUs, sparse disk images and a network. It starts
them, stops them and pauses them. It watches their screens in Machines, and
attaches to one to give it the screen and keyboard. A guest may be C4IX (its
desktop or text console), C4KE or C4DOS, or Linux on an emulated OpenRISC
1000. `vmd` starts the guests that autostart. The same commands, the same
networks and the same Machines window work on both platforms.

- **On C4PC**, it starts from the disc's "C4PC hypervisor" entries, or from
  a disk the installer put it on. VM 0 has all of the PC's devices. Guests
  may be 32-bit or 64-bit side by side (on `c4pcw64.elf`), may have PC
  processors to themselves, and may use CDs. [hvweb](docs/c4pc-hvweb.md),
  which is C4PC's alone, serves it to a browser on the LAN, behind a
  password: the guests' screens, their keys and mouse, and the `vm`
  commands.
- **On libjs**, it is the page's **C4PC hypervisor** system (System menu,
  or `?system=hv`; the page must be cross-origin isolated), or
  `node libjs/cli.js --hv` under Node. Each guest is a libjs machine on a
  thread of its own, and a guest of several CPUs has a thread for each. The
  PC's disk is the browser's own storage (8 GB, sparse), where `/vm` is
  kept. Guests are 32-bit: a 64-bit machine would run on libjs, but much
  slower, so it is not offered. Their systems come from the page's own
  images. Guests' CDs and swap images are not there yet.

[docs/c4pc-hypervisor.md](docs/c4pc-hypervisor.md) has both, "In the
browser" for libjs's.

### Networking

Every c4 machine has a network card, plugged into a switch. libjs and C4PC
have the same network: a learning switch, its networks (nat, which has
machines' way out, and up to six more of `vm network`'s, NAT or
host-only), and below them a router. The router gives the machines NAT,
DNS and port forwards (`vm forward`), as a home router does, and every
machine has its address on its network. What differs is the way out:

- **On C4PC** the router has one address on the PC's LAN, by DHCP, through
  the PC's own card: an Intel e1000, a DEC 21140, or Hyper-V's synthetic
  adapter. A machine may instead be bridged onto the LAN, with its own MAC
  and an address from the LAN's DHCP server.
- **On libjs** the way out is a relay: a WebSocket to a
  [websockproxy](https://github.com/benjamincburns/websockproxy), which
  carries Ethernet frames and leases an address by DHCP, as jor1k's network
  did. The page has a default relay, and `?relay=URL` chooses another. A
  machine set to `lan` goes on the relay with an address of its own. Under
  Node, `cli.js --net relay:URL` does the same. The page's C4IX outside the
  hypervisor has a card on the relay too.

Bridging onto a real LAN, and the PC's network cards, are C4PC's alone.

C4IX has TCP/IP and BSD sockets, and on them
`ping`, `nc`, `wget` and the rest of Busybox's network tools, an HTTP server,
FTP, SSH and SFTP (Dropbear), HTTPS (BearSSL), NTP, and `pkg`, which fetches
packages from a repository. C4DOS has a network too (NET.SYS)
([docs/c4pc-network.md](docs/c4pc-network.md),
[docs/c4ix-ssh.md](docs/c4ix-ssh.md), [docs/c4dos-net.md](docs/c4dos-net.md)).

### Real hardware

C4PC is written for real PCs: it boots from GRUB (BIOS or UEFI), finds the
processors through ACPI, and drives IDE and SATA disks, common network and
sound cards, and the framebuffer. It has only been tested on different
virtual machine hosts so far: QEMU (with KVM and without), VirtualBox, VMware,
Hyper-V (Generation 1 and 2), Bochs, and DOSBox-X through its DOS loader. A
report from a real PC would be welcome. c4pc-host does run on real hardware:
Linux PCs, and a Raspberry Pi on a LAN ([docs/c4ix-pi.md](docs/c4ix-pi.md)).

The disc's installer, `c4si`, puts C4IX (32-bit or 64-bit) or the hypervisor
onto a disk, with GRUB, so that it boots with no CD
([docs/c4ix-install.md](docs/c4ix-install.md)).


The software
------------

Much has been written for these systems, and much has been ported to them:

- **C4IX** is a Unix-like system: users and permissions, an MMU, several
  CPUs and threads, `fork`, `mmap`, ptys, ext2 disks, symbolic links, FIFOs,
  and a shell. It has a windowed desktop with a taskbar, Terminals, Files, a
  Text Editor, an IDE, a System Monitor and Machines. Its compilers run inside
  it, and it rebuilds itself from source.
- **C4DOS** has grin, a graphical shell in the manner of Windows 3.1, on the
  window kit it shares with C4IX's desktop. **C4KE** has a shell, a RAM
  filesystem, IPC and its own userland.
- **Ported to C4IX:** Busybox (with ash), Dropbear, OpenSSH's sftp-server,
  OpenDoas, BearSSL, and from [ports/](ports/README.md) vim, nano, neatvi,
  Midnight Commander, btop, pdpmake, and NetSurf, a web browser, with ncurses,
  glib, PCRE2, zlib and libcurl under them. `configure` scripts run on C4IX.
- **Games** ([games/](games/README.md)): Wolfenstein 3D, Doom, Rise of the
  Triad, Quake, Duke Nukem 3D, Shadow Warrior, Blood, OpenTyrian, Super Blit
  Kart, Frotz with Zork, Open Adventure, Simon Tatham's Puzzles, the Ace of
  Penguins and the BSD games. c4lc compiles them all. They run in C4IX's
  desktop, under grin, and on the bare machine, in the browser and on a PC.
- **Packages:** `pkg` installs, upgrades and reverts C4IX's packages, the
  kernel among them, from signed repositories
  ([docs/c4ix-packages.md](docs/c4ix-packages.md)).
- **Languages:** a Lisp ([c4sp](src/c4sp/)) and a Forth ([c4th](src/c4th/)),
  each with a C compiler written in it, and an OpenRISC emulator
  ([c4or1k](src/c4or1k/)) that boots Linux.


The ladder
----------

On the breadboard, one power-on can climb from a DOS to a Unix-like OS, each
system compiled by the one before it:

1. C4DOS boots and rebuilds its own compiler to a fixed point.
2. It then compiles C4KE from source and hands its RAM disk to that kernel
   with `dosload`.
3. C4KE unpacks C4IX's source, compiles its modules, links them, and boots
   it.

See [docs/climbing-the-ladder.md](docs/climbing-the-ladder.md). On libjs's page
the whole climb runs in one session, games at every rung:
`?system=c4dos-ladder` ([docs/c4dos-ladder.md](docs/c4dos-ladder.md)).


c4m, and lesser hosts
---------------------

[`c4m.c`](c4m.c) ("C4 Multiload") is c4's compiler and VM plus the machinery
an operating system needs. **It is written in the c4 subset, so any unmodified
c4 can compile and run it:**

	$ ./c4 c4m.c load-c4r.c -- src/tests/hello.c4r
	yello

Every layer asks what it is running on, then uses a slower fallback or says
plainly what it can't do. Under plain c4 there are no signals or floats, and
the clock is `/proc/uptime`. [`c4l.c`](c4l.c) loads images under plain c4 and
names the instruction an image needs that c4 lacks. C4DOS's clockless build
runs even there. [src/README.md](src/README.md#c4m-and-its-loaders) lists
what c4m adds and how each host behaves, and
[docs/internals.md](docs/internals.md) explains how it works.


Components
----------

**Machines**

- [c4m](c4m.c): the extended interpreter above, with its loaders [`load-c4r.c`](load-c4r.c) and [`c4l.c`](c4l.c).
- [c4mpg](src/README.md#c4mpg): c4m with a memory-protection guard on every load, store and buffer.
- [c4mp](src/c4mp/): a multiprocessor c4m-compatible VM (SMP, atomics, fused opcodes) with no built-in compiler.
- [oisc4](src/oisc4/): the whole VM reduced to one instruction. Runs `.c4r` images bit-identically to c4m.
- [c4bb](src/c4bb/): c4m as a microcoded 32-bit breadboard computer, simulated and drawn in the browser.
- [libjs](libjs/): c4m as a direct JavaScript interpreter in a Web Worker or Node, with a display, sound, an MMU and several CPUs, and the C4 Hypervisor with its switch, router and relay.
- [c4pc](src/c4pc/): libjs's engine in C, on a bare PC (32-bit, x86-64, and the 64-bit machine) and on Linux (`c4pc-host`), with the C4 Hypervisor, its network (the router on the PC's LAN, bridging, the PC's cards), and the boot disc.
- [c4or1k](src/c4or1k/): an OpenRISC emulator (a jor1k port) compiled by c4lc. Boots Linux, and is the hypervisor's Linux guest.

**Operating systems**

- [C4KE](src/c4ke/): the C4 Kernel Experiment. A preemptive multitasking kernel written in plain c4, with a shell, ramfs, IPC and a mailbox.
- [C4IX](src/c4ix/): a Unix-like second OS, at 32 and 64 bits: users, an MMU, SMP, threads, ext2, a network, SSH and packages. It runs C4KE's programs unmodified and has a windowed desktop.
- [C4DOS](src/c4dos/): a single-tasking DOS that needs no traps at all, and so runs even under plain c4. It is the ladder's first rung. Since 1.1 it has a network: NET.SYS, with PING, FETCH, FTP, FTPD and the rest ([docs/c4dos-net.md](docs/c4dos-net.md)).

**Toolchain**

- [c4cc](src/c4cc/): a C compiler to the relocatable [`.c4r`](src/c4cc/README.md) format, plus `c4rlink`, `c4rstrip` and `c4rdump`.
- [cpp](src/c4dos/): a C preprocessor in c4, byte-for-byte with `gcc -E` on this tree.
- [c4sp and c4lc](src/c4sp/): a Lisp written in c4, and an optimizing C compiler written in that Lisp. c4lc compiles most of the tree's images.
- [c4sc](src/c4sc/): c4lc's Lisp compiled to C, so the compiler runs fast. The host's builds run it (`c4sc-host`, `c4sc-host32`; `C4LC=interp` goes back to the Lisp), and so does C4IX's `cc`.
- [c4fp](src/c4fp/): IEEE `float` and `double` in software, which c4lc's floating point compiles to ([docs/c4-float.md](docs/c4-float.md)).
- [c4th](src/c4th/): Forth-2012 CORE, with a self-hosting metacompiler.
- [c4fc](src/c4fc/): a C99 compiler written in Forth. Its output is byte-identical to c4lc's.
- [c4cxx](src/c4cxx/): a translator from a C++ subset to C, for Blood.

**The hypervisor and its tools**

- [`vm`, `vmd` and Machines](docs/c4pc-hypervisor.md): the control C4IX's command, its daemon and its desktop window for the guests, on C4PC and on libjs.
- [hvweb](docs/c4pc-hvweb.md): C4PC's hypervisor in a browser on the LAN, behind a password.
- [c4si](docs/c4ix-install.md): the installer, from the disc onto a disk: C4IX at either word, or the hypervisor.
- [src/c4pc/or1k](src/c4pc/or1k/README.md): the Linux guest's kernel, gcc and files, built from named sources.

**Libraries and programs**

- [c4sh](src/c4sh/): C4KE's shell.
- [c4tui](src/c4tui/): a character-cell UI library.
- [grin](src/grin/): C4DOS's graphical shell in the manner of Windows 3.1, on the window kit ([src/winkit](src/winkit/)) it shares with C4IX's desktop, with network windows (Network Status, Ping, Download, File Transfer, FTP Server), at 32 bits and 64.
- [games/](games/README.md): the games, each an optional submodule. c4lc compiles them. They run in C4IX's desktop and under C4DOS's grin.
- [ports/](ports/README.md): programs and libraries from elsewhere that C4IX runs as its own, each an optional submodule.
- [third_party/](third_party/): Busybox, Dropbear, OpenSSH's sftp-server, OpenDoas, BearSSL and the CA certificates, with C4IX's changes.
- [pkgs/](pkgs/README.md): how the games and ports are cut into C4IX's packages.
- [include/](include/): the headers every build shares, including `u0.h`, the C4KE user runtime.
- [src/tests](src/tests/) and [src/bench](src/bench/): the test corpus and benchmarks.

**Shelved**

- [c4lm](src/c4lm/): an early microkernel for plain c4. It is on hold; its lesson became `c4l.c`'s invoke stub.
- [docs/c4gpu-design.md](docs/c4gpu-design.md): a GPU-hosted VM. Investigation only, no code.


Quick start
-----------

	make                  # c4, c4m, c4cc, c4rlink, C4KE and its programs, the test corpus
	make run              # C4KE under native c4m; type `help` or `ls`, try `bench`
	make run-c4           # the same kernel under unmodified c4 (slow)
	make test             # the core suite
	make check            # is this tree good: the quick tier, and one verdict (docs/testing.md)
	make check-full       # ... every test; `make suite` is the older list of them
	                      # (over several machines: docs/testing.md, "Several machines")
	                      # (on Windows, under MSYS2: docs/windows.md)

	make run-c4ix         # C4IX's shell
	make run-c4dos        # C4DOS's A:\> prompt
	make run-c4dos-build  # a rung of the ladder: C4DOS builds C4KE from source on its floppy

	make serve-c4bb       # the breadboard: http://localhost:8471/src/c4bb/web/index.html
	make serve-libjs      # libjs and the C4IX desktop: http://localhost:8472/libjs/web/
	                      # (both need `make c4bb-images` first)

	make c4pc.iso         # the PC's boot disc: C4IX at 32 and 64 bits, the hypervisor, the installer
	make test-c4pc        # C4IX on c4pc-host and in QEMU, byte for byte against libjs

Boot `c4pc.iso` in a virtual machine with 2 GB of memory and two or more
processors. [docs/c4pc-network.md, "Trying it"](docs/c4pc-network.md#trying-it-the-iso)
walks through the hypervisor and its network.

Each project's README gives its own targets. The [Makefile](Makefile) has the
rest, with a comment above each rule.


Further reading
---------------

- [src/README.md](src/README.md): every project in more detail, and who compiles whom.
- [src/c4pc/README.md](src/c4pc/README.md): the PC, the hypervisor and its tests.
- [docs/internals.md](docs/internals.md): how c4m, C4KE and C4IX work inside.
- [docs/MILESTONES.md](docs/MILESTONES.md): what was built, in order.
- [docs/README.md](docs/README.md): a map of the design docs, trackers and histories.
