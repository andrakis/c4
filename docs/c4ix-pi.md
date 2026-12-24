# C4IX on a Raspberry Pi

C4IX runs headless on an original Raspberry Pi (Model B, 2012: one ARMv6
core at 700 MHz, 256 MB), as a station of the LAN of its own. You log in
to it with `ssh root@ADDRESS` from any machine on the LAN and compile and
run C4 programs at its shell. It starts when the Pi boots.

Branch `c4pc-pi` (helios `~/git/c4-pi`, from c4pc 54790d13), 2026-12-12.

## What runs

```
  the LAN ── Pi's Ethernet (enx...) ── Raspbian
                     │ raw socket (AF_PACKET), promiscuous
                c4pc-host-pi  ── C4IX (c4ix32.c4r), / on root.img (ext2)
                     │  MAC 06:<Pi's bytes 2-5>:01, address by DHCP
                Dropbear on port 22
```

- **`c4pc-host-pi`** is c4pc-host -- libjs's engine in C, with the MMU, a
  network card (net.c) and the crypto accelerators -- built for ARMv6 with
  hard float. Dropbear needs the MMU (it forks for each connection), so
  native c4m, which has none, cannot serve SSH.
- **The network** is `--net lan:IFACE`: an `AF_PACKET` socket on the Pi's
  Ethernet is net.c's "PC card", as the PC's e1000 is in the hypervisor's
  bridged mode (docs/c4pc-network.md). The machine is a station of the
  LAN of its own: its MAC is `06:` and the Pi's MAC bytes 2-5 and its
  `--net-id` (1), so it is the same at every start, and the home router's
  DHCP server gives it an address (dhcp.c asks, under `--net-name`). A
  router reservation for that MAC makes the address fixed; so does
  `ADDR=` in `c4ix-pi.conf`. A BPF filter lets in only broadcasts and
  frames for `06:...`, so the LAN's other traffic never wakes the engine.
  The router of c4pc (nat.c) stays off.
- **Its disk** is `root.img`, an MBR disk with one ext2 partition holding
  the whole of `/`, booted with the kernel's `--root hd0p1`
  (docs/c4ix-install.md). Nothing is unpacked at boot, and every change is
  kept. It is made on the build machine (below) by C4IX's own installer, `c4si`,
  from the 32-bit disk without the graphical games and the desktop; the
  text games (BSD games, frotz, Open Adventure, PDCurses' demos), the
  compilers, the headers and Busybox are all there.
- **sshd** is Dropbear, as everywhere in C4IX (docs/c4ix-ssh.md), turned on
  keys-only (`sshd on -s`) by `c4ix-pi init` on the Pi. The host key is
  made there, at that first boot, from the Pi's `getrandom`.

### The limit

The Pi itself cannot reach C4IX's address: what a raw socket sends goes
out of the card, and never back up the Pi's own IP stack. On the Pi, use
`c4ix-pi console`. Any other machine on the LAN reaches it.

## Setting it up

On the build machine (helios), with the cross compiler (below):

```
make pi-bundle               # .c4pc/c4ix-pi.tgz: c4pc-host-pi, the kernel, root.img, c4ix-pi
scp .c4pc/c4ix-pi.tgz USER@PI:
```

On the Pi:

```
tar -xzf c4ix-pi.tgz            # makes ~/c4ix
cd ~/c4ix
cat ~/.ssh/some_key.pub >> authorized_keys   # the ed25519 keys that may log in
./c4ix-pi init                  # its name, the keys, sshd on -s: a minute
./c4ix-pi setup                 # (sudo) the raw socket, and c4ix.service, enabled
./c4ix-pi start
./c4ix-pi status                # its address
```

Then, from any LAN machine: `ssh root@ADDRESS`.

`init` boots C4IX once with its console fed from a file: it writes
`/etc/hostname`, puts `authorized_keys` into `/root/.ssh/authorized_keys`,
runs `sshd on -s` (which makes the host key and puts `dropbear -p 22 -s`
in `/etc/rc`) and prints the key's fingerprint, then shuts down (the
server would keep it up otherwise). Run it again, while C4IX is stopped,
to change the keys or the name: it writes them again and prints the host
key, which is kept; `sshd on` is not run twice (`.sshd-on` marks it done:
a second would stop the server `/etc/rc` started and start another at
once, and find port 22 still taken). Only ed25519 keys are taken (this
Dropbear has no RSA); a key file with Windows line ends is fine.

