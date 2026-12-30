# Installing C4IX onto a PC's disk

c4pc's ISO boots C4IX from the CD. The installers put it on one of the
PC's IDE disks, so that the PC (a VM: VMware, QEMU, VirtualBox; or a real
one with a BIOS) boots it from there with no CD. The whole system is then
on the disk: `/` is the disk's ext2, nothing is unpacked into memory at
boot, and every change is kept.

There are three ways in, and one engine under them:

- **setup**, the text installer (c4tui: the console, COM1, a desktop
  Terminal or an ssh login);
- **Install C4IX**, the desktop's installer, a window;
- **c4si**, the C4 System Installer: the engine both run, and the command
  line's installer.

Each asks the same things: the disk, what to install, where the packages
come from, how the disk boots. They write the answers to a file and run
`c4si -a FILE --progress`, drawing what it prints; only c4si touches a
disk.

**It erases the disk** (an install or a reinstall; an upgrade erases
nothing). setup goes on only once the disk's name is typed, Install C4IX
once "I understand everything on hdN will be erased" is ticked, and
`c4si` once `yes` is typed after it has said the disk and its size.

(Until 2026-12-20 the engine was `/bin/install`. That name is now the
Linux tool's: Busybox's `install`, which copies files and sets their mode,
owner and group -- `install -m 755 prog /usr/local/bin`, `install -d DIR`.)

## Doing it

Boot the ISO and pick **Install or upgrade C4IX on a disk**, then one of:

- **Install C4IX (text: choose the disk, what to install, how it boots)**:
  setup;
- **Install C4IX, graphical (the same choices, on the desktop)**: the
  desktop with Install C4IX open;
- **Install C4IX 64-bit (x86-64 PCs)**: the 64-bit system's setup, which
  installs the 64-bit system (`desktop64`, `text64`, `hv64`: docs/c4pc-hypervisor.md);
- **Upgrade C4IX on a disk (keeps your files)**: `setup -u`, the disk with
  C4IX on it chosen ("Upgrading", below).

Or at any C4IX prompt booted from the ISO:

    setup            # the text installer
    c4si             # hd0, everything, the short menu; it asks once
    c4si hd1         # the second disk
    c4si -y          # ... asking nothing

The desktop booted from the ISO, with `/` not on a disk already, has an
Install C4IX icon, and its Go menu has "Install C4IX..." and "Upgrade
C4IX...".

It installs the system that is running: the one the ISO's menu started
(the 32-bit system, or the 64-bit one from its own entry). When it is
done, take the CD out -- the installers eject it if asked -- or put the
disk first in the VM's boot order, and reboot. The disk's own GRUB menu
then starts what was chosen.

The disk must hold the system's files (about 285 MB with every
component, from the CD's packages) and an eighth more for ext2's own
blocks, and 16 MB more: a VM's default disk is far bigger. A swap
partition, when there is one, is on top of that.

The PC needs 512 MB of memory to boot the ISO's 32-bit system, and so to
install from it: GRUB loads that system's whole disk archive
(`/boot/disk.tar`, about 335 MB with NetSurf and the fonts) into memory
beside c4pc and the machine it runs. 384 MB was enough until the archive
grew past 330 MB (2026-12-28). The 64-bit system's archive is about 100 MB.
An installed disk boots from its ext2, with no archive to load, and runs in
far less ("Booted from the disk", below).

## The CD's menu

The ISO's GRUB menu has five lines, the first the one it starts:

- **Start C4IX (the desktop, every processor, with games)**
- **C4PC hypervisor: run virtual machines (NAT or bridged)**: the
  hypervisor on any PC, on an x86-64 PC (faster), and the 64-bit system's,
  each **NAT** (the control and its machines behind the hypervisor's
  router) or **bridged** (the control on your LAN with its own address:
  docs/c4pc-network.md, "Bridged")
- **Install or upgrade C4IX on a disk**: the four above
- **Other ways to start C4IX (x86-64, 64-bit, text console)**: the desktop
  on an x86-64 PC, the 64-bit desktop and text console, and the 32-bit text
  console with the MMU, without it, or with statistics at the end
- **Screen size** for the desktop entries

Each is a submenu (Enter opens it, Esc comes back). An installed disk's
menu is the installer's ("The boot menu", below).

## The text installer: setup

`setup` asks on seven screens:

