# Installing C4IX onto a PC's disk

c4pc's ISO boots C4IX from the CD. `setup`, the text installer, puts it
on one of the PC's IDE disks, so that the PC (a VM: VMware, QEMU,
VirtualBox; or a real one with a BIOS) boots it from there with no CD.
The whole system is then on the disk: `/` is the disk's ext2, nothing is
unpacked into memory at boot, and every change is kept. `c4si`, the C4
System Installer, is the engine under it, and the command line's installer.

(Until 2026-12-20 the engine was `/bin/install`. That name is now the
Linux tool's: Busybox's `install`, which copies files and sets their mode,
owner and group -- `install -m 755 prog /usr/local/bin`, `install -d DIR`.
It is in the busybox component, and needs the MMU, as Busybox's ash does.)

**It erases the disk.** setup says so and goes on only once the disk's
name is typed; `c4si` says so, with the disk's size, and goes on only
when `yes` is typed.

## The CD's menu

Since 2026-12-22 the ISO's GRUB menu has five lines at the top, the first
the one it starts:

- **Start C4IX (the desktop, every processor, with games)**
- **C4PC hypervisor: run virtual machines (NAT or bridged)**: the
  hypervisor on any PC, on an x86-64 PC (faster), and the 64-bit system's,
  each **NAT** (the control and its machines behind the hypervisor's
  router) or **bridged** (the control on your LAN with its own address:
  docs/c4pc-network.md, "Bridged")
- **Install or upgrade C4IX on a disk**: the text installer, the graphical
  one, the 64-bit system's, and Upgrade (keeps your files)
- **Other ways to start C4IX (x86-64, 64-bit, text console)**: the desktop
  on an x86-64 PC, the 64-bit desktop and text console, and the 32-bit text
  console with the MMU, without it, or with statistics at the end
- **Screen size** for the desktop entries

Each is a submenu (Enter opens it, Esc comes back). An installed disk's
menu is c4si's ("The boot menu", below).

## Doing it

Boot the ISO and pick "Install or upgrade C4IX on a disk", then "Install
C4IX (text: choose the disk, what to install, how it boots)": that is
`setup`, below. Or at any C4IX prompt booted from the ISO:

    setup            # the text installer: the disk, what, how; then it asks
    c4si             # the command line's: hd0, all of it; c4si hd1 for the
                     # second disk; -y asks nothing; -m all every boot
                     # entry in the menu (short, the default: the one it
                     # starts and recovery: "The boot menu", below);
                     # -n nat|bridged the hypervisor's network

It installs the system that is running: the one the ISO's menu started.
It waits for the boot to finish unpacking the root archive, then writes
GRUB, partitions the disk, makes partition 1 ext2, copies the whole tree
onto it, then c4pc, the kernel and the disk's menu into `/boot`, and says
when it is done. Then take the CD out (or put the disk first in the VM's
boot order) and `reboot`. The disk's own menu is the ISO's, from the
disk.

The desktop has an Install C4IX icon, and its Go menu "Install C4IX..."
and "Upgrade C4IX..." items, when it was booted from the ISO and / is not
on a disk already; they open the graphical installer (below). The ISO's
"Install C4IX, graphical" entry starts the desktop with it open.

A disk persist keeps its store on (c4pc's drive 1: a blank disk the ISO
booted with, or one `--store` made) is no block device, so there is no
hd0 at first. `c4si` then names the store's disk instead, warns that
the store's saved files go with it, and after "yes" has c4pc give the
disk up (DISK_EJECT on drive 1: pc/store.c hands its channel and
position to ata.c, and it becomes block device 0); it is hd0 from then
on, and the install goes on as above.

A swap partition follows the system's: c4si asks its size, 512 MB
(Enter, on a disk of 2 GB or more; else 256), 256 or 0 for none, and
`c4si -s 0|256|512` says it without asking. It is partition 2, type
82h. c4pc finds it at every boot (the first IDE disk with one: `c4pc: swap
on block device 0's partition 2, 512 MB`), and the pages C4IX's MMU puts
out go there, 8 sectors a page, instead of into c4pc's own memory; a
smaller size, or none, where the system would not fit beside it.

The disk must hold the system's files (230 MB now) and an eighth more for
ext2's own blocks, and 16 MB more: a VM's default disk is far bigger.

## The text installer: setup

`setup` asks, on c4tui's screens (src/c4tui: the console, COM1, a
desktop Terminal or an ssh login), and `c4si` does it:

