# Installing C4IX onto a PC's disk

c4pc's ISO boots C4IX from the CD. `install` puts it on the PC's first
IDE disk, so that the PC (a VM: VMware, QEMU, VirtualBox; or a real one
with a BIOS) boots it from there with no CD. The whole system is then on
the disk: `/` is the disk's ext2, nothing is unpacked into memory at
boot, and every change is kept.

**It erases the disk.** `install` says so, with the disk's size, and goes
on only when `yes` is typed.

## Doing it

Boot the ISO and pick "Install C4IX onto the IDE disk (erases it: asks
first)", or at any C4IX prompt booted from the ISO:

    install          # hd0; install hd1 for the second disk; -y asks nothing

It installs the system that is running: the one the ISO's menu started.
It waits for the boot to finish unpacking the root archive, then writes
GRUB, partitions the disk, makes partition 1 ext2, copies the whole tree
onto it, then c4pc, the kernel and the disk's menu into `/boot`, and says
when it is done. Then take the CD out (or put the disk first in the VM's
boot order) and `reboot`. The disk's own menu is the ISO's, from the
disk.

The desktop has an Install C4IX icon, and its Go menu an "Install
C4IX..." item, when it was booted from the ISO and / is not on a disk
already; either runs `install` in a terminal.

A disk persist keeps its store on (c4pc's drive 1: a blank disk the ISO
booted with, or one `--store` made) is no block device, so there is no
hd0 at first. `install` then names the store's disk instead, warns that
the store's saved files go with it, and after "yes" has c4pc give the
disk up (DISK_EJECT on drive 1: pc/store.c hands its channel and
position to ata.c, and it becomes block device 0); it is hd0 from then
on, and the install goes on as above.

A swap partition follows the system's: install asks its size, 512 MB
(Enter, on a disk of 2 GB or more; else 256), 256 or 0 for none, and
`install -s 0|256|512` says it without asking. It is partition 2, type
82h. c4pc finds it at every boot (the first IDE disk with one: `c4pc: swap
on block device 0's partition 2, 512 MB`), and the pages C4IX's MMU puts
out go there, 8 sectors a page, instead of into c4pc's own memory; a
smaller size, or none, where the system would not fit beside it.

The disk must hold the system's files (230 MB now) and an eighth more for
ext2's own blocks, and 16 MB more: a VM's default disk is far bigger.

## Choosing what goes on the disk

(2026-12-14, plan-installer.md I1) `install` with no answers installs
everything, as it always did. `install -a ANSWERS` installs what a file
of answers says and asks nothing: the text and desktop installers ask
the questions, write the file, and run it. Each line is `key=value`:

| key | what |
|---|---|
| `mode` | `install` (a blank disk), `reinstall` (erases one with a system on it), `upgrade` (install -u) |
| `disk` | `hd0`, `hd1`...; `disk_sectors=` and `disk_model=`, as `--probe` said them, must still be so, or nothing is written |
| `swap` | 0, 256 or 512: the swap partition's MB |
| `components` | names from `/usr/share/install/components.txt`, or `all`; `base` and what each depends on come too |
| `services` | `sshd`, `c4exporter`, `ftpserver`, `httpd`: started at boot, from `/etc/rc` |
| `versions` | ids from `/usr/share/install/versions.txt`: the disk's GRUB menu's entries, in that order |
| `default` | the id GRUB starts after `timeout=` seconds |
| `screen` | the desktop entries' size, `1024x768` if none |
| `hostname` | `/etc/hostname` |
| `eject` | 1: the CD comes out at the end |

A file is copied only when the component it belongs to was chosen: each
component's `paths:` are directories (`/usr/games/doom/`), patterns
(`/bin/*test`) or files, and a path no component names is `base`'s. The
Go menu's lines (`/etc/desktop.apps`) of components left out are left out
too. `sshd` on makes the server's host key on the disk at install, so the
first boot has it.

`install --probe` says what there is, a line each, for the installers to
draw: the system's word, whether the processor has long mode, whether
this is the hypervisor's control or a guest, the CD, then each disk
(`@disk hd1 4194304 rw,parts=0 none QEMU HARDDISK`: its sectors, flags,
the system on it -- `none`, `c4ix32`, `c4ix64` or `other` -- and its
model, from `/proc/diskinfo`), each component's size, and each version,
0 where it needs long mode the processor has not. `install -a ANSWERS
--dry-run` checks the answers and says what it would do (`@plan ...`),
writing nothing; `--progress` makes the install's own output lines a
front end reads: `@step`, `@comp`, `@progress KB_DONE KB_ALL FILES PATH`,
`@warn`, `@done` or `@error`.

Only the chosen disk is written: every write install makes goes through
one function, which refuses any other disk.

After an install, the disk's `/etc/install.conf` has what was chosen (as
answers again, with the date and the system's version): an upgrade reads
it. `/var/lib/pkg` has a record for each component installed, its files
and sizes, in the package system's own form (docs/c4ix-packages.md), so
`pkg` knows them.

## Upgrading