1. **Welcome**: this CD's system and this PC (its processors, long mode).
2. **The disk**: every IDE disk, its size, model and what is on it now
   (empty, other partitions, C4IX 32- or 64-bit and when it was
   installed, persist's store). A disk with this system's C4IX on it
   offers Upgrade (your files kept, nothing erased) or Reinstall; one
   mounted or read-only is dimmed, and its line says why.
3. **What to install**: the components ("What to install", below) under
   their headings, each with its size and a description, and each
   server's "on at boot". Space ticks, a group's box ticks all of it, `+`
   and `-` tick and untick everything, a letter goes to the next line
   starting with it. What a component needs is ticked with it, and what
   needs one unticked is unticked with it. The sources follow the
   desktop's tick (on with a desktop, off for a text or server install)
   until ticked by hand.
   Above the list, **Packages from** (Tab to it, Left and Right change it):
   This CD, Both (the newer of each package), or The internet repository.
   Choosing one with the repository checks the network first ("Where the
   packages come from", below); where it cannot be used a box says why,
   and the choice stays as it was. The sizes are then the chosen source's.
   In a hypervisor's guest, which has no CD: This system, copied (its
   files, as before there were packages), or The internet repository; no
   Both.
4. **How it boots**: the GRUB menu's entries (the versions), `D` the one
   it starts, the desktop's screen size, how long the menu waits, and
   which entries the menu has ("The boot menu", below); where the one it
   starts is the hypervisor's, NAT or bridged. An entry the PC cannot
   start (an x86-64 host's on a 32-bit CPU), or one needing a component
   not ticked (the desktop's, the hypervisor's), is dimmed. At the end,
   where it can go there, the other word's system beside this one ("Two
   systems on one disk", below).
5. **Ready?**: all of it again, checked by `c4si --dry-run` (whether it
   fits, and the partitions it makes), with the hostname, the swap
   partition and whether to eject the CD afterwards. Install goes ahead
   only once the disk's name is typed.
6. **Installing**: the steps, a progress bar, the file being copied (or
   the package being fetched), the rate and the time left, and any file
   left out.
7. **Done**: the CD ejected (or "take the CD out"), the entry the disk's
   menu starts, the repository the disk's `pkg` asks where there is one,
   and Reboot now.

Esc goes back a screen; on the first it quits, nothing written. F1 says a
screen's keys, and its bottom line says them too. A hypervisor guest has
no GRUB, so no screen 4.

    setup -u         # Upgrade: the disk with C4IX on it chosen
    setup -n         # a dry run: all the screens, then c4si plans it
    setup -o FILE    # the answers there instead of /tmp/setup.answers
    setup -r URL     # another internet repository (a LAN's, a test's)
    setup -c CAFILE  # ... and the CA its certificate leads to
    setup -k KEYS    # the keys as if typed (^ Esc, | Enter, ~ Tab): tests
    desktop --install [-u] [-n] [-r URL] [-c CAFILE] [-k KEYS]
                     # the graphical installer, with setup's options; -k's
                     # keys add < > { } (the arrows) and # (Backspace)

Underneath, setup runs `c4si --probe` (the disks, the components' sizes,
the versions), writes its answers and runs `c4si -a ANSWERS --progress`.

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
  **Packages from**, a drop-down (Tab to it, then Left and Right, or the
  mouse): This CD, Both, or The internet repository, checked as setup
  checks it while the desktop runs on; a choice that cannot be used says
  why in red and is not taken. A guest's: This system, copied, or The
  internet repository.
- **Boot menu**: a box for each version in the menu and a dot for the one
  it starts (`D`), with drop-downs for the screen size, the wait, the
  menu's entries, and the hypervisor's network.
- **Confirm**: the summary, checked by `c4si --dry-run`; the hostname,
  the swap partition, ejecting the CD, and "I understand everything on
  hdN will be erased", which must be ticked before Install is offered.
- **Install**: the steps ticking off, a progress bar (winkit's
  `ui_progress`), the file being copied or the package being fetched, the
  rate and time left, and any file left out. Cancel is off while it
  copies, and Go's Shut Down and Restart ask it to wait: stopped part-way,
  the disk boots nothing.
- **Done**: the CD ejected, the entry the disk's menu starts, the
  repository, and Restart now.

Enter is Next and Esc is Back; Up and Down move in a list, Space ticks,
Tab moves between a page's parts, Left and Right change a choice. The
install is `c4si -a /tmp/installer.answers --progress`, a child of the
desktop read through a pipe: the desktop and its other windows go on
meanwhile. On a user's desktop each `c4si` is `doas /bin/c4si ...` on a
pty of the desktop's own, read the same way, the password typed there
when doas asks (docs/c4ix-users.md, "Acting as the administrator").

    desktop --install          # the desktop with Install C4IX open (the CD's entry)
    desktop --install -u       # ... Upgrade C4IX
    desktop --install -n       # ... a dry run: Plan it in place of Install
    desktop --install -k KEYS  # the keys typed as each page waits (| Enter,
                               # ~ Tab, ^ Esc, < > { } the arrows, # Backspace),
                               # and the desktop ends when it closes: tests

## What to install

The **components** are the units the system is built from, in groups:
the system (base, with the kernel, the shell, the libraries and `/etc`;
busybox; ncurses), the desktop and the hypervisor, the services, the
tools (vi, nano, vim, mc, btop), development (the headers and libraries,
the sources in `/usr/src` that the IDE's Code tab uses, `/build`), and
the games, each with its data. Each is a package
(docs/c4ix-packages.md); base and what each one chosen depends on always
come. `c4si` with no answers installs every one.

The **servers** among them -- `sshd`, `c4exporter`, `ftpserver`, `httpd`,
and on the 64-bit system `ce` (the code engine, docs/codeengine.md, whose
own httpd takes the place of `httpd`'s line) -- are each "on at boot" or
not: a line of `/etc/rc`. `sshd` on makes the server's host key on the
disk at install, so the first boot has it. The Go menu's lines
(`/etc/desktop.apps`) of components left out are left out too.

The **versions** are the ways the installed system boots: the entries of
the disk's GRUB menu ("The boot menu", below).

The lists are the system's own, in `/usr/share/install`:

- `components.txt`: one stanza a component (name, group, summary,
  description, what it depends on, the server it is, its paths, `app:`
  lines for the Go menu), made for each disk by
  `src/c4bb/tests/vfs-games.py` from `src/c4bb/fs/c4ix.components.txt`:
  the games and ports that disk has. Where there are packages, the sizes
  are the package index's, so the installers need not wait for the boot
  to finish unpacking.
- `versions.txt`: the entries a disk's menu can have, from
  `src/c4pc/pc/versions.txt`. `src/c4pc/pc/versions.py check`, run as the
  ISO is made, holds their titles to the CD's own entries.

## Where the packages come from

(plan-installer.md 2.9, I5b, 2026-12-24.) Packages from, `source=` in the
answers:

| choice | `source=` | what |
|---|---|---|
| This CD | `cd` (the default) | the CD's packages (`/pkgs`, its INDEX signed) |
| Both | `both` | each package from the CD or the internet repository, wherever it is newer; the CD's where they are the same |
| The internet repository | `net` | every one from the repository, which must then have one for each component chosen |
| (none); in a guest, This system, copied | `copy` | no packages: every file copied from the running system (`c4si --copy`; a hypervisor guest with no CD, unless it chose the repository) |

A component the packages there have none of is left out: it is not
offered and not installed, the rest coming from the packages as ever.
Where it was asked for (`components=all`, or an upgrade's
`/etc/install.conf` naming it) c4si says so, as an `@warn` line with
`--progress` and otherwise on stderr (`c4si: make: make-32 is not among
the packages here, so it is left out`); a dry run says nothing, since
setup and the desktop's installer take a `c4si:` line there for a
refusal. `make` is one: its package is not
published (`pkgs/make.txt`), so neither the CD nor the public repository
has it. Only base, and a component the list says is required, stop the
install where they have no package: from the CD it is then copied, from
the repository refused. (Until 2026-12-27 any such component made a CD
install copy the whole system, with records of base alone and none of the
kernel, and a repository unusable.)

The internet repository is `https://pkgs.jaithe.dev/` unless `repo=`
(setup's `-r`) says another; `ca=` (`-c`) is a file of CA certificates the
repository's must lead to, for a LAN repository with a CA of its own.

**Whatever the source, every disk's `/etc/pkg.conf` asks the public
repository over https** (since 2026-12-26), after the CD's line (a
hypervisor guest's: first), so that `pkg upgrade` reaches the internet on
a PC, in Hyper-V and on the hypervisor's own machine as in a guest.
`repo=http://pkgs.jaithe.dev/` (`setup -r http://pkgs.jaithe.dev/`) makes
it plain http, which is faster and still has every INDEX's signature
checked; `pkg repo --http` does the same later, and `pkg repo --https`
goes back (docs/c4ix-packages.md, "The public repository"). c4si's
`--progress` says `@repo URL` where that line is pkg.conf's first, and
`@repo-after URL` where the CD's comes before it; the installers' last
page says which.

`pkg -R` does the work on the new disk (docs/c4ix-packages.md): it checks
each INDEX's signature against the CD's keys, fetches over https by
`/bin/fetch` (docs/c4ix-tls.md), and checks every package's SHA-256 and
every file's. A package fetched goes into the disk's `/var/cache/pkg` and
is deleted once installed, so the disk needs room for one at a time.
`--progress` says `@fetch NAME KB` before each, and the progress bar
counts what is fetched as well as what is written.

Where the repository's kernel package is the newer one, c4pc and the
kernel it puts in `/boot` stay: the CD's older ones are not copied over
them, and the disk boots the repository's kernel. The disk's
`/etc/pkg.conf` then asks the repository first, with a `ca` line where
`ca=` said one (copied to `/etc/pkg/repo-ca.crt`), and keeps the CD's
line and the public repository's: `pkg upgrade` finds what is newer there.

**The network check** comes first: the installers run it when a choice
with the repository is made, and c4si again before it writes anything.

    c4si --probe-source both|net [--repo URL] [--ca FILE]

    @net card 1
    @net addr 10.4.0.2 0.0.0.0
    @net index 68 https://pkgs.jaithe.dev/
    @net newer 0
    @net ok
    @pkgs 1
    @comp base 17592 0 ...

A network card, up, with an address (c4pc's NIC takes DHCP's at boot:
c4si waits up to 15 s for one; a LAN repository needs no gateway), the
repository answering, and its INDEX's signature good: `@net index` says
how many packages it has for this system's word, and with `both`,
`@net newer` how many of them are newer than the CD's, the ones that will
come from there (the example: the CD newer than everything published,
on 2026-12-24). setup and Install C4IX say the two beside the choice.
Otherwise
`@net error` says why, in pkg's words where it is the repository: no
route to it, the certificate refused and why (expired, the wrong host, an
unknown issuer), the INDEX's signature not good, a component the
repository has no package for. The installers then keep the CD.

## The boot menu

The installed disk's GRUB menu has the entries chosen, not every way
C4IX can boot. Both installers start with the short menu, and so does
`c4si` with no answers:

- **The default and recovery** (`c4si -m short`, `menu=short`): the entry
  it starts -- the desktop where the desktop is installed, else the text
  console; the hypervisor's when installed from its control -- and the
  recovery entry.
- **Every entry** (`-m all`, `menu=all`): every version the system offers
  (`offer: install` in versions.txt).
- **As ticked**: the installers' own list. Ticking or unticking a line
  makes the choice this.

Where an entry shows the desktop, the menu has a "Screen size" submenu,
and those entries start at the size it sets (`$c4pc_gui`).

**Network for the machines**: where the entry it starts is the
hypervisor's, the installers ask NAT only or Bridged:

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
yes` the LAN's): the short menu has only that one, Every entry both.
`c4si -n nat|bridged` (`net=`) says it on the command line.

### Two systems on one disk

(plan-installer.md I6, 2026-12-24.) The 32-bit and the 64-bit C4IX can
share a disk: tick a version of the other word as well, under "Beside it,
the 64-bit system (partition 3)" at the end of the boot menu's list (the
32-bit system under that heading from the CD's 64-bit entry). The presets
never tick those; only a tick by hand puts the other system there. Then:

- **Partition 3** holds the other system, after the swap partition. Its
  share of the room is as its packages are of both systems', and at
  least what they need with room to spare; the summary's Layout says it
  (`@plan ... p3 MB kb3 KB word3 64`).
- **Its packages** are the other word's for the same components (`pkg -R
  /mnt/other --arch ix64`, from the source chosen), a component it has
  none of left out of it and said. Partition 1's hostname, users and
  passwords, `/etc/rc` (the servers on at boot), pkg's repositories and
  `/etc/install.conf` go there too, and each user's home, empty.
- **One menu**, partition 1's, has the entries of both. The other
  system's boot `(hd0,msdos3)/boot/...`, with its own root
  (`--root UUID=...`, partition 3's). The default can be either's.
- **An upgrade** (`c4si -u` from the CD's entry of partition 1's word)
  upgrades both: the other system's packages and `/boot` too, its own
  files kept. `/etc/install.conf`'s `other=64 UUID=...` says the disk has
  both.

c4si offers it (`@other WORD KB` and the other word's `@version` lines in
`--probe`) on a PC's own disk, where the packages have the other system's
base, and for the 64-bit system where the CPU has long mode. A guest of
the hypervisor has one system.

The **recovery entry** ("C4IX recovery: text console, no boot script
(/etc/rc)"; "C4IX 64-bit recovery: ..." on the 64-bit system) is for a
system that does not come up: init's `--single` gives a root shell on the
console and starts nothing else -- not `/etc/rc`, so none of the servers,
no network date, no desktop -- on one processor with the MMU. The disk's
files are all there to put right (`vi /etc/rc`), then `reboot`.

## Upgrading

A disk install brought up to a newer CD's system, keeping what is yours:
the CD's "Upgrade C4IX on a disk (keeps your files)", or at a C4IX prompt
booted from the new CD:

    setup -u
    c4si -u          # hd0; c4si -u hd1; -y asks nothing; -m short|all a new menu

Nothing is erased: no partitioning, no mkfs, the swap partition and the
disk's signature as they were. c4si -u checks first that partition 1 is
ext2 with an installed C4IX's `/bin` and `/etc`, of the running system's
word (a 64-bit install upgrades from the CD's 64-bit entry), with room for
the new files less the ones they replace, and 4 MB more. Otherwise it
says why and leaves the disk as it was.

- **What is yours stays**: `/home`, `/root`, `/etc/rc`, `/etc/hostname`,
  `/etc/passwd`, `/etc/shadow`, `/etc/pkg.conf` (the public repository's line
  added only where it names no internet repository, and not after
  `pkg repo --off`), the SSH host key (`/etc/dropbear`), and any
  file under `/etc` that was changed (an account added) are kept, and only
  the ones the disk does not have are added. Whatever the system does not
  ship stays as it was: the games' settings and saved games
  (`/home/duke3d/duke3d.cfg`), the desktop's settings (`/etc/desktop.cfg`,
  `notepad.cfg`, `ide.cfg`, `machines.cfg`), the hypervisor's machines in
  `/vm`, files of your own anywhere. A file the system ships and you
  edited is the new system's afterwards.
- **The components** are the disk's (its `/etc/install.conf`; every one on
  a disk from before there was a choice). In setup and Install C4IX what
  the disk has is ticked; ticking more adds them, and unticking one takes
  it off (`remove=` in the answers, with packages only): its package's
  files, its data's, its line in `/etc/rc`, nothing of yours. A disk whose system was copied there, not
  installed from packages, gets the packages' records, and no file goes
  for being in the old ones.
- **Modes**: a disk installed before C4IX kept modes has `/root` and
  `/etc/shadow` open to everyone: they get the system's modes, as does
  anything kept whose mode is still the default.
- **Booting**: GRUB's two images are written again (core.img before
  partition 1, boot.img's code into sector 0 with the partition table as
  it is), and `/boot` is the new system's. The menu keeps the disk's
  entries and the one it started (`set default`, where the new menu has an
  entry of that title): a disk that started the hypervisor, bridged or
  not, still does, and its `/vm/images` are updated (`vm images`). A disk
  from before the installer kept a list gets every entry, as it had.

`pkg upgrade` on the running system is the other way up: it brings a new
c4pc and kernel too, and keeps the old ones in the menu
(docs/c4ix-packages.md, "The kernel").

## On the hypervisor

Run in c4pc's hypervisor's control C4IX (the CD's "C4PC hypervisor"
entries), or with `c4si -h`, the disk's menu starts the hypervisor's
entry first -- the bridged one when the control is on the LAN, or as `-n`
or `net=` says -- and the systems Machines makes machines of are copied
onto the disk's `/vm/images` (`vm images`, from the CD): the disk is then
the hypervisor's, needing no CD.

Run in a guest of the hypervisor, c4si writes no GRUB (the hypervisor
starts a guest's kernel itself), needs no CD and makes no swap partition.
Put on the machine's own disk (hd0), at its end it asks the hypervisor
that the machine boot from it, `/` on the partition it made (`--root
hd0p1`), from its next start (`vm boot disk hd0p1`, BOOTDEV): a restart
boots what it installed, and the control's vm.cfg says so too
(`@boots disk`). If the hypervisor itself restarts before the machine
does, the ask is lost: set Boots from: disk in Machines. On a c4pc before
2026-12-21 it says to do that by hand (`@boots ask`).

A guest has no CD unless one is given it (`vm cdrom NAME pc`), so the
components are copied from the running system, or come from the internet
repository where Packages from (`source=net`) says so; `both` is the
repository alone there. The new disk's
`/etc/pkg.conf` asks the public repository (`https://pkgs.jaithe.dev/`)
first, the CD's line kept only where the machine has the CD. A pkg.conf
of the public repository's `http://` line, from before 2026-12-23, is
made `https://` unless `pkg repo --http` chose it (Lodestar still serves
http).
docs/c4pc-hypervisor.md has the rest.

## A persist store, swap, and the disk's size

A disk persist keeps its store on (c4pc's drive 1: a blank disk the ISO
booted with, or one `--store` made) is no block device, so there is no
hd0 at first. `c4si` then names the store's disk instead, warns that the
store's saved files go with it, and after "yes" has c4pc give the disk up
(DISK_EJECT on drive 1: pc/store.c hands its channel and position to
ata.c, and it becomes block device 0); it is hd0 from then on.

A swap partition follows the system's: 512 MB on a disk of 2 GB or more,
else 256, or 0 for none (`c4si -s 0|256|512`, `swap=`, or asked). It is
partition 2, type 82h. c4pc finds it at every boot (the first IDE disk
with one: `c4pc: swap on block device 0's partition 2, 512 MB`), and the
pages C4IX's MMU puts out go there, 8 sectors a page, instead of into
c4pc's own memory. It is smaller, or none, where the system would not
fit beside it.

## c4si on the command line

    c4si [-y] [-h] [-n nat|bridged] [-m short|all] [-s 0|256|512] [hdN]
    c4si -u [-y] [-h] [-m short|all] [hdN]     # upgrade
    c4si -a ANSWERS [--progress] [--dry-run]   # as ANSWERS says, asking nothing
    c4si --probe                               # what there is, a line each
    c4si --probe-source net|both [--repo URL] [--ca FILE]

**Answers** are `key=value` lines (`#` a comment), what the installers
write and the tests use. After an install the disk's `/etc/install.conf`
has them again, with the date and the system's version: an upgrade reads
it.

| key | what |
|---|---|
| `mode` | `install` (a blank disk), `reinstall` (erases one with a system on it), `upgrade` (c4si -u) |
| `disk` | `hd0`, `hd1`...; `disk_sectors=` and `disk_model=`, as `--probe` said them, must still be so, or nothing is written |
| `swap` | 0, 256 or 512: the swap partition's MB |
| `components` | names from `components.txt`, or `all`; base and what each depends on come too |
| `remove` | an upgrade's: components to take off the disk (packages only) |
| `services` | `sshd`, `c4exporter`, `ftpserver`, `httpd`, `ce`: started at boot, from `/etc/rc` |
| `versions` | ids from `versions.txt`: the disk's GRUB menu's entries, in that order |
| `menu` | without `versions=`: `short` (the default) or `all` |
| `default` | the id GRUB starts after `timeout=` seconds |
| `net` | without `default=`: the hypervisor's entry it starts, `nat` or `bridged` |
| `screen` | the desktop entries' size, `1024x768` if none |
| `timeout` | seconds the menu waits |
| `hostname` | `/etc/hostname` |
| `user` | the person's login name (plan-nonroot NR6): a-z, 0-9, `_`, `-`, not root's nor a system user's. Without it the disk has root alone, as before. On an upgrade, added only to a disk with nobody of uid 1000 up (`@people DISK 0`), root's password kept |
| `fullname` | the person's full name, `/etc/passwd`'s fifth field |
| `pwhash` | the person's password's crypt hash (`$5$...`, or `$6$`), never the password: the installers make it with Busybox's `cryptpw` and write the answers 0600 |
| `autologin` | `yes`: the person logs in by themselves at boot (`autologin NAME` in `/etc/c4ix.conf`) |
| `admin` | `password` (the default: `permit persist :wheel` in `/etc/doas.conf`) or `nopass` (`permit nopass :wheel`) |
| `eject` | 1: the CD comes out at the end |
| `source` | `cd`, `both`, `net` or `copy` ("Where the packages come from") |
| `repo` | the internet repository, `https://pkgs.jaithe.dev/` unless said |
| `ca` | a file of CA certificates the repository's must lead to, copied to the disk's `/etc/pkg/repo-ca.crt` |

**`--probe`** says what there is, a line each, for the installers to
draw: `@pkgs 1` (the components come from the CD's packages), `@word`,
`@lm` (long mode), `@hv` (the hypervisor's control), `@bridged`, `@guest`,
`@cd`, then each disk:

    @disk hd1 4194304 rw,parts=0 none QEMU HARDDISK

its sectors; its flags (`rw` or `ro`, `busy` mounted, `store` persist's,
`parts=N`); the system on it (`none`, `c4ix32`, `c4ix64`, or `other`: a
partition table c4si did not make); and its model, from `/proc/diskinfo`.
After a C4IX disk's line, `@had KEY=VALUE` lines from its
`/etc/install.conf`. Then `@comp NAME KB FILES` a component and
`@version ID OK` a version (0: it needs long mode the processor has not).

**`--dry-run`** checks the answers and says what it would do (`@plan ...`),
writing nothing. **`--progress`** makes the install's output lines a
front end reads:

| line | what |
|---|---|
| `@step NAME TEXT` | a stage begins (prepare, copy, configure, finish) |
| `@comp NAME KB` | the copy reaches a component |
| `@fetch NAME KB` | a package being fetched from the repository |
| `@progress KB_DONE KB_ALL FILES PATH` | how far, never going back |
| `@warn TEXT` | something left out, the install going on |
| `@repo URL` | the repository the disk's `pkg` asks first |
| `@boots disk\|ask\|other` | in a guest: the machine boots the disk next, set it by hand, or not its own disk |
| `@done KB FILES DISK` | finished |
| `@error TEXT` | stopped: the disk is as TEXT says |

Every write c4si makes to a disk goes through one function, which
refuses any disk but the one chosen.

## What is on the disk

| sectors | what |
|---|---|
| 0 | GRUB's boot.img (440 bytes), a disk signature, the partition table |
| 1 to 2047 | GRUB's core.img: the BIOS's disks, the MBR's partitions, ext2, multiboot, the menu's commands; its prefix `(hd0,msdos1)/boot/grub` |
| partition 1, type 83h, active | ext2, label C4IX: the whole of `/` |
| partition 2, type 82h | swap, where there is one |
| partition 3, type 83h | ext2, label C4IX64 (or C4IX32): the other word's system, where two were chosen ("Two systems on one disk") |

**From packages.** c4si runs `pkg -R` on the new disk for the components
chosen (a path no component names is base's), which leaves `pkg`'s own
records (`/usr/lib/pkg/records`): `pkg`
knows the disk's packages afterwards. A game's shareware data is a package
of its own and comes with the game. Then c4si copies what the running
system has and no package does, and the person's files (`/home`, `/root`,
the accounts, `/etc/rc`, the hostname) over the packages'.

**By copying** (`source=copy`, a guest), c4si takes `/` as it is, every
directory but `/proc` (the kernel's), `/tmp` and `/mnt` (made empty on the
disk), and the records are c4si's own (`installed-by: install`, its old
name, which every `pkg` knows). Since the minimal root archive
(2026-12-18) the running system has no `/usr/src` and no `/build` unless
they were installed: `pkg install src build` first, from a CD shared with
`vm cdrom NAME pc`.

Either way each file and directory has the mode, owner, group and time
it has in the running system (`/etc/shadow` 0600, `/root` 0700, programs
0755: docs/c4ix-users.md; `/tmp` 01777); a symbolic link is copied as a
link and a FIFO as a FIFO. The ISO's boot disk is compressed (docs/c4pc.md,
"The boot disk, compressed"): c4pc inflates each file as c4si reads it.

**`/boot`** holds what GRUB loads: the menu, `/boot/grub/grub.cfg`, made
from `versions.txt`, and each `/boot/NAME` its `multiboot` and `module`
lines name. There is no boot drive to load: each entry is c4pc and the
kernel, and C4IX's `--root UUID=...`, partition 1's ext2's uuid.

**GRUB's two images** are made when the ISO is (Makefile, c4pc.iso):
grub-mkimage with the modules the menu needs, then pc/grubdisk.py sets
them as grub-bios-setup would for core.img from sector 1 -- boot.img's
boot-drive check made NOPs (a hard disk), diskboot's block list given
core.img's length. They are on the ISO as /boot/grub/c4pc-boot.img and
c4pc-core.img.

## Booted from the disk

init's `--root` (init.c) mounts the partition at `/` before anything else
starts (vfs.c, `vfs_mount_root`). `--root UUID=xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx`
(or `LABEL=NAME`, or `hd0p1`) is the first partition, in the disks' order,
of type 83h whose ext2 has that uuid (or label): the disk boots whichever
number it has, hd1 with another disk before it, or hd0 alone. mkfs gives
each ext2 a uuid from the kernel's random numbers.

What the RAM made at the top already stays in front: `/proc` (the
kernel's) and `/tmp` (the session's, in memory). `/var` is the disk's
(`/var/www`, `/var/lib`), but `/var/log` in it is the RAM's: this boot's
logs, gone at the next. `/proc/mounts` says `hd0p1 / ext2 rw`; `/` is not
unmounted until shutdown, which writes everything and marks it clean.

There is no vfsload: no manifest, no root archive. A program asked for by
its name on the boot drive -- `c4ix-sh.c4r`, which init and the desktop's
terminal start, `c4sc.c4r` -- is `/bin`'s (loader.c, `loader_alias`).
Booted so, a 64 MB machine has 6% of its memory in use at the prompt.

A file written to the disk is the RAM's until its last writer closes it
(docs/c4ix-ext2.md 3). One that grows past 1 MB is written out and let go
of there (vfs.c, `e2_spill`), and a disk's file not in RAM is written
through at once (`e2_write_through`), so a file bigger than the memory can
be written: c4si copies Quake's 18 MB pak0.pak on a 128 MB machine.

## Disks and partitions in C4IX

The kernel reads each disk's MBR (blk.c): its four primary partitions,
not an extended partition's logical ones, nor a GPT. A device is a disk,
hd0 to hd7 (0 to 7), or a partition, hdDpP (8 + 4 * D + P - 1: hd0p1 is
8). A partition's sectors are numbered from its own first, and nothing
reaches past its last. `cat /proc/disks` lists them ("hd0p1 SECTORS rw
START TYPE"); `mount`, `mkfs`, `umount` and `df` take the names.

`cat /proc/diskinfo` says what each disk is, as c4pc found it: "hd0
primary master, QEMU HARDDISK" (the IDE channel and position, and the
model the disk gives), or "hd1 a file of VM 0's: NAME" in a hypervisor's
guest. It is c4pc's BLK_CMD 9 (dev.c). `/proc/cpuinfo`'s flags have `lm`
where the processor has long mode (c4pc's C4I_LM): it can run the x86-64
entries and the 64-bit system.

SYS_BLKIO (255) reads or writes up to 256 sectors of a device from a
task's buffer, through the kernel's own; a disk's sector 0 written reads
its partitions again. c4si is its user.

## Tests

| make | what |
|---|---|
| `test-c4pc-install` | c4si and its answers in QEMU: modes, a person's files through an upgrade, the menu, the dry run, `/etc/install.conf`, setup and the desktop's installer by their keys, and two systems on one disk (each booted, both upgraded) |
| `test-c4pc-instbr` | installs booted in QEMU: the hypervisor's disk, bridged and not |
| `test-c4si-net` | the internet source against test repositories over https: the network check and its refusals (an unknown issuer, an expired certificate, a repository missing a package, one not there), setup's Packages from, Both and the repository alone, a repository kernel newer than the CD's, and that disk booted alone in QEMU; then in QEMU with the hypervisor, the desktop's Packages from (`desktop --install -k`), and a guest's setup and c4si installing from the repository |
| `test-pkg`, `test-pkg-net`, `test-pkg-boot`, `test-pkg-kernel` | the package system under it (docs/c4ix-packages.md) |

## Not yet

- SCSI and NVMe disks: C4IX sees IDE ones (pc/ata.c) and SATA ones (an
  AHCI controller's, pc/ahci.c). A VM's disk must be on one of those
  (VMware's default for some guest types is SCSI); its CD drive on IDE.
- A disk bigger than 2 TB (the MBR's limit), or a UEFI PC.
- persist's store: on a disk with `/` on it, nothing is the store, and
  `persist` (the desktop starts it) says so and keeps nothing; the disk
  keeps everything itself.
- Install C4IX in a guest: its Packages from is the same as setup's,
  but no test drives the desktop there (test-c4si-net drives setup's in
  a guest, and the desktop's in VM 0).

## Measured

2026-11-23, c4pc-host (`--cdrom c4pc.iso --disk FILE`), copying: onto a
blank 1 GB disk, 4,717 files and 299 directories, 216 MB, in 19 s;
e2fsck finds it clean, and debugfs reads /bin/sh, Quake's pak0.pak and
Duke Nukem 3D's GRP back byte for byte. Booted with `--root hd0p1` and no
boot drive: programs run from the disk, a 64 MB machine has 6% in use, an
18 MB file copied there has the same CRC from Linux, files made in one
boot are there in the next, and e2fsck finds it clean.

2026-12-24, from the internet: c4pc-host (256 MB, the CD of c4pc-inst5b
999a8f1b) on a QEMU user network whose port 443 went to the real
`https://pkgs.jaithe.dev/` (its own certificate, its INDEX as published
on 2026-12-19, 68 packages for the 32-bit system). The check
(`--probe-source net`) took 5 s. `source=net` with vi: the kernel (7.4 MB),
base (4.2 MB) and vi (0.5 MB) fetched over https, 36 MB and 78 files on
the disk in 24 s, base the repository's 1-c4.1901 where the CD's is
1-c4.2120. `source=both` with every component: 41 packages, 285 MB and
3,869 files in 38 s, none fetched (`@net newer 0`: this CD is newer than
everything published). e2fsck finds both disks clean.