1. **Welcome**: this CD's system and this PC (its processors, long mode).
2. **The disk**: every IDE disk, its size, model and what is on it now
   (empty, other partitions, C4IX 32- or 64-bit and when it was
   installed, persist's store). A disk with this system's C4IX on it
   offers Upgrade (your files kept, nothing erased) or Reinstall; one
   mounted or read-only is dimmed, and its line says why.
3. **What to install**: the components (below) under their headings,
   each with its size and a description, and each server's "on at boot".
   Space ticks, a group's box ticks all of it, `+` and `-` tick and
   untick everything, a letter goes to the next line starting with it.
   What a component needs is ticked with it, and what needs one unticked
   is unticked with it. The sources follow the desktop's tick (on with a
   desktop, off for a text or server install) until ticked by hand.
   Above the list, **Packages from** (Tab to it, Left and Right change it):
   this CD, Both (the newer of each package, the CD's or the internet
   repository's), or the internet repository alone. Choosing the
   repository checks the network first ("Where the packages come from",
   below); where it cannot be used a box says why, and the choice stays as
   it was. The sizes are then the repository's.
4. **How it boots**: the GRUB menu's entries (the versions), `D` the one
   it starts, the desktop's screen size, how long the menu waits, and
   which entries the menu has: "The default and recovery" (the first
   choice), "Every entry", or "As ticked" (below, "The boot menu"). An
   entry the PC cannot start (an x86-64 host's on a 32-bit CPU), or one
   needing a component not ticked (the desktop's, the hypervisor's), is
   dimmed. A hypervisor guest has no GRUB, and no such screen.
5. **Ready?**: all of it again, checked by `c4si --dry-run` (whether
   it fits, and the partitions it makes), with the hostname, the swap
   partition and whether to eject the CD afterwards. Install goes ahead
   only once the disk's name is typed.
6. **Installing**: the steps, a progress bar, the file being copied, the
   rate and the time left, and any file left out.
7. **Done**: the CD ejected (or "take the CD out"), the entry the disk's
   menu starts, and Reboot now.

Esc goes back a screen; on the first it quits, nothing written. F1 says
a screen's keys, and its bottom line says them too.

Underneath, setup runs `c4si --probe` (the disks, the components'
sizes and the versions), writes its answers to `/tmp/setup.answers` and
runs `c4si -a /tmp/setup.answers --progress`, drawing what it prints
(below): the screens never touch a disk themselves. The answers end up in
the disk's `/etc/install.conf`.

    setup -u         # the CD's Upgrade entry: the disk with C4IX on it chosen
    setup -n         # a dry run: all the screens, then c4si plans it
    setup -o FILE    # the answers there instead
    setup -k KEYS    # the keys as if typed (^ ESC, | Enter, ~ Tab): tests
    setup -r URL -c CAFILE   # another internet repository, its CA: tests, a LAN's

On an upgrade the components already on the disk are dimmed and marked
"installed": they are kept and brought up to date, and the ones ticked
besides are added. Nothing is taken off a disk until packages do it.

The 64-bit system has its own: the CD's "Install C4IX 64-bit" entry runs
its setup, which offers its own versions (`desktop64`, `text64`, and
`hv64`, the 64-bit hypervisor: docs/c4pc-hypervisor.md).

## The graphical installer: Install C4IX

The desktop's installer (`src/c4ix/user/desktop/installer.c`) asks the
same, in one window: its steps down the left (Welcome, Disk, Components,
Boot menu, Confirm, Install, Done) and Back, Next and Cancel at its foot.

- **Disk**: the disks in columns (disk, size, model, what is on it now),
  the one chosen described below them; Upgrade and Reinstall radios for a
  disk with C4IX on it (`U`, `R`).
- **Components**: the same list as setup's, with check boxes: a group's
  box ticks all of it (a square in it: some are ticked), the size on the
  right, the description below, and the total against the disk. Above it,
  Packages from, a drop-down (Tab, then Left and Right): this CD, Both, or
  the internet repository, checked as setup checks it while the desktop
  runs on; a choice that cannot be used says why in red and is not taken.
- **Boot menu**: a box for each version in the menu and a dot for the one
  it starts (`D`), with drop-downs for the screen size, the wait and the
  menu's entries (the default and recovery, every entry, as ticked).
- **Confirm**: the summary, checked by `c4si --dry-run`; the hostname,
  the swap partition, ejecting the CD, and "I understand everything on
  hdN will be erased", which must be ticked before Install is offered:
  the window's way of typing the disk's name.
- **Install**: the steps ticking off, a progress bar (winkit's
  `ui_progress`), the file being copied, the rate and time left, and any
  file left out. Cancel is off while it copies, and Go's Shut Down and
  Restart ask it to wait: stopped part-way, the disk boots nothing.
- **Done**: the CD ejected, the entry the disk's menu starts, and
  Restart now.

Enter is Next and Esc is Back; Up and Down move in a list, Space ticks,
Tab moves between a page's parts, Left and Right change a choice. The
copying is `c4si -a /tmp/installer.answers --progress`, a child of the
desktop read through a pipe as it goes: the desktop and its other
windows go on meanwhile.

    desktop --install          # the desktop with Install C4IX open (the CD's entry)
    desktop --install -u       # ... Upgrade C4IX
    desktop --install -n       # ... a dry run: Plan it in place of Install
    desktop --install -k KEYS  # the keys typed as each page waits (| Enter,
                               # ~ Tab, ^ Esc, < > { } the arrows, # Backspace),
                               # and the desktop ends when it closes: tests

## The boot menu

The installed disk's GRUB menu has the entries chosen, not every way
C4IX can boot. Both installers start with a short menu, and so does
`c4si` with no answers:

- **The default and recovery** (`c4si -m short`, `menu=short`): the entry
  it starts -- the desktop where the desktop is installed, else the text
  console; the hypervisor's when installed from its control -- and the
  recovery entry.
- **Every entry** (`-m all`, `menu=all`): every version the system offers
  (`offer: install` in versions.txt), as every disk's menu had before
  2026-12-20.
- **As ticked**: the installers' own list. Ticking or unticking a line
  makes the choice this.

**Network for the machines** (2026-12-22): where the entry it starts is
the hypervisor's, both installers ask NAT only or Bridged beside the
menu's entries:

- **NAT only**: the control and its machines behind the hypervisor's
  router (10.4.0.x), reaching your LAN through it (`vm forward` for what
  comes in).
- **Bridged**: the control on your LAN with its own address from the LAN's
  DHCP; a machine joins it with `vm net NAME bridge`. It needs a wired
  adapter that passes other MACs: VirtualBox's bridged adapter with
  Promiscuous Mode "Allow All", VMware's bridged on a wired adapter; not
  over Wi-Fi (docs/c4pc-network.md, "The VM's adapter").

Its first answer is how the control runs now. The entry it starts becomes
that network's (each hypervisor has the two in versions.txt, `bridged:
yes` the LAN's, which versions.py checks): the short menu has only that
one, Every entry both. `c4si -n nat|bridged` (`net=` in answers) says it
on the command line; without it, as the control runs.

The **recovery entry** ("C4IX recovery: text console, no boot script
(/etc/rc)"; "C4IX 64-bit recovery: ..." on the 64-bit system) is for a
system that does not come up: init's `--single` (init.c) gives a root
shell on the console and starts nothing else -- not `/etc/rc`, so none of
the servers it starts (sshd, httpd, ...), no network date, no desktop --
on one processor with the MMU. The disk's files are all there to put right
(`vi /etc/rc`), then `reboot`. versions.txt marks it `recovery: yes`, one
for each word (versions.py checks).

An upgrade keeps the menu the disk has: the entries its `/etc/install.conf`
names, and its default (`c4si -u -m short` or `-m all` makes it anew). A
disk from before the installer, with no such list, gets every entry, as it
had. A hypervisor guest has no GRUB, so none of this is asked there.

## Choosing what goes on the disk

(2026-12-14, plan-installer.md I1) `c4si` with no answers installs
everything, as it always did, with the short menu. `c4si -a ANSWERS` installs what a file
of answers says and asks nothing: the text and desktop installers ask
the questions, write the file, and run it. Each line is `key=value`:

| key | what |
|---|---|
| `mode` | `install` (a blank disk), `reinstall` (erases one with a system on it), `upgrade` (c4si -u) |
| `disk` | `hd0`, `hd1`...; `disk_sectors=` and `disk_model=`, as `--probe` said them, must still be so, or nothing is written |
| `swap` | 0, 256 or 512: the swap partition's MB |
| `components` | names from `/usr/share/install/components.txt`, or `all`; `base` and what each depends on come too |
| `services` | `sshd`, `c4exporter`, `ftpserver`, `httpd`, and on the 64-bit system `ce` (the code engine, docs/codeengine.md, whose own httpd takes the place of `httpd`'s line): started at boot, from `/etc/rc` |
| `versions` | ids from `/usr/share/install/versions.txt`: the disk's GRUB menu's entries, in that order |
| `menu` | without `versions=`: `short` (the default: the one it starts and the recovery entry) or `all` (every one offered) |
| `default` | the id GRUB starts after `timeout=` seconds |
| `screen` | the desktop entries' size, `1024x768` if none |
| `hostname` | `/etc/hostname` |
| `eject` | 1: the CD comes out at the end |
| `source` | `cd` (the default), `both`, `net` or `copy`: where the components come from (below) |
| `repo` | the internet repository, `https://pkgs.jaithe.dev/` unless said |
| `ca` | a file of CA certificates the repository's must lead to (a LAN repository's own CA), copied to the disk's `/etc/pkg/repo-ca.crt` |

A file is copied only when the component it belongs to was chosen: each
component's `paths:` are directories (`/usr/games/doom/`), patterns
(`/bin/*test`) or files, and a path no component names is `base`'s. The
Go menu's lines (`/etc/desktop.apps`) of components left out are left out
too. `sshd` on makes the server's host key on the disk at install, so the
first boot has it.

`c4si --probe` says what there is, a line each, for the installers to
draw: the system's word, whether the processor has long mode, whether
this is the hypervisor's control or a guest, the CD, then each disk
(`@disk hd1 4194304 rw,parts=0 none QEMU HARDDISK`: its sectors, flags,
the system on it -- `none`, `c4ix32`, `c4ix64` or `other` -- and its
model, from `/proc/diskinfo`), each component's size, and each version,
0 where it needs long mode the processor has not. `c4si -a ANSWERS
--dry-run` checks the answers and says what it would do (`@plan ...`),
writing nothing; `--progress` makes the install's own output lines a
front end reads: `@step`, `@comp`, `@progress KB_DONE KB_ALL FILES PATH`,
`@warn`, `@done` or `@error`.

Only the chosen disk is written: every write c4si makes goes through
one function, which refuses any other disk.

After an install, the disk's `/etc/install.conf` has what was chosen (as
answers again, with the date and the system's version): an upgrade reads
it. `/usr/lib/pkg/records` has a record for each component installed, its files
and sizes, in the package system's own form (docs/c4ix-packages.md), so
`pkg` knows them.

## Upgrading

A disk install brought up to a newer CD's system, keeping what is yours:
boot the new ISO and pick "Install or upgrade C4IX on a disk", then
"Upgrade C4IX on a disk (keeps your files)", which is `setup -u` (the disk with C4IX on it chosen, Upgrade its
choice), or at a C4IX prompt booted from it:

    setup -u
    c4si -u          # hd0; c4si -u hd1; -y asks nothing

Nothing is erased: no partitioning, no mkfs, the swap partition as it
was. Every file of the running system is written over the disk's of the
same path, but what is yours: `/home`'s, `/root`'s, `/etc/rc`,
`/etc/hostname`, `/etc/passwd`, `/etc/shadow` and the SSH host key
(`/etc/dropbear`) are kept as they are, and only the ones the disk does
not have are added. A disk installed before C4IX kept modes has `/root` and
`/etc/shadow` open to everyone: they get the system's modes, as does
anything kept whose mode is still the default. The components are the disk's (its
`/etc/install.conf`; every one, on a disk installed before there was a
choice), and an upgrade with answers adds the ones they name: nothing
left out before comes back unasked. In setup and Install C4IX, what the
disk has is ticked, and unticking it takes it off the disk (`remove=` in
the answers): its package's files, its data's, its line in `/etc/rc`, and
nothing of yours. That needs the CD's packages. A disk whose system was
copied there, not installed from packages, gets the packages' records, and
no file goes for being in the old ones. A file under `/etc` that was
changed (an account added to `/etc/passwd`) is kept. Nothing else on the disk is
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
new system's. (`pkg upgrade` on the running system brings a new c4pc and
kernel too, and keeps the old ones in the menu: docs/c4ix-packages.md, "The
kernel". A menu c4si writes has no such entry until the next of those.) The disk's menu keeps its entries ("The boot menu", above) and the first entry it had (its `set
default`, when the new menu has an entry of that title): a disk that
started the hypervisor, bridged or not, still does, and its `/vm/images`
are updated (`vm images`).

c4si -u checks first that partition 1 is ext2 with an installed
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
compressed"): c4pc inflates each file as c4si reads it, so what lands
on the disk is the system's files as they are.

**From the CD's packages.** The components are the CD's packages
(`/pkgs`, docs/c4ix-packages.md), where the CD has one for each: c4si
runs `pkg -R` on the new disk, which checks the index's signature and
every file's SHA-256, and leaves `pkg`'s own records. A game's shareware
data is a package of its own and comes with the game. Then c4si copies
what the running system has and no package does, and the person's files
(`/home`, `/root`, the accounts, `/etc/rc`, the hostname) over the
packages'. The sizes the installers show are the index's, so they need not
wait for the boot to finish unpacking.

**Where the packages come from** (2026-12-24, plan-installer.md 2.9, I5b).
`source=both` takes each package from the CD or the internet repository
(`repo=`, `https://pkgs.jaithe.dev/`), wherever it is newer, the CD's
where they are the same; `source=net` takes all of them from the
repository, which must then have one for every component. pkg fetches
them over https by `/bin/fetch` (docs/c4ix-tls.md), the repository's INDEX
signed and checked as for `pkg upgrade`, each package's SHA-256 too; each
goes into the disk's `/var/cache/pkg` and is deleted once installed, so
the disk needs room for one at a time. `--progress` says `@fetch NAME KB`
before each, and the progress bar counts what is fetched. Where the
repository's kernel package is the newer one, c4pc and the kernel it put
in `/boot` stay: the CD's are not copied over them (its base may need its
kernel). The disk's `/etc/pkg.conf` then asks the repository first, a
`ca` line beside it where `ca=` said one, and the CD's line is kept: `pkg
upgrade` finds what is newer there (`@repo URL`).

Before any of that, the network check, which the installers run when
the repository is chosen and c4si again before it writes anything:

    c4si --probe-source both|net [--repo URL] [--ca FILE]

    @net card 1
    @net addr 10.0.2.15 10.0.2.2
    @net index 74 https://pkgs.jaithe.dev/
    @net ok
    @pkgs 1
    @comp base 17592 0 ...

A network card, up, with an address (c4pc's NIC takes DHCP's at boot:
c4si waits up to 15 s for it; a LAN repository needs no gateway), the
repository answering, and its
INDEX's signature good. Otherwise `@net error` says why, in pkg's words
where it is the repository: no route to it, the certificate refused and
why (expired, wrong host, an unknown issuer), the INDEX's signature not
good, a component the repository has no package for. The installers then
keep the CD's packages. make test-c4si-net (src/c4pc/test-c4si-net.sh)
runs all of it against a test repository over https.

A hypervisor's guest has no CD, and `c4si --copy` (or `source=copy` in
the answers) asks for none of this: then every file is copied from the
running system, as follows, and the records are c4si's own
(`installed-by: install`: its old name, the word every `pkg` knows).

Copying, c4si takes `/` as it is, every directory but `/proc` (the kernel's),
`/tmp` and `/mnt` (made empty on the disk): `/bin`, `/lib`, `/usr` (the
root archive's headers and libraries, unpacked), `/etc`, `/var`,
`/home` and the rest. Each file and directory has the mode, owner, group
and time it has in the running system: `/etc/shadow` 0600, `/root` 0700,
programs 0755 (docs/c4ix-users.md); `/tmp` is 01777. A symbolic link is
copied as a link and a FIFO as a FIFO. A file the boot drive left on the
host is read from there as it is copied. Since the minimal root archive
(2026-12-18) the running system has no `/usr/src` and no `/build` unless
they were installed (`pkg install src build`, from a CD shared with `vm
cdrom NAME pc`): install what the disk should have before copying.

`/boot` holds what GRUB loads: the disk's menu, `/boot/grub/grub.cfg`,
made from `versions.txt` -- the versions chosen, or short or all of the
system's word ("The boot menu") -- and each `/boot/NAME` its `multiboot` and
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
`/var` is the disk's (`/var/www`, `/var/lib`; made there if it has none),
but `/var/log` in it is the RAM's: this boot's logs, gone at the next.
Until 2026-12-17 all of `/var` was the RAM's, and what the installer had
put in `/var/www` was not seen.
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
`ext2_pwrite`), so a file bigger than the memory can be written: c4si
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
its partitions again. c4si.c is its user.

## On the hypervisor

(2026-11-24) Run in c4pc's hypervisor's control C4IX (GRUB's "C4PC
hypervisor" entry), or with `-h`, c4si makes the disk's menu start
the hypervisor's entry first (`set default="C4PC hypervisor..."`, by
its title) -- the bridged one, "C4PC hypervisor, the control on the LAN
(bridged): the machines in /vm", when the control c4si runs on is on
the LAN (GRUB's bridged entry, `--control-bridge` or `vm net control
bridge`; before 2026-12-07 an installed disk had no bridged entry), or as
`-n` or `net=` says (the installers' Network: "The boot menu") --
and copies the systems Machines makes machines of onto the
disk's /vm/images (`vm images`, from the CD): the disk is then the
hypervisor's, needing no CD. Run in a guest of the hypervisor, it writes
no GRUB (the hypervisor starts the guest's kernel itself), needs no CD
and makes no swap partition. Put on the machine's own disk (hd0), at
its end it asks the hypervisor that the machine boot from it, / on the
partition it made (`--root hd0p1`), from its next start (`vm boot disk
hd0p1`, BOOTDEV): a restart boots what it installed, and the control's
vm.cfg says so too. If the hypervisor itself restarts before the machine
does, the ask is lost: set Boots from: disk in Machines. On a c4pc before
2026-12-21 it says to do that by hand. A guest has no CD unless one is
given it, so the new disk's /etc/pkg.conf asks the public repository
(`https://pkgs.jaithe.dev/`) first, the CD's line kept only where the
machine has the C4PC CD (docs/c4ix-packages.md). Until 2026-12-23 it wrote
`http://`, which Lodestar still serves for older machines; c4si makes
such a line https when it meets it.
docs/c4pc-hypervisor.md has the rest.

## Not yet

- SATA (AHCI) disks: C4IX sees IDE ones (pc/ata.c). A VM's disk must be
  on an IDE controller (VMware's default for some guest types is SCSI).
- A disk bigger than 2 TB (the MBR's limit), or a UEFI PC.
- persist's store: on a disk with `/` on it, nothing is the store, and
  `persist` (the desktop starts it) says so and keeps nothing; the disk
  keeps everything itself.
- Packages from in a hypervisor's guest: its setup and Install C4IX do not
  offer it (a guest has no CD's packages to show). `source=net` in a
  guest's answers takes the components from the repository, but no test
  runs it there yet.

## Measured

2026-11-23, c4pc-host (`--cdrom c4pc.iso --disk FILE`): install (now c4si) onto a
blank 1 GB disk, 4,717 files and 299 directories, 216 MB, in 19 s;
e2fsck finds it clean, and debugfs reads /bin/sh, Quake's pak0.pak and
Duke Nukem 3D's GRP back byte for byte. Booted with `--root hd0p1` and no
boot drive at all: programs run from the disk, a 64 MB machine has 6% in
use, an 18 MB file copied there has the same CRC and is the same byte for
byte from Linux, files made in one boot are there in the next, and
e2fsck finds it clean.