`setup` runs `sudo setcap cap_net_raw+ep c4pc-host-pi` and installs
`/etc/systemd/system/c4ix.service` (its user and directory filled in),
enabled.

## The commands

| | |
|---|---|
| `c4ix-pi start` | starts it in the background, in a tmux session of its own (`tmux -L c4ix`); through systemd when the unit is installed |
| `c4ix-pi stop` | its power button (SIGTERM): C4IX shuts down, writes its disk and unmounts it clean; then waits for it, up to 120 s |
| `c4ix-pi console` | its console; Ctrl-b d leaves it running |
| `c4ix-pi status` | running or not, the unit's state, its address (from the DHCP line in `c4ix.log`), the log's last lines |
| `c4ix-pi init` | the first boot (above) |
| `c4ix-pi setup` | the raw socket and the unit (above) |
| `c4ix-pi update FILE.tgz` | a new bundle: c4pc-host-pi, the kernel and the scripts; `root.img` and `authorized_keys` kept |
| `c4ix-pi old` | the kernel before this one again (`c4ix32.c4r.old`), from the next start on |

`reboot` inside C4IX restarts it (c4pc-host ends with status 82, and
`c4ix-pi run` starts it again); `shutdown` inside C4IX stops it. A crash
of c4pc-host-pi starts it again after 5 s.

At the console the shell edits its line as at an ssh login (arrows, Up
and Down, Tab; docs/c4ix-design.md). Ctrl-C there is C4IX's: it drops
the line typed, or stops the program in front. Until 2026-12-14 the
terminal turned it into a SIGINT for c4pc-host-pi itself, which ended
C4IX (and the unit started it again).

`c4ix-pi.conf` (shell lines, beside it) may set:

| | default | |
|---|---|---|
| `IFACE` | the default route's | the Ethernet bridged onto |
| `ADDR` | (DHCP) | `A.B.C.D/N,GW,DNS`: a fixed address |
| `NAME` | `c4pi` | C4IX's hostname, and the name DHCP is asked under |
| `MEM` | `64` | its memory, MB |
| `NETID` | `1` | the last byte of its MAC |

c4pc-host's option, for other uses:

```
c4pc-host --net lan:IFACE[=A.B.C.D/N[,GW[,DNS]]] [--net-id N] [--net-name NAME] ...
```