A disk install brought up to a newer CD's system, keeping what is yours:
boot the new ISO and pick "Upgrade C4IX on the IDE disk (keeps your
files: asks first)", or at a C4IX prompt booted from it:

    install -u       # hd0; install -u hd1; -y asks nothing

Nothing is erased: no partitioning, no mkfs, the swap partition as it
was. Every file of the running system is written over the disk's of the
same path, but what is yours: `/home`'s, `/root`'s, `/etc/rc`,
`/etc/hostname`, `/etc/passwd`, `/etc/shadow` and the SSH host key
(`/etc/dropbear`) are kept as they are, and only the ones the disk does
not have are added. The components are the disk's (its
`/etc/install.conf`; every one, on a disk installed before there was a
choice), and an upgrade with answers adds the ones they name: nothing
left out before comes back unasked. Nothing on the disk is
deleted, so whatever the system does not ship stays as it was -- the
games' settings and saved games (in `/home`: `/home/duke3d/duke3d.cfg`),
the desktop's settings (`/etc/desktop.cfg`, `notepad.cfg`, `ide.cfg`,
`machines.cfg`), the hypervisor's machines in `/vm`, and files of your
own anywhere, a game's directory under `/usr/games` too. A file
the system ships and you edited is the new system's afterwards; a file
an older system shipped and this one does not is left on the disk.

GRUB's two images are written again (core.img before partition 1, and
boot.img's code into sector 0 with the disk's signature and partition
table as they are), and `/boot` -- c4pc, the kernel, the menu -- is the
new system's. The disk's menu keeps the first entry it had (its `set
default`, when the new menu has an entry of that title): a disk that
started the hypervisor, bridged or not, still does, and its `/vm/images`
are updated (`vm images`).

