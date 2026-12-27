# c4pc: the c4 machine on a PC

c4pc is libjs's engine in C. It is the interpreter, its traps and system
calls, the MMU, several processors, the devices, the heap, the formatter and
the FPU. It follows the JavaScript function by function, so C4IX's images run
on it unchanged and print what they print on libjs, byte for byte and in the
same cycles. Each C file names the JavaScript it follows.

The same source has several front ends:

| Build | What it is |
|---|---|
| `c4pc.elf` | A multiboot kernel for an i386 PC with nothing under it: GRUB, QEMU's `-kernel`, Bochs |
| `c4pc64.elf` | The same 32-bit machine built for x86-64 (long mode, `pc/boot64.S`): faster where the PC has it |
| `c4pcw64.elf` | The 64-bit machine (`C4PC_W64`: the guest's word is 64 bits) for the 64-bit C4IX. Its hypervisor carries the 32-bit engine too, so 32-bit and 64-bit guests run side by side |
| `c4pc-host`, `c4pc-host64w` | The engine as a Linux program with libjs/cli.js's flags, at 32 and 64 bits, so that one can stand in for the other in a test |
| `c4pc-host-pi` | `c4pc-host` cross-built for the Raspberry Pi 1 and Zero ([pi/](pi/)) |
| `C4PC.COM` | A DOS loader that boots `c4pc.elf` from DOS, for DOSBox and DOSBox-X ([dos/](dos/)) |
| `c4pc.iso` | The boot disc: GRUB (BIOS and UEFI), the kernels, C4IX's 32-bit and 64-bit systems, the installer and the hypervisor's entries |

On a PC, c4pc is the whole operating system under C4IX: it finds the
processors, the memory, the disks, the network card, the display and the sound
card, and gives them to the machine as libjs's devices. With `--hv` it is a
hypervisor ([below](#the-hypervisor)).

[docs/c4pc.md](../../docs/c4pc.md) is the design and its history.
[docs/c4pc-64.md](../../docs/c4pc-64.md) covers the 64-bit machine,
[docs/c4pc-hypervisor.md](../../docs/c4pc-hypervisor.md) the hypervisor,
[docs/c4pc-network.md](../../docs/c4pc-network.md) the network, and
[docs/c4pc-hvweb.md](../../docs/c4pc-hvweb.md) the hypervisor's web pages.


## Where things are

```
src/c4pc/
  c4pc.h clib.h      the machine, and the C library calls it makes
  version.h          c4pc's own version (MAJOR.MINOR.PATCH, by hand)
  engine.c engine-loop.h engops.c
                     the interpreter (libjs/c4m.js, boot.js); a machine's engine as a table
  mmu.c mmu-loop.h   paged memory with protection (libjs/mmu.js), the user-mode loop
  smp.c par.c        several CPUs: taking turns (smp.js), and at once on threads or processors (par.js, ap.js)
  dbg.c              the debugger (libjs/dbg.js and dbg-server.js)
  dev.c              the device registers at 0x100 (src/c4bb/sim/devices.js)
  drive.c inflate.c  drives from tar archives, and the boot disk's gzipped files
  cdrom.c            CD drives and ISO 9660
  heap.c fmt.c fpu.c util.c
                     MALC/FREE (heap.js), PRTF (printf.js), the FPU (fpu.js), the books
  gui.c font.c font.h mkfont.py
                     the display at 0x400 (gui-device.js, display.js), its text from free fonts
  snd.c snd.h opl.c mkopl.py
                     the sound card at 0x480 (snd-device.js, snd-mix.js) and the OPL (opl.js)
  net.c nat.c dhcp.c the network card and switch, the router and its NAT, DHCP's client
  accel.c accel.h cxcrypt.c cxpub.c
                     the accelerators: C4IX's inflater, CRC-32 and crypto (src/c4ix/accel.mjs)
  games/             the games' accelerators, each game's c4/accel.mjs in C
  host.c             c4pc-host: the Linux front end
  disk64.sh          the 64-bit C4IX's disk (make .c4pc/disk64.tar)
  pc/                the bare PC: boot, drivers, the hypervisor, GRUB's menus
  dos/               C4PC.COM, the DOS loader
  or1k/              Linux on OpenRISC as a hypervisor guest: its kernel, gcc and files
  pi/                C4IX on a Raspberry Pi, on c4pc-host-pi
  test-*             the tests (make test-c4pc and the rest) and the helpers they use
  or1k-NOTICE.txt    the licences of what /boot/or1k on the disc holds
```

Each folder has a README of its own: [pc/](pc/README.md), [dos/](dos/README.md),
[games/](games/README.md), [or1k/](or1k/README.md) and [pi/](pi/README.md).


## 32 and 64 bits

The guest's word is fixed when the engine is compiled (c4pc.h's `word`). Without
`C4PC_W64` it is 32 bits, as libjs's is. That machine runs the 32-bit C4IX,
C4KE, C4DOS and the games. With `C4PC_W64` it is 64 bits, as native c4m's is,
and runs the 64-bit C4IX that lc64 builds (kernel, libraries, programs, desktop
and compilers; [disk64.sh](disk64.sh)). The games stay 32-bit.

`c4pcw64.elf` holds both engines. The engine's modules are compiled a second
time at the 32-bit word, with their names made `w32_...` (`C4PC_WSECOND`,
tools/c4pc-w32.sh). The devices, the platform and the hypervisor are one copy
for every machine. A guest gets the engine its kernel image's header asks for.
So under the 64-bit control C4IX, `vm create NAME 0 0 c4dos bits=32` runs C4DOS
with grin and the games beside 64-bit guests
([docs/c4pc-hypervisor.md, "Two words"](../../docs/c4pc-hypervisor.md#two-words-plan-mixedword-2026-12-26)).


## The hypervisor

With `--hv` (GRUB's "C4PC hypervisor" entries), the machine c4pc boots is VM 0,
the control C4IX. It has all the PC's devices, and it makes, starts, stops and
attaches to other machines through a window of registers ([pc/hv.c](pc/hv.c)).
Each guest has its own memory, display, disks, CPUs and network card. It may
run C4IX (desktop or text), C4KE or C4DOS, at either word, or Linux on an
OpenRISC 1000 ([or1k/](or1k/README.md)).

Inside VM 0, the `vm` command and the desktop's **Machines** window manage the
guests: their disks (sparse images), CDs, memory, processors (a guest may have
PC processors to itself), networks, autostart, and a view of each screen.
`vmd` starts the ones that autostart. [hvweb](../c4ix/user/hvweb.c) serves the
same to a browser on the LAN, behind a password: the guests' screens as packed
tiles ([pc/tiles.h](pc/tiles.h)), and keys and mouse back.

Installed onto a disk by C4IX's installer (`c4si`), the hypervisor boots from
that disk with no CD.

libjs runs the same hypervisor (libjs/hv.js), with the same commands, the
same Machines and the same networks, its guests on threads of their own. What
is here alone is the PC's part: its devices and processors, both words at
once, CDs for guests, bridging onto the LAN, and hvweb.


## The network

Every c4 machine has a paravirtual card ([net.c](net.c)): a window of registers,
plugged into the hypervisor's switch. Below the switch, [nat.c](nat.c) is a
router, as a home router or QEMU's slirp is. It has one address on the PC's LAN
(by DHCP, [dhcp.c](dhcp.c)), NAT for TCP, UDP and ping, a DNS forwarder, and
`vm forward` for ports in from outside. A machine can instead be bridged onto
the PC's LAN with its own MAC and address, or put on a named NAT or host-only
network of its own (`vm network`). The PC's own card is driven in
[pc/](pc/README.md): Intel's e1000 family, the DEC 21140/21143, or Hyper-V's
synthetic adapter.

C4IX's own stack sits on that card: TCP, BSD sockets, Busybox's network
applets, Dropbear's SSH and SFTP, FTP, httpd, HTTPS through BearSSL, and `pkg`
fetching packages from a repository.


## Where it runs

c4pc has been run under QEMU (with KVM and without), VirtualBox, VMware,
Hyper-V (Generation 1, and Generation 2 through UEFI), Bochs, and DOSBox-X
through `C4PC.COM`. `c4pc-host` runs on Linux, and on a Raspberry Pi. It is
written for real PCs too: an i486 or later (x86-64 for the 64-bit builds), IDE
or SATA (AHCI) disks, an e1000 or 21140 card, and a Sound Blaster 16, Intel HD
Audio or Ensoniq AudioPCI. So far it has only been tested on virtual machine
hosts.


## Building and testing

```
make c4pc-host c4pc-host64w      # the Linux front ends
make c4pc.elf c4pc64.elf c4pcw64.elf C4PC.COM
make c4bb-images .c4pc/disk64.tar
make c4pc.iso                     # the disc; make c4pc-efi first for its UEFI boot
make test-c4pc                    # C4IX on libjs, c4pc-host and QEMU, byte for byte
```

The other tests are `make test-c4pc-*`, `test-c4ix-*`, `test-pkg-*` and the
rest, each a script here of the same name whose comment says what it checks.
Most need QEMU, and many need KVM. `make check` and `make check-full` run them with the rest of the tree
([docs/testing.md](../../docs/testing.md)).