It needs `CAP_NET_RAW`. Without the interface it says `no interface
IFACE` and ends; without the capability, `no raw socket ... it needs
CAP_NET_RAW`. A card whose receive offload (GRO) merges frames beyond
1514 bytes has them dropped and said once; `ethtool -K IFACE gro off`
cures it (the Pi's smsc95xx has not needed it).

## A new kernel from inside it

`pkg upgrade` puts a new kernel into C4IX's own `/boot` (the package
`kernel-32`; docs/c4ix-packages.md, "The kernel") and asks for a restart.
`reboot` inside C4IX is enough: before each start `c4ix-pi` looks into
`root.img` with `debugfs` (Raspbian's e2fsprogs), and a kernel there that it
has not taken yet becomes `c4ix32.c4r`. The one before it stays as
`c4ix32.c4r.old`, and `c4ix.log` has a line about it. A kernel in `/boot`
that no package put there is left alone: the install that made `root.img`
wrote the one of its day there.

If the new one does not come up, on the Pi:
```
./c4ix-pi stop; ./c4ix-pi old; ./c4ix-pi start
```
The kernel gone back from is not taken out of `/boot` again: the next newer
one is. A kernel that came with `c4ix-pi update` stays until pkg brings
another.

pkg asks for the restart only where `/boot/loader` is, which `c4ix-pi init`
makes. A system set up before 2026-12-17 needs the new `c4ix-pi` script and,
once, `echo c4ix-pi > /boot/loader`.

Before each start the script also takes two lines out of C4IX's
`/etc/rc`, where they are: `mkdir /var/lib` and `ln -s /etc/pkg/records
/var/lib/pkg`. A Pi set up before c4pc 0569da40 (2026-12-17) had them,
for the package records of a `/var` in memory. A kernel since then keeps
the disk's `/var` after boot, where that link would sit in pkg's own
`/var/lib/pkg` (its INDEX). The rest of `/etc/rc` is kept, its mode and
owner too, and `c4ix.log` says so once.

## A new program or library inside it

`c4ix-pi update` replaces what is outside `root.img`. Programs and
libraries are files inside it, and go in over ssh while C4IX runs. A new
shell, for one, needs the libc4ix built with it, so the three go
together -- from the 32-bit build, `src/c4bb/images/disk/c4ix-sh.c4r` and
`src/c4bb/images/build/lib/libc4ix.c4s` and `libc4ix.c4l`:

```
scp -O c4ix-sh.c4r root@ADDRESS:/bin/sh.new
scp -O libc4ix.c4s root@ADDRESS:/lib/libc4ix.c4s
scp -O libc4ix.c4l root@ADDRESS:/usr/lib/libc4ix.c4l
ssh root@ADDRESS 'chmod 755 /bin/sh.new /lib/libc4ix.c4s; mv /bin/sh.new /bin/sh'
```

(`-O`: scp's own protocol, which needs nothing more of C4IX than a
shell; plain `scp` asks for sftp, which C4IX has since S7.) The shell
goes in under another name and is renamed over `/bin/sh` last, so no login
starts a half-copied one; `crc32 FILE` inside C4IX says what arrived.

A kernel from 2026-12-14 on reads a shared library copied over again for
the next program that needs it (loader.c's `shlib_find`); programs already
running keep the code they loaded. An older one gives every program the
code it loaded first until C4IX restarts: a new `/bin/sh` that needs a
function only the new libc4ix has then does not load (the console says
`loader: /bin/sh needs 'uptyattr', which none of its libraries has`, and
each ssh login ends at once, Dropbear's `Child failed`). `c4ix-pi stop;
c4ix-pi start`, or `reboot` at its console, cures that -- the files are
right, and no rollback is needed. A new kernel comes with `c4ix-pi
update`, and takes the restart anyway.

## The cross compiler

The Pi 1 is ARMv6 with VFPv2, which most ARM toolchains no longer target
(Debian's armhf is ARMv7). `make c4pc-host-pi` uses `PI_CC`, by default
`~/opt/pi-cross/cross-pi-gcc-10.2.0-0/bin/arm-linux-gnueabihf-gcc`: the
raspberry-pi-cross-compilers project's "Bullseye GCC 10.2.0 for Raspberry
Pi 1/Zero" (SourceForge,
`raspberry-pi-cross-compilers/Raspberry Pi GCC Cross-Compiler Toolchains/Bullseye/GCC 10.2.0/Raspberry Pi 1, Zero/cross-gcc-10.2.0-pi_0-1.tar.gz`,
221,206,504 bytes, sha256
`8a03d739de1768a0bbc7c71e89636bd36bd588dd92e4dd5399dc06d8a3048267`). It
defaults to `-march=armv6 -mfpu=vfp -mfloat-abi=hard` and has its own
glibc 2.31 sysroot, Raspbian 11's. Unpack it into `~/opt/pi-cross`; it
needs no installing. The program it makes needs glibc 2.17 or later.

On helios the whole of c4pc-host-pi compiles in 16 s. On the Pi itself,
gcc 10.2 takes 20 minutes for the same files.

Porting took two changes, both no-ops on x86:
- the spin locks' `__builtin_ia32_pause()` is `cpu_relax()` (c4pc.h):
  PAUSE on x86, a compiler barrier elsewhere (ARMv6 has no YIELD);
- cdrom.c's port I/O (`inb`, `outsw`, ...) is x86's only; c4pc-host never
  touches ports, and `--cdrom` reads a file.

## A kernel bug it found: two loads at once

The first `--root` system with an `/etc/rc` (and a Pi's is the first to
boot from its disk with sshd on) never came up: init starts `/etc/rc`'s
shell, then the console's, and the console's died at its first call into
libc4ix -- `page fault: jump to 0x03e9f1a0 (shared library code, not
mapped)`. The address is libc4ix's code as memory has it, not as user
mode sees it (0x10000000 up).

The loader's `loader_uva` (loader.c) says whether the image being linked
is a user task's, whose addresses are user ones (`L()`). Its two setters
set it, load, and set it back to 0. init's load is a kernel task's, and
on an ext2 disk it waits for its reads with `sched_yield`, so the others
run in the middle of it; `/etc/rc`'s shell ran a program then, whose spawn
(a system call, which never yields in the middle) set the flag and
cleared it. init's load went on with it cleared, and linked the console's
shell to its libraries' memory addresses. A system unpacked into RAM never
waits in a load, which is why only `--root` showed it. Each setter now
puts back what it found (loader.c, sys.c's `sys_execve`); test-pi boots
root.img with an `/etc/rc` to keep it so.

## The test

`make test-pi` checks what needs no Pi: c4pc-host-pi is ARMv6, the bundle
holds its six files, and `--net lan:` refuses an interface that is not
there and a malformed address; and `root.img` booted by c4pc-host -i on a
pty, as the Pi's terminal is, has a console shell that edits its line
(`con-edit.py`: Left and a letter, Up, Ctrl-C, Tab). `make test-pi PI=USER@PI`
also, on that Pi (set up as above, with this machine's key among the
authorized ones):
- copies the bundle there and `c4ix-pi update`s, then starts C4IX;
- waits for its address (`c4ix-pi status`) to answer ping;
- `ssh root@ADDRESS 'echo hi from $(hostname); exit 3'`: the output and status 3;
- sends a C program over ssh, compiles it there with `cc` and runs it:
  its output and its status 7;
- `scp`s 200 KB there and back: the same bytes, and C4IX's `crc32` agrees;
- `c4ix-pi stop` and `start`: back, with the same host key.

It leaves C4IX running if it was.

## Measured

2026-12-12, the Pi above (Model B rev 1, Raspbian 11, kernel 6.1.21+),
`-m 64 --mmu`, from helios over the LAN:

| | |
|---|---|
| `c4ix-pi start` to the first ssh login | 11.7 s |
| `c4ix-pi stop` (shutdown, disk written) | 5.7 s |
| `c4ix-pi init` (the host key made) | 19 s |
| `ssh root@... 'echo ...'`, the whole login | 2.9-3.5 s |
| ping | 1.4-2.6 ms |
| `cc` of `int main() { return 0; }` | 11 s |
| `cc` of a program that includes `<stdio.h>` | 73-76 s |
| `scp` of 200 KB there and back | 17 s |
| c4pc-host-pi idle (C4IX at its prompt, sshd waiting) | 4% of the CPU, 13-23 MB resident |
| the engine, busy | 7-10 M instructions a second (c4pc-host on helios: about 290 M) |

Compiling is the slow part: c4lc is a C4 program, and the `<stdio.h>`
program's compile is 531 M of its instructions, most of them the header's
declarations, at 6.5-7 M a second. Where the time goes, measured on the
Pi with that compile:
- **The instruction loop** (`mmu_run`): nearly all of it. gprof's 25% for
  `sys()` (the less common opcodes) was its sampling's: a build that timed
  each `sys()` call found 4.4 s of the 82, the timing's own cost included.
  The most of it is `MCMP` (memcmp, c4lc's name lookups): 766,000 calls,
  3.6 s.
- **The compiler's flags** do not buy speed: `-O3` 7.05 M a second
  against `-O2`'s 6.83 (noise), `-O2 -fno-gcse` 6.13, and
  `-mtune=arm1176jzf-s` 4.76 -- a third slower. The build keeps `-O2` and
  the toolchain's default tuning.

A faster compile on the Pi is c4lc's to make (a header read once, not at
every compile), not c4pc-host's.

The root disk: 1 GB, sparse, 150 MB used: 4,212 files (the system without
the graphical games: 122 MB). The bundle: 34 MB. Since the minimal root
archive (2026-12-18) `base` no longer holds `/build` (16 MB) and mkroot.sh's
install does not tick the `build` package: a Pi that wants it runs `pkg
install build`. Upgrading an older Pi's base takes its `/build` away the
same way (docs/c4ix-packages.md).

## Files

| | |
|---|---|
| `src/c4pc/host.c` | `--net lan:` (lan_open, lan_take, lan_out, lan_promisc) |
| `src/c4pc/pi/c4ix-pi` | the script on the Pi |
| `src/c4pc/pi/c4ix.service` | the systemd unit, a template |
| `src/c4pc/pi/mkroot.sh`, `trim.py` | root.img: the disk trimmed, C4IX's install run in c4pc-host |
| `src/c4pc/pi/test-pi.sh` | the test |
| `src/c4pc/pi/README.txt` | the bundle's own short notes |
| Makefile | `c4pc-host-pi`, `pi-root`, `pi-bundle`, `test-pi` |