install -u checks first that partition 1 is ext2 with an installed
C4IX's `/bin` and `/etc` on it, that its system is of the running one's
word (a 64-bit install upgrades from the CD's "C4IX 64-bit, text" entry),
and that it has room: the new files' size less the ones they replace,
and 4 MB more. Otherwise it says why and leaves the disk as it was.

## What is on the disk

| sectors | what |
|---|---|
| 0 | GRUB's boot.img (440 bytes), a disk signature, the partition table |
| 1 to 2047 | GRUB's core.img: the BIOS's disks, the MBR's partitions, ext2, multiboot, the menu's commands; its prefix `(hd0,msdos1)/boot/grub` |
| partition 1, type 0x83, active, the rest of the disk | ext2, label C4IX: the whole of `/` |

The ISO's boot disk is compressed (docs/c4pc.md, "The boot disk,
compressed"): c4pc inflates each file as install reads it, so what lands
on the disk is the system's files as they are.

install copies `/` as it is, every directory but `/proc` (the kernel's),
`/tmp` and `/mnt` (made empty on the disk): `/bin`, `/lib`, `/usr` (the
root archive's sources, headers and libraries, unpacked), `/etc`, `/var`,
`/home` and the rest. Programs get mode 0755. A file the boot drive left
on the host is read from there as it is copied.

`/boot` holds what GRUB loads: the disk's menu, `/boot/grub/grub.cfg`,
made from `versions.txt` -- the versions chosen, or every one the
system's word installs -- and each `/boot/NAME` its `multiboot` and
`module` lines name. There is no boot drive to load: each entry is c4pc
and the kernel, and C4IX's `--root UUID=...`, partition 1's ext2's uuid.
`set default` starts the version chosen; with the hypervisor's, as
before (below), or the one the disk's old menu started on an upgrade.
Where an entry shows the desktop, the menu has a "Screen size" submenu,
and those entries start at the size it sets (`$c4pc_gui`).

## Booted with --root

init's `--root hd0p1` (init.c) mounts the partition at `/` before
anything else starts (vfs.c, `vfs_mount_root`): the root directory is
backed by the disk's ext2 as a mounted directory is, listed when first
looked in. What the RAM made there already stays in front: `/proc` (the
kernel's) and `/tmp` (the session's, in memory); the disk's of the same
name are not seen. Anything made at the top otherwise is the disk's.
`/proc/mounts` says `hd0p1 / ext2 rw`; `/` is not unmounted until
shutdown, which writes everything and marks it clean.

There is no vfsload: no manifest, no root archive. A program asked for by
its name on the boot drive -- `c4ix-sh.c4r`, which init and the desktop's
terminal start, `c4sc.c4r` -- is `/bin`'s (loader.c, `loader_alias`:
`/bin/sh`, `/bin/c4sc`). Libraries are `/lib`'s, as always.

`--root UUID=xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx` (or `LABEL=NAME`) is
the first partition, in the disks' order, of type 83h whose ext2 has that
uuid (or label): the disk boots whichever number it has, hd1 with another
disk before it, or hd0 alone. mkfs gives each ext2 a uuid from the
kernel's random numbers.

Memory: booted so, a 64 MB machine has 6% of its memory in use at the
prompt, where booted from the CD the system's files stay on the boot
drive in the PC's memory and the root archive is unpacked into C4IX's.

## Big files

A file written to the disk is the RAM's until its last writer closes it
(docs/c4ix-ext2.md 3). One that grows past 1 MB so is written out and let
go of there (vfs.c, `e2_spill`), and a disk's file not in RAM is written
to the disk at once, a range at a time (`e2_write_through`, ext2.c's
`ext2_pwrite`), so a file bigger than the memory can be written: install
copies Quake's 18 MB pak0.pak on a 128 MB machine, and `cp` copies it
again on a 64 MB one.

## GRUB's images

GRUB's two images are made when the ISO is (Makefile, c4pc.iso):
grub-mkimage with the modules the menu needs, then pc/grubdisk.py sets
them as grub-bios-setup would for core.img from sector 1 -- boot.img's
boot-drive check made NOPs (a hard disk), diskboot's block list given
core.img's length. They are on the ISO as /boot/grub/c4pc-boot.img and
c4pc-core.img.

## Partitions in C4IX

The kernel reads each disk's MBR (blk.c): its four primary partitions,
not an extended partition's logical ones, nor a GPT. A device is a disk,
hd0 to hd7 (0 to 7), or a partition, hdDpP (8 + 4 * D + P - 1: hd0p1 is
8). A partition's sectors are numbered from its own first, and nothing
reaches past its last. `cat /proc/disks` lists them ("hd0p1 SECTORS rw
START TYPE"); `mount`, `mkfs`, `umount` and `df` take the names. A disk and
a partition of it are not mounted, or made, at once.

`cat /proc/diskinfo` says what each disk is, as c4pc found it: "hd0
primary master, QEMU HARDDISK" a line (the IDE channel and position, and
the model the disk gives), or "hd1 a file of VM 0's: NAME" in a
hypervisor's guest, and the name alone where the machine says nothing
(libjs's disks). The boot's `blk:` lines in dmesg say it too. It is
c4pc's BLK_CMD 9 (dev.c): the selected device's description, at
BLK_ADDR.

## The installer's lists

Each system's disk has the installer's two lists in `/usr/share/install`
(~/gate/plans/plan-installer.md):

- `components.txt`: what can be installed, one stanza a component (name,
  group, summary, description, what it depends on, the server it is, and
  the paths that are its; `app:` lines for the desktop's Go menu). It is
  made for each disk by `src/c4bb/tests/vfs-games.py` from
  `src/c4bb/fs/c4ix.components.txt`: the games and ports that disk has,
  each with the paths its block puts there.
- `versions.txt`: the ways an installed system boots, the entries a
  disk's GRUB menu can have, from `src/c4pc/pc/versions.txt`. Their titles
  are the ones disks were installed with before (`grub-disk.cfg`,
  `grub-disk64.cfg`), and `src/c4pc/pc/versions.py check`, run as the ISO
  is made, holds the two to the same entries.

`/proc/cpuinfo`'s flags have `lm` where the PC's processor has long mode
(c4pc's C4I_LM): it can run the x86-64 entries, c4pc64 and the 64-bit
system.

SYS_BLKIO (255) reads or writes up to 256 sectors of a device from a
task's buffer, through the kernel's own; a disk's sector 0 written reads
its partitions again. install.c is its user.

## On the hypervisor

(2026-11-24) Run in c4pc's hypervisor's control C4IX (GRUB's "C4PC
hypervisor" entry), or with `-h`, install makes the disk's menu start
the hypervisor's entry first (`set default="C4PC hypervisor..."`, by
its title) -- the bridged one, "C4PC hypervisor, the control on the LAN
(bridged): the machines in /vm", when the control install runs on is on
the LAN (GRUB's bridged entry, `--control-bridge` or `vm net control
bridge`; before 2026-12-07 an installed disk had no bridged entry) --
and copies the systems Machines makes machines of onto the
disk's /vm/images (`vm images`, from the CD): the disk is then the
hypervisor's, needing no CD. Run in a guest of the hypervisor, it writes
no GRUB (the hypervisor starts the guest's kernel itself), needs no CD
and makes no swap partition; the machine then boots from its disk with
`--root hd0p1` (Machines: Options, Boots from: disk).
docs/c4pc-hypervisor.md has the rest.

## Not yet

- SATA (AHCI) disks: C4IX sees IDE ones (pc/ata.c). A VM's disk must be
  on an IDE controller (VMware's default for some guest types is SCSI).
- A disk bigger than 2 TB (the MBR's limit), or a UEFI PC.
- persist's store: on a disk with `/` on it, nothing is the store, and
  `persist` (the desktop starts it) says so and keeps nothing; the disk
  keeps everything itself.

## Measured

2026-11-23, c4pc-host (`--cdrom c4pc.iso --disk FILE`): install onto a
blank 1 GB disk, 4,717 files and 299 directories, 216 MB, in 19 s;
e2fsck finds it clean, and debugfs reads /bin/sh, Quake's pak0.pak and
Duke Nukem 3D's GRP back byte for byte. Booted with `--root hd0p1` and no
boot drive at all: programs run from the disk, a 64 MB machine has 6% in
use, an 18 MB file copied there has the same CRC and is the same byte for
byte from Linux, files made in one boot are there in the next, and
e2fsck finds it clean.
