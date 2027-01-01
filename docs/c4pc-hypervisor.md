# c4pc as a hypervisor

The user's idea (2026-11-23): a GRUB entry boots c4pc into a mode that
runs several c4 virtual machines of different configurations, with disk
files assigned to them, boots them, attaches to one so that it has the
screen and the keyboard, and detaches again -- an S/390's LPARs, without
the S/390's interface. Stages 1 to 3 are built (2026-11-24); 4 and on
are the plan.

## The shape

```
 PC: c4pc --hv
 ├── VM 0  "control": C4IX from the installed disk (or the CD), its desktop,
 │         `vm`, /vm/NAME/{vm.cfg,disk0.img}
 ├── VM 1  C4IX, 256 MB, its hd0 /vm/one/disk0.img, VM 0's CD drive
 └── VM 2  ...
```

- **VM 0** (the user's answer to Q2: a control C4IX boots first, as Xen's
  dom0) is the machine pc.c boots, with all of the PC's devices. With
  `--hv` it is given a quarter of the memory c4pc would give one machine
  (256 MB at most); the rest is the guests'.
- **The machine manager** (pc/hv.c): a window in every machine's page 0,
  HV_BASE 0x560-0x57c (C4I_HV in the host's info), user mode's where the
  MMU's IOPM allows the devices. A command is its arguments (A0..A3),
  then CMD; RES answers. VM 0 alone makes, starts, stops and attaches;
  any machine may ask its id and name (MYNAME), say its hostname
  (SETHOST), say how it boots from its next start (BOOTDEV: its own,
  never another's) and detach. A command that writes an answer into the asker's memory
  (INFO, LOG, HOST, THUMB, SCREEN, ...) has its buffer, as large as the
  asker says it is, checked first (pc/hv.c answer_buf, dev.c
  dev_dma_probe): a page of a user task's not there yet is its page fault
  before the command does anything, and C4IX runs the store again once the
  page is mapped. A fault halfway, after the command acted, ran it twice
  (SCREEN sent nothing the second time; LOG, HOST and THUMB leaked their
  buffers), so a new command that answers says so in answer_buf.

| CMD | | |
|---|---|---|
| 1 NAME, 2 MB, 3 ARGS | the next machine's name, memory, kernel arguments | VM 0 |
| 4 NEW | its kernel (A0, A1) and boot archive (A2, A3, 0 for none) copied from VM 0's memory: its id | VM 0 |
| 5 START, 6 STOP (A1: at once), 11 DELETE | | VM 0 |
| 7 ATTACH, 8 DETACH, 13 ATTACHED | the screen, keyboard and mouse | 8: any |
| 30 MYNAME | the asker's own name, at A0 in its memory, A1 bytes at most: the name `vm create` gave (or `vm rename`), `control` for VM 0; RES left as it was | any |
| 31 RENAME | guest A0 called the string at A1 from now on: MYNAME's answer, the switch's name, its lease's; -2 if a machine has it | VM 0 |
| 32 SETHOST | what the asker calls itself, A1 bytes at A0: its DHCP lease asks as that; RES left as it was | any |
| 33 INPUT | keys and the mouse typed in Machines' view of running guest A0: A1 1 a key down, 2 up (A2 its code \| modifiers << 16, A3 its character), 3 the mouse at A2's x \| y << 16 with A3's buttons, 4 the wheel, 5 the locked mouse's motion, 6 the view has the keys (A2) or lets go (every key and button let go) | VM 0 |
| 34 VIEW | guest A0's frame count (-1: not running), and at A1 its screen's width, height and flags (1 text, 2 the kept screen, 4 a program has its pointer, 8 paused) | VM 0 |
| 35 VIEWREQ | `vm view NAME`'s ask (A1 1, the name at A0), and Machines' taking it (A1 0) | VM 0 |
| 36 BOOTDEV | a guest: the asker's own boot device from its next start (the machine is the one asking, whatever the arguments hold), A0 1 its disk (no boot archive, `--root ROOT` in place of any `--root`, every other argument kept; ROOT the A2 bytes at A1, letters and digits, or hd0p1 where A1 is 0), 2 its archive again; its restart has it at once. VM 0: the guests' asks not yet in their vm.cfg, "NAME disk ROOT" or "NAME archive" at A0 (A1 bytes at most), its length or 0; A2 1 leaves it asked | any (A0 1, 2: a guest's; else VM 0) |
| 9 STATE, 10 INFO (text into A1, A2 bytes) | | VM 0 |
| 12 DISK, 14 CDROM | extents (A1 the table, A2 how many, A3 sectors); CDROM with none: VM 0's CD drive | VM 0 |
| 15 SEND | bytes (A1, A2) typed at a guest's console | VM 0 |
| 16 THUMB | a running guest's screen scaled to A2 x A3 (at most 640x480), a word a pixel at A1 | VM 0 |
| 22 PLACE | running guest A0 onto the PC's processor A1 (0, or one of the pool's no guest of several CPUs has to itself), from its next slice; `vm place NAME K`. A0 0: the placement, A1 1 auto, 0 off (`vm place auto\|off`) | VM 0 |
| 23 FORWARD | the router's (docs/c4pc-network.md, N4): the PC's outside port A1 to machine A2's port A3; A0 the protocol (6 TCP, 17 UDP), +256 to take A1's forward away; `vm forward tcp 8080 b:80`, `vm forward -d tcp 8080`. INFO for VM 0 adds the router's `nic`, `nat` and `forward` lines | VM 0 |
| 24 NETMODE | machine A0's byte 0 onto network A0's byte 1 (0 nat, 1 lan, 2-7 vm network's, 255 none); on lan A1/A0's byte 2, gateway A2, DNS A3 (A1 0: by DHCP); `vm net` (docs/c4pc-network.md, "Bridged" and "Networks") | VM 0 |
| 26 NETDEF | NAT network A0's byte 0 (255 a new one, or the one named) called the string at A2, A1/A0's byte 1, its way out on (A0's byte 2: 1) or host-only; its index, -1 bad, -2 full, -3 overlapping; `vm network add`, `set` | VM 0 |
| 27 NETDEL | network A0 (2-7, with no machine on it); `vm network del` | VM 0 |
| 28 NETINFO | a line for every network and every port (their counts) into A0, A1 bytes; `vm network`, Networks | VM 0 |
| 49 HOME | machine A0's home drive, B: (made, not started): a tar of A2 bytes at A1 (0: empty), a drive of files the guest writes; vm up gives a C4DOS machine /vm/NAME/home.tar | VM 0 |
| 50 HOMEGET | machine A0's home drive as a tar into A1, A2 bytes there: its size (A2 0: the size alone), -2 more than A2 | VM 0 |
| 51 HOMEGEN | how many times machine A0's home files changed since HOME: `vm home` writes home.tar when it moves; -1 no home | VM 0 |
| 52 TASKS | a guest's tasks, for vmtop (docs/c4pc-vmtop.md). A guest (its kernel): A1 0 asks whether VM 0 wants them (1, 0); else a task record of A1 bytes (64 to 24576) at A0 put into its own slot, checked and its names cleaned: 1 still wanted, 0 not, -1 refused (not a record, a length out of range, within 250 ms of its last put); RES left as it was. VM 0: guest A0's last record behind the hypervisor's 32-byte header (its state and word, when put, now) into A1, A2 bytes there (32 at least): the bytes; the guest wanted for 5 s and woken | any (a guest's own; else VM 0) |

- **Every processor**: under `--hv` c4pc starts all the PC's processors.
  VM 0's CPUs have the first (`--cpus N`; 2 of 4 or more when it does
  not say, else 1), each on one of its own (par.c), and
  the machines the rest (hv.c's pool: "c4pc: hv: the machines on
  processors 4 to 7"): a guest goes to the pool's processor with fewest
  on it, whose worker (guest_ap) runs its guests' slices of 4 ms in turn
  and naps until the soonest wakes or it is kicked (started, resumed,
  typed at, stopped). A guest of several CPUs has as many of the pool's
  processors to itself when that many have nothing on them (claim): par.c,
  its own instance, CPU k on processor procs[k] (par_start_on), its CPU 0
  run by its first processor's worker, which answers the others' requests
  while it naps or parks (par_after, par_wait0), and the others given to
  theirs as a job (par_ap_take). At its halt they leave their loops
  (par_shutdown, par_aps) before its memory goes; a pause holds them
  (par_pause). With too few free, its CPUs take turns on one (smp.c), and
  the log says so; with every processor another's alone, a guest runs on
  processor 0 in turn with VM 0, said too. On a PC
  of one processor, or with VM 0 on all of them, the guests run on
  processor 0 in turn with VM 0, a slice of each after each of VM 0's
  and while VM 0 naps (hv_run). A guest naps as VM 0 does, on the real
  clock. Each has its own arena, display (drawn off screen unless
  attached; its screens and Alt+Tab its own, but no modes: it is scaled
  into VM 0's), drives, sound card (heard while attached) and console
  (the serial line's, a line at a time, "vm1 NAME: ...": under an idle
  prompt of VM 0's, which since 2026-12-13 waits with the typed line on
  it, and whole, in that line once a key is typed, pc.c con_put_); no
  swap of the
  host's. Their accelerators hold their writes in their processor's
  place (accel.h acc_k), apart from VM 0's CPUs.
- **Moving a guest** (2026-12-03, `vm place NAME K`, PLACE): a running
  guest of one CPU, or of several taking turns, goes to processor K --
  0, where it runs in turn with VM 0, or a pool processor no guest of
  several CPUs has to itself -- from its next slice. A slice is one
  processor's at a time (hv.c slice_take: `on`, the processor running
  it, taken by compare-and-swap), so the old processor finishes the
  slice it is in (4 ms at most) and the new one starts the next; its
  accelerators' place (acc_k) is set at each slice's start, their holds
  lasting one operation. A guest whose CPUs have processors of their
  own stays put. Processor 0 runs a guest's slice without the device
  lock, as the pool's do (it held it before, and every other machine's
  devices waited out the slice). INFO's `processor`/`cpuproc0` follow;
  VM 0's INFO counts `sliceswaited`, slices skipped because the guest
  was still running elsewhere. `make test-c4pc-place` moves one seven
  times, four while it pings another, and every reply comes.
- **A display's rings, counted** (c4pc-dispwatch, 2026-12-31). INFO has
  `ring COMMANDS WORDS EVENTS WORDS` for VM 0 and for each guest with a
  display: the commands drawn and the words they came in, the events put
  and theirs. The guest's own counts of words never stop rising: the
  control on Cyron passed 2^31 after about a day, mostly its screen
  saver (about 20 presents a second, against 2 at rest). The host read
  and wrote them as 32 bits then, and the desktop drew nothing again.
  It now takes them whole, and keeps its own place in each ring;
  `make test-c4pc-ringwrap` draws past 2^31 and 2^32. `vm info 0` also
  says who has the control's display (`display holder ...`, from its
  kernel's DISP_INFO, include/display.h).
- **Where an attached game runs best** (2026-12-03, measured with `vm
  place` before choosing a policy; QEMU with KVM on helios, 4 processors:
  VM 0 on 0 and 1, the pool 2 and 3; `~/gate/hvplace/meas.sh`). Guest g
  plays Blood's demo loop, attached; h plays Duke 3D's; the 30 s
  reports' frames a second and instructions a second, g's:

  | g's place | h | VM 0 | Blood fps | g's M inst/s |
  |---|---|---|---|---|
  | processor 2, alone | none | idle | 20-31 | 104-112 |
  | processor 2 | Duke 3D on 3 | idle | 19-20 | 89-94 |
  | processor 2, h beside it | Duke 3D on 2 | idle | 4-5 | 32-48 |
  | processor 0 | Duke 3D on 3 | idle | 15-18 | 85-88 |
  | processor 0 | Duke 3D on 3 | Duke 3D | 4 | 42-44 |
  | processor 2 again | Duke 3D on 3 | Duke 3D | 16-20 | 85-87 |

  In QEMU, processor 0 is no better than a pool processor of the game's
  own: a little worse with VM 0 idle (its loop, the screen and the
  mixing share it), and half the speed with VM 0 busy. What costs most is
  a processor shared with another busy guest (a quarter of the frames),
  then the device lock: with h busy, g's processor waited for it 12-18%
  of the time. So far, then, the attached machine is best given a
  processor to itself, not processor 0; whether VirtualBox or VMware,
  where processor 0 was seen to matter, say otherwise is still to be
  measured there.
- **The placement** (2026-12-03, from those numbers; `vm place auto`,
  the default, or `off`): the attached machine has a pool processor to
  itself. Attaching one moves it to an empty pool processor if there is
  one; else it keeps its own (or takes the quietest) and the others on it
  move to the quietest of the rest (processor 0, in turn with VM 0, when
  the pool has no other). At every attach, detach and halt the rest are
  spread again: while a processor (0 counting VM 0 as one) has two more
  machines than the quietest pool processor, one moves there. A machine
  started meanwhile goes beside the attached one only if nothing else is
  left (pick_cpu). Guests whose CPUs have processors of their own
  (`claim`) are left alone, and so is everything with `vm place off`
  (VM 0's INFO: `placement`). `make test-c4pc-place` checks it: c attached
  beside a gets its processor alone, nothing moves with the placement
  off, and a halt spreads the rest back.
- **The device lock**: with a pool, what the machines share is one
  processor's at a time (engine.c eng_lock_fn, pc/ap.c pc_lock): every
  machine's device registers, rare opcodes (OPEN, READ, PRTF ...) and
  console, c4pc's own console, the screen and the sound card's mixing.
  Their scratch buffers, the font cache, the drives' caches and the IDE
  disks are the PC's, not a machine's; the instructions between run side
  by side. The lock is taken again by the processor that holds it, and
  a fault out of a device (a DMA a task's space refuses), which jumps
  past the unlock, gives it back at the catch it lands in (mmu.c's,
  par.c's). A guest that halts on its processor is finished on processor
  0 (hv_run: the screen given back, its memory freed, a restart).
- **A guest's frames** are drawn and shown by its own processors, not
  processor 0's: a CPU of several reaches the display's registers itself,
  under the lock (engine.c AP_DEV; without the lock, as with VM 0 alone,
  they are still asked of CPU 0), and an attached guest's frame goes onto
  the screen from the processor that presented it (gui.c's
  gui_frame_hook, pc.c guest_frame); processor 0's display_tick finds it
  there. Every processor takes the boot processor's PAT as it starts
  (pc/ap.c), so the framebuffer is write-combined on each. BLIT8 and
  FBFLIP scale by a column table, a repeated row copied, not two
  divisions a pixel. In QEMU on 4 processors (2026-11-26), frames a
  second before and after: Quake's attract loop in a 1-CPU guest 30-34
  to 34-38, on a 2-CPU guest's CPU 1 29-34 to 34-38, in VM 0 27-31 to
  31-35; Doom's in a 1-CPU guest 38-39 to 44, in VM 0 36-37 to 41-42.
  What is left of a frame is the game's own instructions.
- **The 30 s report** (with a pool, on c4pc's log): the device lock's
  share held and waited for, each processor's; frames a second the screen
  showed (and whose) and each machine's display drew; each guest's
  instructions a second and how its sound kept up.
- **VM 0's commands** read and write its memory through the machine of
  the CPU that asked (with VM 0 on several processors, CPU 0's machine
  had another task's space: a guest started with another's arguments).
- **Disks (Q3: images on the disk)**: a guest's hd0 is a file on VM 0's
  ext2, read and written where it lies on the PC's IDE disk: C4IX's
  SYS_FMAP (257) says where a file keeps each block (the disk, the
  sector, sectors a block), `vm` gives the hypervisor the file as
  extents (its first sector in the image, the disk, the first sector
  there, how many), and the guest's block device (hv.c xmap) reads and
  writes the PC's disk directly -- no turn of VM 0's, no copy. The image
  must have all its blocks (`vm mkdisk` writes them) and VM 0 must leave
  it alone while the guest runs. An ISO file can be a guest's CD the same
  way, or VM 0's own CD drive is shared (`cdrom pc`): a guest booted from
  VM 0's archive has the minimal root archive (headers and libraries,
  docs/c4ix-design.md, 2026-12-18), and installs `src`, `build` and the
  rest from that CD with pkg, as the PC does. IDE disks are
  LBA48 to 2 TB in c4pc (ata.c) and C4IX counts sectors in an int (1
  TB); an image's size is an int at the 32-bit word (2 GB) until `vm`
  is built with C4IX_LFS. SCSI is a much later goal.
  The PC's own disk may be far bigger than 2 GB: install, the control
  C4IX's ext2 and the guests' images on it were checked on a 20 GB IDE
  disk (2026-11-24; mkfs gives an inode to every 64 KB past 16 GB, 16 KB
  past 1 GB). **Later**: guest images of 2 GB or more (`vm mkdisk`
  refuses them now) -- `vm` and the kernel's file positions with
  C4IX_LFS at the 32-bit word, as docs/c4ix-lfs.md has it.
- **Attach and detach (Q5)**: `vm attach ID`, or Machines' Full Screen;
  Ctrl+Alt+Home, Full Screen's "Back to Machines", or `detach` in a C4IX
  guest, gives VM 0 back the screen. A detached guest runs on headless.
  Ctrl+Alt+Home is the PC's only while a guest is attached: with none, it
  is a key of VM 0's (Machines lets go of a machine's view with it).
  Ctrl+Alt+F1/F2 and the rest are the PC's keys as before.
- **Sound (Q6)**: a guest has a card of its own when VM 0 has one (since
  2026-11-24), and the card under them plays the attached guest's mix
  (or that of one whose view holds the keys), VM 0's while none is
  (hv_snd_fill).
- **Boot and settings (Q7)**: GRUB's "C4PC hypervisor" entries (on the
  ISO since 2026-12-22 a submenu: any PC, an x86-64 PC, and the 64-bit
  system's, each NAT or bridged; docs/c4ix-install.md, "The CD's menu") -- on the
  ISO, VM 0 from the CD; on an installed disk, VM 0 from the disk, and
  `-e vmd`. /vm/NAME/vm.cfg, a line each: kernel FILE, boot FILE (- for
  none: a machine that boots from its own disk, `args --root hd0p1`),
  mb N, mmu yes|no (yes if it does not say), disk FILE, cdrom FILE|pc,
  args ... (none: the text console), autostart yes|no, system NAME.
  `vmd` (vm under another name) starts every machine whose vm.cfg says
  autostart, in the order its `order N` lines say (1 first; `vm order NAME
  N`, `-` for none), those with none after them, each lot by name. The
  order they start in is the order of their slots, so of their ids and
  their addresses inside (10.4.0.ID+1); before 2026-12-27 it was /vm's
  directory order, which ext2 does not keep alphabetical, so a new
  machine with autostart could move the others (Cyron's dos, made later,
  took vm1 from web). A `forward tcp|udp PORT PORT2` line (`vm forward
  tcp PORT NAME:PORT2 --keep` writes it) is put back by `vm up` each time
  the machine starts, to the address it has then: a forward goes to an
  address, which an id that moved would leave pointing at another
  machine, or none. `vm forward -d` takes the kept line away too.
- **The 64-bit hypervisor (2026-12-20)**: GRUB's "64-bit hypervisor, NAT"
  and (since 2026-12-22) "64-bit hypervisor, bridged" entries boot c4pcw64.elf `--hv` with the 64-bit kernel and
  disk (`c4ix64.c4r`, `disk64.tar`). VM 0 is then the 64-bit C4IX, with
  `vm`, `vmd` and `detach` on its disk, and its machines are 64-bit by
  default -- and 32-bit ones too since plan-mixedword ("Two words",
  below): `vm create ... bits=32|64` says the machine's word; without it,
  the hypervisor's own. c4pc.elf's and c4pc64.elf's hypervisors run
  32-bit machines alone (bits=64 is refused there, saying which hypervisor
  runs it). At 64 bits `vm create` makes each system of 64-bit words
  (the table below): C4IX (c4ix, c4ix-text, or an ISO's C4IX) of
  `/vm/images/c4ix64.c4r` and `c4ix64.tar`, which `vm images` copies from
  the disc's `/boot/c4ix64.c4r` and `/boot/disk64.tar`, and C4KE and C4DOS
  of `c4ke64` and `c4dos64` (2026-12-22), from its `/boot/images` (it
  copies only the systems of its hypervisor's word). C4KE's 64-bit root
  is its own archive, laid out as disk.tar carries the 32-bit one;
  C4DOS's is its 64-bit BUILD floppy (c4dos-build), with no grin or games,
  which are 32-bit only. Linux on OpenRISC is libjs's, and c4pc.elf's and
  c4pc64.elf's ("Linux on OpenRISC 1000" below).
  Machines' Create VM offers the 64-bit systems there. Installed, a 64-bit machine boots from
  its disk as a 32-bit one does (`boot -`, `args --root hd0p1`). An
  installed 64-bit disk's menu can have the hypervisor as `hv64`, or
  `hv64-bridged` with the control on the LAN (versions.txt): the installer makes it the first when it runs in the
  64-bit hypervisor. `--hv` needs `--gui` (the entries give it): c4pc
  starts the hypervisor with the display. make test-c4pc-ce makes two
  64-bit machines with `vm create ... bits=64`, installs them and runs the
  code engine on them, in QEMU (docs/codeengine.md).
- **Starting (2026-12-06)**: `vm up` reads the machine's kernel (1 MB)
  and maps its disk, swap and boot archive where their files lie, with
  SYS_FMAP's runs: a call a run of blocks one after another on the disk
  (ext2_fmap_run reads an indirect block's slots in a row), not a call a
  block. The hypervisor reads the boot archive (C4IX's is 90 MB) from the
  disk itself (`C_BOOTMAP`), a chunk at a time under the disks' lock,
  after a sync; only an archive on no disk (a CD's) is still read by `vm`
  and copied out of VM 0's memory. Before, a 2,000 MB disk and 256 MB of
  swap were 577,000 calls and a minute at VirtualBox's pace before the
  machine started, and a guest made at VM 0's boot once got a copy of the
  archive with no manifest (it halted at once: "vfsload: cannot open
  c4ix.vfs.txt"). Measured in QEMU (KVM), a 1,000 MB disk and 256 MB of
  swap: from made to the guest's desktop 15.2 s before, 4.3 s after.
  `vm up` on a machine made already and halted makes it again from its
  files; `vm start` starts it as it was made.

## Two words (plan-mixedword, 2026-12-26)

c4pcw64.elf's hypervisor runs 32-bit machines beside its 64-bit ones, so
the 32-bit systems -- C4DOS with grin and the games, the 32-bit C4IX's
desktop -- run under the 64-bit control C4IX. `vm create NAME MB [DISK_MB]
SYSTEM bits=32` makes one (Machines' Create VM lists them after the 64-bit
systems, "C4DOS 32-bit, grin and the games" and the rest; hvweb's form has
a Word), from the 32-bit images in /vm/images, which vm copies from the
C4PC disc the first time a machine of that word wants them (`vm images
--all-words` copies both words' at once; `c4si -h --all-words` onto an
installed disk). vm.cfg says `bits 32`; `vm info` and INFO say each
machine's `bits`, and HOST's `words 32 64` says the hypervisor runs both.

- **How**: the word is the engine's, fixed when it is compiled (c4pc.h's
  `word`), so c4pcw64.elf carries the engine twice: its own, and the
  engine's modules (engine, mmu, smp, par, accel, cxcrypt, cxpub, fpu,
  fmt, dbg and the games' accelerators) built again at the 32-bit word
  (`C4PC_WSECOND`) with every name they define made `w32_...`
  (tools/c4pc-w32.sh, `.c4pc/w32.o`) -- the 32-bit machine c4pc64.elf runs,
  built for x86-64. A guest's engine is its kernel image's word (its
  header's byte 4), chosen at C_NEW (hv.c eng_for).
- **One of everything else**: the devices (dev.c, gui.c, snd.c, net.c,
  cdrom.c), the platform and the hypervisor are one copy, every machine's:
  the disks' queue, the switch, the screen and the device lock are the
  PC's. A machine is laid out the same at either word (struct machine's
  words are `wfield`, 8 bytes in the 32-bit copy too, its CPU-local window
  padded), and what of it is its word's -- the MMU's walks, its debugger's
  watch, its clock -- the devices reach through its engine's table
  (`struct engops`, `eng_of`: the guest's by its id). The rings, palettes
  and frames gui.c reads are the machine's words, 4 or 8 bytes. The
  copy's build fails if it defines a name not its own or reaches the
  64-bit engine's.
- **The 64-bit engine is unchanged**, to the instruction: every function
  of its modules compiles to the same bytes as before plan-mixedword
  (~/gate/mixedword/objsum.sh, each milestone).
- **Speed** (*measured* 2026-12-26, QEMU with KVM on helios, 4 processors,
  helios busy with other work, load 4 to 8; each a busy shell loop in a
  text guest, its k instructions a second from the 30 s reports, two runs
  each, the old and the new taking turns; ~/gate/mixedword/speed.txt):

  | | before (ae77327b) | c4pcw64.elf with both engines |
  |---|---|---|
  | a 64-bit guest, c4pcw64.elf | 133-140M | 128-145M |
  | a 32-bit guest: c4pc64.elf's (before), c4pcw64.elf's bits=32 | 142-157M | 157-160M |
  | Doom's demo in a 32-bit C4IX guest, attached, frames a second | 49-50 (load 5); 36-47 (load 7-8) | 47 (load 5); c4pc64.elf's 41-43 (load 7-8) |

  The 64-bit engine is the same code, and its guests run as fast; a
  32-bit guest of c4pcw64.elf's runs as c4pc64.elf's does. Doom's frames
  moved with helios's load more than with the build: a closer number wants
  a quiet machine. The second engine adds 340 KB of code (c4pcw64.elf's
  text 978 KB -> 1318 KB) and nothing to a machine.
- **Games** (X6): where the hypervisor runs 32-bit machines, the control
  C4IX's desktop has a **Games** icon, after Machines: `vm games` makes
  machine `games` the first time (a 32-bit C4IX at its desktop, 384 MB,
  from its archive with the games in it, no disk of its own; `vm create
  games 384 0 c4ix bits=32`), starts it (or resumes it) if it is not
  running, and Machines shows it in its view, holding the keys. `vm games
  --dos` does the same with machine `games-dos`, the 32-bit C4DOS (grin,
  and the games in \GAMES; `vm create games-dos 0 0 c4dos bits=32`), which
  was `games` itself before 2026-12-27 (a machine made then keeps its
  vm.cfg: `vm delete games -y` and `vm games` make the C4IX one). Either way
  -- play there, or Full Screen. A guest is heard while its view holds the
  keys, as an attached one is (hv.c hv_snd_fill). The games are not VM 0's
  own: a 64-bit C4IX runs 64-bit programs alone, and they are 32-bit.
- **Tested** by `make test-c4pc-mixed` (QEMU/KVM, 3 minutes): b, 64-bit,
  and a, 32-bit (vm create ... bits=32, the 32-bit systems copied from the
  disc), up together, INFO's bits 32 and 64; a's disk written and read back
  after its restart; each pings the other; Doom in a, attached (47 frames
  a second); and two guests of 2 CPUs at once, one of each word.

## The systems, and installing the hypervisor

`vm create NAME MB [DISK_MB] [SYSTEM]` makes a machine of one of four
systems, their kernels and boot archives in /vm/images. MB 0 is the
system's memory (below). DISK_MB is its disk image's size, 0 for none;
left out, a C4IX machine (its desktop, its text console, an ISO) gets
2048 MB, sparse (Sparse images, below: it costs VM 0's disk only what
its guest writes), and C4KE and C4DOS none; in the browser 2047 MB,
HOST's diskcap there (libjs's kernel keeps a file under 2 GB). Where the
hypervisor holds no sparse disk's writes (an older c4pc, or libjs's with
no PC disk) the default is none, as it was. A NAME a machine
has already is refused ("there is a machine NAME already"), and so is
one another `vm create` is making at the same moment: /vm/NAME is made
first, by the kernel's mkdir, which fails on one that is there, so of two
at once only one goes on. `net=NET` puts it on a network (nat, the
default; lan; none; or one of `vm network`'s), as `vm net` would:

| SYSTEM | what it is | its files | memory |
|---|---|---|---|
| c4ix (the default) | C4IX's desktop | c4ix32.c4r, c4ix.tar | 256 MB |
| c4ix-text | C4IX at its text console | c4ix32.c4r, c4ix.tar | 128 MB |
| c4ke | C4KE, at c4sh | c4ke32.c4r, c4ix.tar | 128 MB |
| c4dos | C4DOS: grin, and the games in \GAMES | c4dos32.c4r, c4dos.tar | 256 MB |

**C4DOS's home drive, B:** (2026-12-27). C4DOS's disk says `DRIVES.SYS
HOME=B:`; the page keeps B: in the browser, and a hypervisor guest had A:
(its archive) and the CD alone, so DOS said `HOME=B: cannot be written` and
put what it saved on its RAM disk, gone at its next start. vm up gives a
C4DOS machine `/vm/NAME/home.tar` as B: (HOME: none there yet, an empty
one; vm.cfg's `home FILE` another file, `home none` none), and starts `vm
home NAME` beside it, which writes the file again two seconds after its
files change (HOMEGEN, HOMEGET), as the machine halts, and as VM 0 shuts
down (which waits for it). The file is written whole as home.tar.new and
renamed over the old, so a power cut leaves one or the other. vm up takes
the files once more before it makes a halted machine again. Its memory is
what the guest writes (64 MB at most), held by c4pc while the machine is
made. An older c4pc knows no HOME: vm says so, and DOS has no B: there.
`make test-c4pc-doshome` (QEMU/KVM) boots a C4DOS whose AUTOEXEC types
B:SEEN.TXT and then writes it: nothing the first time, boot-mark the
second, and home.tar on VM 0's disk read back holding it.

On the 64-bit hypervisor (c4pcw64.elf), the same systems of 64-bit
words:

| SYSTEM | what it is | its files | memory |
|---|---|---|---|
| c4ix (the default) | C4IX 64-bit's desktop | c4ix64.c4r, c4ix64.tar | 256 MB |
| c4ix-text | C4IX 64-bit at its text console | c4ix64.c4r, c4ix64.tar | 128 MB |
| c4ke | C4KE 64-bit, at c4sh (its userland, sources and vfsload) | c4ke64.c4r, c4ke64.tar | 128 MB |
| c4dos | C4DOS 64-bit: its BUILD floppy (BUILD, LADDER, mandel, rps, raycast, c4, c4m) | c4dos64.c4r, c4dos64.tar | 256 MB |

or an ISO file: C4IX's desktop with that ISO as its CD. /vm/images comes
from the C4PC disc (its /boot/c4ix32.c4r and disk.tar, and its
/boot/images: C4KE's kernel, C4DOS's kernel and its page's disk with
the games, libjs/images/dos, compressed as disk.tar is), copied by `vm
images` -- which vm create and vm up run themselves the first time a
file is not there -- so that machines start with no CD in the drive.
(Before, vm create named the disc's own files, and a machine would not
start once the CD was out.) C4KE has no games of its own: the games are
C4IX's, C4DOS's and the bare machine's.

A machine with no display ring (C4IX's text console, C4KE, C4DOS before
grin) has a text screen of its own (pc/vterm.h, as the PC's console):
Machines shows it, and attached, the PC's screen is it and the keyboard
types to it, as a terminal (echo, backspace, ^C, ^D).

**Installing the hypervisor** is c4si (the installer), run in the hypervisor's
control C4IX (the CD's "C4PC hypervisor" submenu, then the Install
C4IX icon, or `c4si` in a Terminal). Run there, c4si makes the
disk's menu start the hypervisor's entry by default (GRUB's `set
default` by its title; NAT or bridged as the installers' Network says,
docs/c4ix-install.md, "The boot menu") and copies /vm/images onto the disk (`vm images
/mnt/install/vm/images`); `c4si -h` does so from any entry. The disk
then boots the control C4IX from itself, vmd starting the machines that
say autostart, and needs the CD no more. Run in a guest, c4si puts C4IX
on the guest's hd0 with no GRUB and no CD (the hypervisor starts a
guest's kernel itself); then the machine's Options, Boots from: disk
(boot -, args --root hd0p1 ...) and it starts from its own disk, every
change kept.

## Linux on OpenRISC 1000

`vm create NAME 64 0 linux-openrisc1000` makes a machine that runs Linux
5.8 on an OpenRISC 1000: our build of jor1k's kernel (mainline 5.8 by
jor1k's 2020 recipe, `src/c4pc/or1k/kernel`; `make or1k-kernel`) and
jor1k's files (as the page's `?system=linux-openrisc1000` boots them), with
our own build of their gcc and binutils (`src/c4pc/or1k/gcc`, `make or1k-gcc`),
on c4or1k (`src/c4or1k`, a C
port of jor1k's emulator), which is compiled into c4pc.elf and c4pc64.elf
(`pc/hvor1k.c`; plan B, 2026-12-09 to 12-24). It is not a c4m: hv.c's
guests have a kind, and a Linux one has no machine of its own.

- **Its files** are the C4PC disc's `/boot/or1k` (`make or1k-set`, from
  andrakis/c4-or1k-sysroot): `vmlinux.gz`, two sets of files for its 9p
  root -- `full` (bash, gcc, perl, python, ruby, git, vim, X, SDL, the
  games; 7028 files, 288 MB unpacked, 111 MB on the disc) and `base`
  (busybox and /etc) -- and `NOTICE` (the licences, and a written offer for
  the GPL sources). Each file of a set is gzipped on its own
  (`mkbootfs.js --packed`), and is read from the disc and unpacked the
  first time Linux opens it; what it opens stays in memory. vm.cfg's
  `args fs=full` (vm create's) or `fs=base` chooses. `vm images` (and c4si)
  copies `/boot/or1k` to `/vm/images/or1k` too; vm up then gives the
  hypervisor that copy's extents (`C_OR1KMAP`), and the machine starts with
  no CD in the drive.
- **Its console** is UART 0: `vm send`, `vm log` and `vm log NAME`, the
  "vm1 NAME: ..." lines on the serial line, and its text screen in Machines.
- **Its display** is jor1k's framebuffer (OpenCores' ocfb, 640x400, 16 bits)
  and keyboard. Machines shows the framebuffer once Linux has drawn on it
  (X and SDL programs; the kernel has no framebuffer console), its text
  screen before, and its keys go to the keyboard (or the console while the
  text screen shows); tty1 has a shell of its own. It is shown in Machines'
  window; `vm attach` refuses it.
- **Its network** is its ethoc on the switch, as a C4IX machine's card: nat
  (10.4.0.ID+1) unless `vm net` says otherwise. Its udhcpc's lease comes
  from the switch, which answers DHCP for the NAT networks' ports.
- **Its /home** is a disk of its own (`/vm/NAME/home.img`, the Hard disk
  field, "/home disk" in Machines; 128 MB when vm create says 0), sparse
  as a C4IX machine's disk is (Sparse images, below; `--full`, or Sparse
  image unticked, writes it whole): Linux's mke2fs costs VM 0 some 2 MB of
  it. virtio-blk `/dev/vda` in Linux. Its first start makes it ext2 and copies the set's
  /home/user in; later starts mount it. Everything else (/, /usr, /tmp) is
  fresh at each start.
- **Its time** is real: its tick timer counts at 20 MHz of the real clock,
  and when Linux dozes its turn ends until the next tick is due, so an idle
  shell costs little.
- **Paused** (`vm pause`, Machines' Pause; or by its sparse /home, below),
  its turns are not run and its clock stops: at `vm resume` its tick
  timer goes on from where it was, so its uptime does not jump and the
  ticks it missed do not come at once (its date is behind by the pause
  until something sets it). Lines sent and keys typed meanwhile wait for
  it; a frame for it waits on the switch until its port's queue is full.
  `vm stop` of a paused one resumes it to stop it.
- One runs at a time ("one Linux on OpenRISC at a time for now": c4or1k's
  state is its files' globals), a paused one too. It has one CPU.

`make test-c4pc-or1k` (`src/c4pc/tests/test-c4pc-or1k.sh`, QEMU with KVM, about 10
minutes) checks it: b1 alone with `--or1k`, b2 vm create/up/send/stop, b3
idle and real time, b4 the network, b5 the framebuffer and keys, b6 the
full set from the CD and from VM 0's disk, b7 /home kept, b8 vm pause and
vm resume (its clock stopped, its console and network waiting), b9 a
sparse /home filled with VM 0 near full: paused, resumed, its file whole,
e2fsck clean.

## Using it

```
vm create dos 0 0 c4dos   # /vm/dos: C4DOS (the systems copied to /vm/images from the CD, once)
vm up dos                 # made and started
vm list                   # the machines (vm ls, or vm alone): below
vm create one 256 1024    # /vm/one: C4IX's desktop, and disk0.img of 1 GB
                          # (vm create one 256: 2048 MB, sparse; 256 0: no disk)
vm up one
vm attach one             # its screen: Install C4IX onto its hd0, then shut it down
                          # (Ctrl+Alt+Home: back to VM 0's)
                          # vm.cfg: boot -, args --root hd0p1 --desktop --no-top, autostart yes
vm up one                 # from its own disk now; and at every boot by vmd
vm log                    # c4pc's log: its own lines, and the guests' consoles
vm log one                # one's console alone, its last 16 KB as the hypervisor keeps it (what it printed)
vm helper one             # its sparse disk's helper started again, if it is not running (vm info one says)
vm send one ls /          # a line typed at its console; its output is the serial line's
vm ssh one on -s          # its SSH server on, keys only, this machine's keys given it (docs/c4ix-ssh.md, S4)
vm stop one               # SIGTERM: it shuts down (-f: at once); vm delete one
vm help                   # the usage
```

**`vm list`** (`vm ls`, or `vm` alone) prints a line for each machine,
VM 0 (the control) first, then each folder in `/vm` with a vm.cfg in
its name's order, up or not, then any the hypervisor has that `/vm` has
not (`vm new`'s):

```
ID  NAME     STATE    WORD  MB     DISK            NET                 AUTOSTART
0   control  running  64    1024   hd0 49152 MB    lan 192.168.1.23    -
1   db       running  64    256    2048 MB sparse  nat 10.4.0.2        yes
-   web      stopped  64    384    2048 MB sparse  nat                 yes
```

- **ID** is the hypervisor's (`vm info ID`), `-` for a machine not up
  since VM 0 started. **STATE** is running, paused or stopped.
- **WORD** is its kernel's (vm.cfg's: c4ix64.c4r 64, c4ix32.c4r 32, the
  host's systems the hypervisor's). **MB** its memory: INFO's when up,
  else vm.cfg's.
- **DISK** is vm.cfg's image: its size, sparse while VM 0's disk has not
  made all of it, else full (`vm info NAME` says how much is made); VM
  0's is its hd0.
- **NET** is the network (nat, lan or a network's name, `vm net`), with
  the address its card was given where it is up; vm.cfg's when not.
- It reads INFO and the vm.cfg files, on c4pc's hypervisor and libjs's
  alike (test-hv).

*Measured* in QEMU with KVM (~/i386probe/hvtest.sh): VM 0 from the boot
disk with the ISO in its CD drive and a blank 2 GB disk; `mkfs hd0`,
`vm mkdisk /mnt/hd0/g1.img 64` (17 extents), a guest of 128 MB from the
CD's kernel and boot archive with that image as its hd0, its desktop
running 11 s after `vm start`; in the guest by `vm send`: mkfs hd0,
mount, a file written; attach (Ctrl+Shift+Esc opened the guest's System
Monitor: 126 MB, the guest's), Ctrl+Alt+Home (VM 0's desktop, whole);
stop, start again, mount: the file read back from the image.

**Sparse images** (plan-2gb A5, 2026-12-25). `vm create`'s disk image is
sparse: its size set and no block written (SYS_FTRUNC64), so a 200 GB
machine costs VM 0's disk what its guest has written. It may be as long
as a file on VM 0's disk can be: 4 TB with 4 KB blocks (mkfs's from 512
MB), 16 GB with 1 KB blocks (smaller disks); past that `vm create` says
so. `--full` (Machines: Sparse image unticked) writes it whole as before,
and is as long as a file on VM 0's disk can be with its blocks (16448 MB
at 1 KB blocks; at 4 KB, what VM 0's disk has room for: past that, the
zeros stop with "the disk is full" and the machine is not made); on a
kernel without 64-bit file positions, 2047 MB at most. With no DISK_MB a
C4IX machine's image is 2048 MB, sparse (`--full` with no DISK_MB: 2048
MB written whole); swap images are always whole. A Linux on OpenRISC's /home is sparse too
(plan or1k-sparse, 2026-12-26), and is paused for as a C4IX machine is.

- A guest's write into a 64 KB piece of its image that VM 0's file has no
  blocks for yet is held by the hypervisor, in a buffer of that piece
  (zeros around it), and the guest goes on: its disk commands cannot wait
  for VM 0, which may share its processor. `vm up` starts a helper (`vm
  sparse`, /vm/NAME/sparse.pid) that asks every 10 ms which pieces are
  wanted, makes their blocks without writing them (SYS_FALLOC, root's),
  gives their sectors, and once the hypervisor has written them syncs VM
  0's disk, so the data is there before the map that shows it.
- Zeros written into a hole leave it a hole: it reads as zeros already.
  So a filesystem made on the guest's disk costs VM 0 its bitmaps and
  directories, not its zeroed inode tables: some 100 MB for 200 GB.
- With 16 MB held (or 24 MB held by every guest together), the guest is
  paused until VM 0 has caught up; it is paused too when VM 0's disk is
  full: the log says `vm1 NAME: paused, VM 0's disk is full`, and `vm
  resume NAME` once there is room asks again, as does `vm stop`. Another
  error is said as such. 32 MB held by one guest, 40 by all, or no memory
  for another piece, refuses the write (the log says so).
- A guest's flush with pieces held pauses it until they are on the disk.
  The flush has returned by then: a power cut in those milliseconds loses
  what it was told was safe -- the one way a sparse disk is weaker.
- The helper stays while its machine has the disk, halted too, so `vm
  start` and Machines' Start find it; `vm up` of a halted machine and `vm
  delete` stop it and put what is still held on the disk first. VM 0's
  shutdown waits for it (SYS_HALTHOLD, 2 minutes at most): it stops its
  machine as the power button does and ends once nothing is held.
- The helper takes a session and group of its own (setsid) when it
  starts, so no hang-up of the terminal `vm up` was typed at (an SSH
  login's, a desktop terminal's) reaches it. Without its helper, a
  machine's next write into a hole is held and the machine paused with
  nothing to say why (2026-12-26, on an installed hypervisor, both helpers
  gone). `vm info NAME` says `helper task N (vm sparse), its own session`,
  or `helper none`, and `vm helper NAME` starts another for a running or
  paused machine; a pause for its disk ends once it has served what is
  held. `vm resume NAME` starts one too when the machine's disk is sparse
  and no helper is alive (`vm: NAME's sparse disk had no helper: one
  started (task N)`), after the resume. sparse.pid's id is stopped only
  if it is still that machine's helper (its command line, SYS_TASKARGS),
  never another task given the id.
- `vm info NAME` gives the image's size, what of it is on VM 0's disk,
  and VM 0's free space; `vm up` maps the image's holes a run at a time
  (SYS_FHOLE). An older c4pc refuses writes into a hole, so `vm create`
  makes a whole image where the hypervisor says nothing to C_SPARSE.
  libjs's hypervisor has sparse images too (below, "In the browser").
- test-c4pc-sparse, on VM 0 disks of 512 and 448 MB: filled, paused,
  stopped, started, VM 0 shut down with the guest writing, read back and
  checked by e2fsck; vm create with no DISK_MB (2048 MB, sparse) and with
  0 (none). tools/vbox-big's t6.ps1: 200 GB on an 8 GB VM 0 in
  VirtualBox.
- **Giving space back** (plan-trim, 2026-12-26). What a C4IX guest deletes
  goes back to VM 0's disk: its disk takes discards (BLK_CMD 4,
  docs/c4ix-ext2.md 1) once `vm up` turns them on (C_TRIMON), and its ext2
  sends what it frees as it goes; `fstrim` in the guest sends the rest.
  The hypervisor cuts the whole blocks of VM 0's file in a discard out of
  the image's map -- the guest reads zeros there -- and queues them; the
  helper frees them in the file (SYS_FPUNCH: C_PUNCH_ASK, C_PUNCH_DONE),
  before it makes any piece that a punch is over. `vm info NAME` shows the
  image shrink. A `--full` image, an image with no hole at `vm up`, or an
  older `vm`, takes none. Not yet: compacting an image (zeros found in a
  stopped one), and Linux guests' disks.
- test-c4pc-trim: online give-back, fstrim, writing again over what was
  given back, e2fsck of both disks; dev.c's discard alone by c4pc-host
  --trim-selftest.

**Names** (2026-12-07). A C4IX guest takes its machine's name as its
hostname, so its prompt says which it is: `c4ix@one:/$`, and VM 0's is
`c4ix@control:/$`. The kernel asks the hypervisor (MYNAME) at boot, so it
works for a guest booted from the CD's archive or from its own disk, with
nothing written into either. The guest's own `/etc/hostname` wins, and
`hostname NEW` renames it while it runs (docs/c4ix-design.md, "The
hostname").

**Renaming a machine** (2026-12-09). `vm rename OLD NEW`, or the Name
field on a machine's Options tab in Machines, running or not:

- `/vm/OLD` becomes `/vm/NEW`, and the paths under it in `vm.cfg` follow.
  A running guest's disk is its file's blocks, which do not move.
- The hypervisor, `vm`, and the switch (`ping NEW`) know it by the new
  name at once.
- A running C4IX takes the new name in its prompt within a second, unless
  it has a name of its own (`/etc/hostname`, `hostname`), which stays.
  Other systems have it at their next start.

A name is letters, digits, `-` and `_`, 23 at most, not starting with a
digit (`vm` reads that as a machine's number). The control machine is
renamed with `hostname`, and `/etc/hostname` keeps it.

**What each name is.** The *machine's* name (`vm create`, `vm rename`) is
what `vm` and the switch use. The *hostname* is what the system calls
itself, the machine's name unless it says otherwise; a bridged machine's
DHCP lease asks by the hostname, and is renewed at once when it changes,
so the LAN's list follows.

### The trace (2027-01-01)

What the hypervisor does for each `vm` command, and each step of a
guest's life, is a line of its trace (`src/c4pc/pc/hvt.h`). It was made
after Cyron's PC stopped twice during a `vm up` with nothing said where
anyone could read it.

```
vm trace                  # its lines (the last 64 KB), then its level
vm trace 2                # 0 none, 1 kept (the default), 2 kept and on COM1 too,
                          # 3 also the commands polled (vm list, hvweb, vmtop)
vm trace clear            # emptied
```

c4pc's `--hv-trace N` sets the level at boot. A line reads:

```
hvt 35 155996 c0 start vm2 r: 768 MB, its arena 1024 MB, cpus 1, from its archive; heap: low free 2647 MB, largest 1611 MB; high free 255 MB, largest 255 MB
```

That is its number, the real clock's ms, the processor it was done on,
and what happened:

- **Each command:** its name and number, who asked (a guest's kernel says
  `from vmN`), A0-A3, the machine A0 names and its state, the answer, and
  how long it took.
- **A start, step by step:**
  - the memory asked for and its arena's size (a power of two: 768 MB is
    a 1 GB arena), with the heap: the free memory below 4 GB and its
    largest block, and above;
  - the arena's address, the engine, the drives, the disk, swap and CD;
  - the MMU, and the processor, or the processors of its own (with the
    placement and each pool processor's count);
  - the image booted, and its arguments;
  - `par_start_on` for a guest of several CPUs;
  - running, then its first slice on its processor.
- **The rest of its life:** a stop (SIGTERM or at once), the halt, its
  memory given back (the heap after), delete, moves.
- **The PC stopping** (a CPU exception, `plat_fatal`): the reason and the
  heap, then the trace's last 64 lines, on COM1 whatever the level.
  Nothing else of a stopped PC can be read: Hyper-V's screen is drawn by
  processor 0's loop, which has stopped.
- **A stall:** processor 0's loop standing for 10 s. Its tick writes one
  line: each processor's loop count (`z`: asleep in a `hlt`), who holds
  the device lock, the command being done and for how long, and the heap.
  It also writes the last lines. A `cli; hlt` halt says nothing; a wait
  that never ends says this.

On Hyper-V, COM1 can go to a named pipe (`Set-VMComPort NAME 1 -Path
\\.\pipe\c4-con`, with the VM off), and `tools/hvlog.mjs` on the host keeps
what comes through in a file a day, each line with the host's time. It
only reads the pipe, never writes to it, and it connects again after a
restart. A stopped PC's last lines are then in the file.

The ring is plain memory (`hvt_ring`, `hvt_len`), which the debugger can
read. A line is written to COM1 polled, with no interrupt. The polled
commands are only counted below level 3, and nothing is traced per slice,
so a line costs a few hundred instructions. An idle hypervisor makes none.

**What it found.** The `vm up` that stopped Cyron's PC was the
hypervisor's own "out of host memory":

- A guest's arena is one block of the heap. After its halt, the arena's
  hole was walled in by what its start had left beside it: its machine,
  and its MMU's tables, which no halt gave back.
- Anything started or taken meanwhile could land in the hole, first fit,
  because the block freed last is the first the list offers. That meant a
  smaller guest's arena, or the small things of the next `vm up` itself.
- `pc_room` asked only for the free memory all told, so it said yes, and
  `machine_new` stopped the PC when no one block held the arena.
  `test-c4pc-hvtrace` starts a 64 MB guest in the room a 768 MB one left,
  then the 768 MB one again, as Cyron's day of starts and stops did.

Since then:

- `start` takes the arena first, before anything else.
- `pc_room` asks for the largest block.
- The heap fits small blocks outside the big free ones, and the rest best
  fit.
- A halt gives back the MMU's tables.
- A guest that does not fit is refused ("no room for vmN's memory"), and
  the PC goes on.

### Failing softly (2027-01-01)

A request the hypervisor cannot meet fails alone, and the PC goes on. The
user asked for it after Cyron's stop: "a `vm up` that couldn't be satisfied
should have returned an error and kept everything else running".
`src/c4pc/pc/soft.h` has the mechanism.

All of c4pc's own ways out ended the same way before: `xmalloc`, `xrealloc`
and `xmalloc_arena` with no memory, an MMU fault nothing catches, all
`plat_fatal`, and a CPU exception in c4pc (`isr`). Each stopped every
processor. Now the hypervisor's work runs in a *section* of its
processor's, and these jump back to the innermost section instead:

| section | what | when it fails |
|---|---|---|
| command | every hv command (`vm`, hvweb's, a guest kernel's: `command_a`) | it answers -2 (`vm`: "no: not memory enough for it now, and nothing else changed") |
| start | a guest's start, from its arena to its first slice (`start`) | what it attached is detached (the switch's port, its claimed processors, its display, its sound), what it took is given back, and it answers -2 (`vm up`: "did not start: not memory enough") |
| turn | a guest's turn on a processor (`hv_run`, `guest_ap`, a CPU of its own) | that guest is stopped, status 70, as `vm stop -f` stops it; its memory is given back at its halt |

- **A CPU exception in c4pc** (an engine bug) during a guest's turn stops
  that guest. It does not stop the PC.
- **A command's undo** depends on what the command touches:
  - If it only touches the hypervisor's own books (NAME, MB, ARGS, NEW,
    SETUP, DISK, SWAP, CDROM, BOOTMAP, OR1KMAP, HOME), those books are put
    back as they were, for the slots it could change: a free one, and A0's
    when that guest isn't running. What it took is given back.
  - The read-only ones (STATE, INFO, THUMB, LOG, HOST, NETINFO, HOMEGET,
    VIEW) give back what they took.
  - Any other command leaves what it took in place: it may have linked it
    in elsewhere, such as the switch's tables. That is a leak, never a block
    freed while something still points at it.
- **The engine's own long jumps** (an MMU fault, the accelerators') leave every section
  they jump past: `c4_longjmp` is pc/hv.c's, round boot64.S's `c4_longjmp_raw`.
- **The section's log:** it keeps up to 512 blocks. Past that, a failed
  section leaves the rest.
- **What the trace says:** each failure is a `soft:` line with what failed,
  why and the heap, and c4pc's log has it too.

**Where the PC still stops, and why:**

- **c4pc's boot:**
  - not started by a multiboot loader;
  - too little memory;
  - no program;
  - VM 0's image does not boot;
  - `--hv` without `--mmu`;
  - VM 0's own arena.
  There is no hypervisor yet, and nothing to hand an error to.
- **VM 0's own machine,** outside any command: an allocation its devices
  need (its files, its display, a syscall's) with no memory left, or an
  MMU fault with nothing to catch it. VM 0 is the control. Leaving its
  instruction half done would corrupt it, and without it nothing can be
  asked of the hypervisor at all. The guests' own devices, and everything
  VM 0 asks of the hypervisor, fail softly.
- **A double fault, an NMI, a machine check:** the processor itself.
- **A CPU exception in c4pc outside a guest's turn:** c4pc's own state
  can't be trusted then.
- **VM 0 ending** (shutdown, reboot), and `vm trace fatal` (a test's, with
  `--hv-trace-test` only).

**A stop shows its reason on the screen.** The user: 'if it chooses that
it must, that should be left clearly indicated on the machine display, so
we can see why'. Each stop of c4pc's own (statuses 70 to 77: plat_fatal,
a CPU exception, a boot refused) paints a dark red panel over the whole
display, however the display is being used: the text console, the
desktop, or a guest attached. It shows:

- what failed;
- when, by the PC's clock, and how long after c4pc started;
- the hypervisor trace's last 30 lines: what it was doing.

How it paints:

- Straight into the framebuffer, or the VGA's text without one
  (pc.c `pc_halt_show`, screen.c `screen_halt_paint`).
- It takes no lock and no memory: its 8 x 16 letters are made at boot
  from the face c4pc draws in.
- It paints once before the other processors are parked and once after.
  Processor 0 is parked too, so its loop can't paint over the panel.

Then the PC stays stopped with the panel on screen. It doesn't power off,
because a powered-off VM, as on QEMU, VirtualBox and VMware, takes its
reason with it (`--halt-off`: off all the same). COM1 has the same, and
the trace.

VM 0's own end, asked for (shutdown, reboot, its program's exit
status), powers off as before.

`vm trace fail command|start|turn N [ID]` and `vm trace fault ID` (with
`--hv-trace-test`) make one fail on purpose. test-c4pc-hvsoft does each,
and checks VM 0 and a running guest after every one.


## Machines

The control C4IX's desktop (only where the hypervisor is: its own colour
scheme, "Hypervisor") opens **Machines** and System Monitor as it starts,
and has Machines on the desktop and in the Go menu, after Proxmox's look.
"Hypervisor" is dark -- charcoal faces, light text, amber title bars and
selection, to go with Kiln's picture behind it -- so the PC's own
desktop is told from a guest's at a glance; guests keep their light
schemes. A scheme gives its text and field colours (winkit's `C_DARK` and
`C_WHITE` are the scheme's: black and white in every other one), and
what is black whatever the scheme -- a terminal, a graph, a screen --
says 0x000000.
A tree on the left: c4pc, the PC; under it the control C4IX (VM 0, this
one: shown, its log and screen, not changed) and each machine, from
/vm/NAME/vm.cfg and from what the hypervisor has made, its id and a
monitor lit while it runs (amber, paused). For the one chosen a toolbar
(Start, Shutdown, Stop, Restart, Pause or Resume, Attach, Delete) and
eight tabs:

- **Summary**: its screen, as large as the window lets it (THUMB, once a
  second; the control C4IX's too), under one line of its state, memory,
  CPUs and instructions a second, and the **Sharp** box (below). Its
  state and settings in full are Status's (2026-12-21: the user found
  the box above the screen took the room the screen needed). For c4pc:
  its processor, processors, memory and disks (HOST, 21), the machines,
  and CPU 0's time busy.
- **Console**: its screen, live and as large as the window lets it, and
  Full Screen (Attach, as the toolbar's, or a double-click in the tree),
  Sharp beside it. "Machines' view", below, says how it is drawn and
  typed at.
- **Status**: its state and settings, compact, in two columns (state,
  id, memory, CPUs; system, hard disk, CD, start at boot), with its
  instructions a second and a minute of them beside. For c4pc, as
  Summary.
- **Hardware** (memory, CPUs, MMU, hard disk, swap and CD images) and
  **Options** (boots from its archive or its disk, kernel, boot archive,
  arguments, start at boot): a form -- dropdowns for a choice, a field
  edged in red while it holds what it may not (memory 16 to 1024 MB; a
  file that is not there), Browse... for a file (the kit's file box) --
  and Apply writes vm.cfg, for the machine's next start. For c4pc,
  Hardware is what c4pc found of the PC.
- **Load**: four tabs of its own, the last minute, each graph with its
  scale at the top left and its value now at the top right (and the
  value in its title):
  - **CPU**: each of its CPUs' instructions a second, and its time busy
    where c4pc says (INFO's idle<k>) (a machine of several CPUs: them
    taking turns on its processor, smp.c); for c4pc, a graph for each
    of the PC's processors (the firmware's count): processor 0's time
    busy, the control's CPUs on theirs, and on each of the pool's the
    instructions of the machines on it, added up, with their names
    (INFO's "processor").
  - **Disk**, after btop's disks box: each disk image's reads and
    writes, KB a second, with its size (INFO's blk<k>); for c4pc, its
    own disks' (HOST's io and diskio<k>) and every running machine's.
  - **Memory**: total, used, free, cached (the control's, from its
    /proc/meminfo) and swap; for c4pc, what the machines were given of
    the PC's and each one's heap in use.
  - **Network**: its layout, received and sent for each machine, empty
    still: the machines have their cards (stage 4, docs/c4pc-network.md),
    and net.c's net_counts has the counts for INFO, not yet asked.
- **Overview**, after btop, in the GUI: the processors across the top
  (all of them busy, the last minute; a bar and share for each, c4pc's
  uptime), then memory and disks side by side, the network under them,
  and on the right the machines (state, instructions a second, CPUs, MB)
  and the control C4IX's tasks, the busiest first (cpustat.h).
- **Log**: its own: c4pc's (its boot, the hypervisor's words), the
  control C4IX's console, or a machine's console (LOG, 17: A2 0, 1, or
  its id + 1), scrolled with the bar, the wheel or Page Up and Down.

A counter c4pc does not keep (an older c4pc) shows as "-", or a line
saying so: INFO's heap, heapused, swapslots, swapused, blk<k> and
idle<k>, and HOST's io, diskio<k> and pidle<k>, are cumulative and read
each second.

**Machines' view of a machine** (2026-12-11, the user's idea: as
VirtualBox's or VMware's window shows a machine). A running guest's
screen is drawn live in Summary and Console (and VMware's look), its
shape kept, black around it:

- **Sharp** (ticked at first; 2026-12-21, the user: the screen stretched
  "in strange ways", its text blurry): at the largest whole-number
  scale that fits, each of its pixels n by n of the view's, centred. A
  scale such as 0.9 drops rows and columns here and there, and text
  looks smeared. A screen larger than the space is fitted still, as is
  every screen with Sharp unticked.

- **Drawn by the display itself.** The display's command GUEST (17,
  `gui_guest`, `d_guest`; the display says it has it with CAPS 64) draws
  machine ID's screen, as it last showed, scaled into a rectangle inside
  the clip -- on a PC gui.c from the guest's own canvas (or its text
  screen, as THUMB draws it), on the page display.js from the guest's
  canvas. Nothing passes through VM 0's memory, and a window over
  Machines covers it as it covers anything else. Machines asks VIEW
  every 33 ms while it shows one, and draws again only when the
  guest's count of frames (its presents, flips and text screen's
  changes) moved, and then only the view (the window kit's covered
  damage): an idle guest costs nothing, a game is shown at its own rate.
  Where the display has no GUEST (a display of c4pc's before it, or
  under node) the screen is THUMB's, once a second, as before.
- **Keys and the mouse.** A click on the view gives it the keys (an amber
  edge, the status line says so) and is the machine's click too.
  While it has them, keys and key releases go to the machine (INPUT):
  into its display, or, at its text screen, as a terminal takes them.
  The mouse over the view is the machine's wherever it is (VirtualBox's
  mouse integration): the pointer's place on the view is the same place
  on the machine's screen, its buttons and wheel there. A click elsewhere
  in Machines, another window, or **Ctrl+Alt+Home** lets go; every key
  and button the machine was told is down is let go with it. What the
  control C4IX's desktop keeps for itself (Alt+Tab, Ctrl+Shift+Esc) and
  what the PC keeps (Ctrl+Alt+Del, Ctrl+Alt+F1, F2, F11) do not reach the
  view: Full Screen passes all but Ctrl+Alt+Home.
- **A program that has the pointer** (a game steered by the mouse: VIEW's
  flag 4) gets the mouse locked to the view as Terminal's game windows
  do (term.c's lock, which Machines shares): its motion relative, the
  pointer hidden; on the page a click locks it (the browser asks) and Esc
  lets it go; on a PC it is locked while the pointer is on the view.
  Ctrl+Alt+Home lets go of it with the keys.
- **Full Screen** (Attach) is today's attach, from the toolbar, the
  Console's button or a double-click in the tree; the view lets go of the
  keys first. Across the top of the screen a bar says "NAME (vmN):
  Ctrl+Alt+Home returns to Machines", with a **Back to Machines** button:
  for 4 s from the attach, and again whenever the pointer rests at the
  screen's top edge for half a second, until it leaves the bar (c4pc
  draws it over the guest's screen, screen.c, and keeps the button's
  click from the guest; on the page it is the hub's). A program that has
  the pointer gets no top edge: the bar's 4 s and Ctrl+Alt+Home are its
  way back. Back, Machines shows that machine, the view not holding the
  keys.
- **A machine that has stopped** shows its screen as it last was,
  dimmed, with **Start** over it (VMware's "Power on"). The hypervisor
  keeps a guest's screen every 2 s while it runs (320 x 240 at most; not
  one that is all one colour, so a shutdown's blank end is not what is
  kept), and THUMB answers it, RES 1, once the guest has halted (its
  display is freed then). Machines saves it as /vm/NAME/screen.ppm,
  which it shows after a restart of c4pc, too. A paused machine's view is
  its screen held, "Paused: Resume goes on" across it.
- **`vm boot disk [ROOT]|archive`**, in a guest (2026-12-21, the user: a guest
  installed with c4si should boot what it installed without Options by
  hand): how it boots from its next start (BOOTDEV). The hypervisor takes
  the asker's own machine, so a guest can change no other's. Its restart
  (reboot) starts it so at once, and the control's next `vm` (any of
  them: each takes the asks first) or Machines' next second (`vm boots`)
  writes it into its vm.cfg -- disk: `boot -`, `args --root ROOT ...`
  (every other argument as it was), and `archive FILE` and `archiveroot
  DEV`, the archive and the `--root` it had (- none), kept; archive:
  `boot` that one again, with its own `--root` back -- so a stop and a
  start boot it too. c4si asks itself at the end of an install on the
  machine's own disk (`@boots disk`, ROOT the partition it made). In VM
  0, **`vm boot NAME disk [ROOT]|archive`** changes NAME's vm.cfg so, as
  Options' Boots from does (which keeps archive and archiveroot too), and
  **`vm boots`** only takes the asks. An ask is lost if c4pc restarts
  before VM 0 took it: vm.cfg keeps what it said, and c4si's last words
  say to set Boots from: disk in Machines then. test-c4pc-ce checks a
  guest's asks (tools/ce/hvprobe.c: STOP and DELETE of another machine
  refused, BOOTDEV with its id in every argument changes only the
  asker).
- **`vm view NAME`** has Machines show NAME's screen, its view holding the
  keys (VIEWREQ, taken at Machines' next second). **`vm keys ID TEXT`**
  types TEXT and Enter at ID's screen as the view does (INPUT).
- In the browser (`?system=hv`) all of it works as on a PC: the hub
  (hvhub.js) gives VM 0's display each guest's canvas to draw, keeps the
  slot's frame count, size and pointer lock while VM 0 looks (VIEW), hands
  INPUT to the guest's display or terminal, and draws Full Screen's bar
  over the page. Under node (`cli.js --hv`) guests have no screen: VIEW
  says so, and INPUT's keys reach a guest's console.
- `make test-c4pc-view` checks it in QEMU: a text guest's screen in the
  view (INFO 0's `view ID X Y W H` and `viewframes N`, and QEMU's
  screendump there), keys typed on the PC's keyboard reaching the guest
  through the view and not after Ctrl+Alt+Home, `vm keys`, Full Screen's
  bar and its way back, the kept screen saved, and a desktop guest's
  screen in the view.

**View** (the window's menu) chooses between that and **VMware's look**,
kept in /etc/machines.cfg (`view 0` or `view 1`): the same toolbar in
VMware's words (New VM, Power On, Shut Down, Power Off, Restart,
Suspend, Full Screen, Delete) and the tree as a library; on the right
the one chosen, no tabs -- a running machine's console with Full Screen
(Attach) and Settings...; a stopped one's "Power on this virtual
machine", "Edit virtual machine settings", its Devices and its Details;
c4pc's summary. Settings are Hardware and Options, the same form, with
Back.

Start runs `vm up NAME` in the background (it reads the kernel and the
boot archive), its output and errors into /vm/NAME/start.log: a start
that fails says why, in the status line and a message. Start on a
machine made before deletes what was made, so a changed vm.cfg counts.
Shutdown is SIGTERM, Stop at once, Restart Stop and Start. **Pause**
(PAUSE, 18) stops a running machine where it is -- its memory and screen
kept, its clock stopped, so it finds no time gone at **Resume** (RESUME,
19); a paused machine is not attached. **Delete** asks, then takes a
stopped machine out of the hypervisor and removes /vm/NAME, its vm.cfg
and disk images (`vm delete NAME`, which asks too, or -y; `vm pause ID`,
`vm resume ID`). **Create VM** is one form: a name, the system (a
dropdown: C4IX's desktop or text console, C4KE, C4DOS, C4IX with an ISO
file as its CD), the memory, the CPUs, a disk image's and a swap image's
size (the disk 2048 MB and sparse for C4IX where the hypervisor holds
a sparse disk's writes, as vm create's default, else 0; 128 MB for Linux
on OpenRISC's /home), the network (nat or lan, each said what it is beside the list, or
another of Networks'), start at boot -- each field with what it takes
beside it, and under the buttons how to install C4IX on the machine's
disk once it is made (install in it, then Options, Boots from: its
disk). A name a machine has is refused there, edged in red. It runs
`vm create NAME MB DISK SYSTEM [cpus=N] [swap=MB] net=NET [autostart]`
in a Terminal, which shows the images being written. On the 64-bit
hypervisor the dropdown is C4IX 64-bit's desktop or text console, C4KE
64-bit, C4DOS 64-bit, or C4IX with an ISO as its CD (vm create's
machines are of its word there).

A machine that halts with status 82 (C4IX's reboot, C4DOS's REBOOT,
c4sh's reboot) starts again; one halted gives its arena and screen back
(c4pc's engine frees nothing else). Its accelerators are on (hv.c says
why that is safe; not for a machine of several CPUs while VM 0 runs on
several of the PC's processors). Its swap is an image (`vm mkswap NAME
MB`, vm.cfg's swap line), 1 to 2048 MB: 2048 is 2 GB less a page, as a
32-bit C4IX's file stops at 2^31 - 1 bytes. On the x86-64 entries
(c4pc64.elf) the machines' arenas, VM 0's too, are put above 4 GB where
the PC has memory there (docs/c4pc.md, "Memory above 4 GB"), and below
when it has no room; a machine starts when either has room for its arena
(its MB, up to a power of two), with 16 MB still free below. The control C4IX's Shut Down and Restart, with
machines running, shut them down first in Machines' window, with how each
goes, Stop them now and Cancel; and however VM 0 ends (`shutdown` in a
Terminal, the power button, VMware's Shut Down Guest), c4pc asks each
machine still running to shut down and runs them until they have, a
minute at most, on the screen, before the PC powers off.

## In the browser

The user's idea (2026-12-07): the hypervisor on the libjs page, so that
what the C4PC ISO does in a VM can be seen without one. The page's
system **C4PC hypervisor** (`?system=hv`) boots C4IX as VM 0, the
control, its desktop the hypervisor's (Machines, the dark scheme), and
`vm`, vmd and Machines make and run guests as they do on a PC. The
choices were the user's: the hypervisor written again in JS rather than
c4pc built for WebAssembly; the PC's disk in the browser's storage, with
a cap on each machine's; the switch and the way out.

- **The machine manager** is `libjs/hv.js`: the same window at 0x560, the
  same commands and INFO's keys, answered on VM 0's CPU 0 (a request from
  another of its CPUs is answered there too, with that CPU's set of
  arguments, as hv.c's wins). Each guest is a libjs machine of its own on
  a thread of its own -- a Worker running `worker.js`, made by the page
  (`libjs/hvhub.js`), or a worker_thread running `libjs/hvguest.mjs`
  under `cli.js --hv` -- and a guest of several CPUs has a thread each
  (par.js). So there is no pool of processors to place guests on: PLACE
  is taken and noted, and INFO says each guest is on a processor of its
  own. What VM 0 reads back at once (a guest's state, its counters, its
  console, its screen) is in one SharedArrayBuffer each guest writes its
  slot of; what VM 0 asks of a guest (start, stop, send, pause, attach)
  goes to its thread as a message. The page needs cross-origin isolation.
- **The systems are the host's.** In the browser `vm` sees HOST's
  `images host` and writes `kernel host:c4ix` and `boot host:c4ix` in
  vm.cfg (`host:c4ke`, `host:c4dos`); `vm up` names them with HOSTSYS
  (29; 26-28 are the named networks'), and the guest's thread fetches the
  page's own image and lazy disk, as the page does for itself -- nothing
  is copied out of VM 0, and /vm/images is not used. A machine that boots
  from its own disk (`boot -`) or an archive file of VM 0's works as on
  the PC (BOOTMAP reads it by extents). Machines' Options take `host:`
  names.
- **The PC's disk is the browser's storage** (`libjs/pcdisk.js`): VM 0's
  hd0, 8 GB (2 GB before 2026-12-26; a disk made then keeps its size), in
  the origin's private file system (OPFS). `vm pcdisk`,
  which VM 0's arguments run (`-e 'vm pcdisk'`), mounts its ext2 at /vm
  -- making it the first time -- and starts what says autostart. Guests'
  images are files there, given to the hypervisor as extents (SYS_FMAP,
  C_DISK) as on the PC, and read and written where they lie. The store is
  sparse: 64 KB chunks, kept only once something not all zeros is written
  to them, so mkfs and `vm mkdisk`'s zeros cost nothing, and a chunk
  zeroed again is given back -- `vm delete` zeroes a machine's images
  before it removes them, and the store's file is packed at the next
  start. One thread has the files (OPFS lets one handle a file); every
  machine reaches it through a channel of a SharedArrayBuffer, a
  synchronous request as blk.js's commands are. 8 GB costs the store 4 MB
  (its ext2) and VM 0's first `vm pcdisk` 0.8 s (2 GB: 1 MB, 0.3 s; 16 GB:
  8 MB, 1.5 s), and the server 512 KB of memory for its map.
- **Sparse images** (C_SPARSE and calls 40-44, hv.js spCall, as on the PC):
  `vm create`'s image is sparse here too, and `vm up` starts the same `vm
  sparse` helper in VM 0. A guest's disk runs on its own threads, so a
  write into a hole (a 64 KB piece its file has no blocks for) waits for
  VM 0 to make the piece (pcdisk.js SP, a SharedArrayBuffer of the
  disk's): nothing is held, as hv.c holds it. Writing on from an image's
  start it asks for up to 16 pieces at once. Zeros into a hole leave it
  one. VM 0's disk full: the guest waits, the log says `vm1 NAME: paused,
  VM 0's disk is full`, and `vm resume NAME` asks again; `vm stop` then
  refuses that write so it can stop. `vm delete` zeroes only an image's
  blocks (its holes are no chunks). With no PC disk (/vm in VM 0's
  memory) there are none: C_SPARSE says -1. test-hvsparse checks the
  calls with a guest's disk on a thread and this playing the helper;
  test-hv a guest's sparse disk under C4IX.
- **Caps**: an image (a disk or a swap) is 2047 MB at most (HOST's
  `diskcap`, which `vm mkdisk`, `vm create` and `vm mkswap` read first,
  and DISK and SWAP refuse past: libjs's kernel, without C4IX_LFS, keeps
  a file under 2 GB; 512 MB before sparse images); `vm create` with no
  DISK_MB, and Machines' Create VM, give a C4IX machine that, sparse. The
  cap is one file's (a position), not the PC disk's: its ext2 counts blocks,
  so the disk is 8 GB and holds several such images, each 2047 MB at most.
  A PC disk made before keeps its size (2 GB); `?pcdisk=erase` makes it
  again at 8 GB, its machines gone. The
  machines' memory is 3 GB in all
  (`?hvmem=`). When the browser's storage refuses a write the guest sees a
  disk error and the page says the disk is full; the page asks the browser
  to keep its storage (`navigator.storage.persist`). `?pcdisk=erase`
  starts the disk afresh. Where there is no OPFS (a private window) the
  disk is in memory, for the visit.
- **The network** (`libjs/hvnet.js`, `libjs/nat.js`): the machines'
  switch has the PC's networks (docs/c4pc-network.md, "Networks"): nat
  (VM 0 10.4.0.1, guest N 10.4.0.N+1), lan, and up to six of `vm network
  add`'s, each a BroadcastChannel of the page's own that its machines'
  cards are on. The router is nat.c in JS, on VM 0's thread, on each NAT
  network at its gateway (10.4.0.254 on nat), the gateway and DNS server
  the cards are given (C_ROUTE; no DNS when host-only). NETDEF, NETDEL,
  NETINFO and NETMODE are hv.c's, so `vm network`, `vm net NAME
  NETWORK|none` and Networks work as on the PC. A card hears where it is
  to be, and the other machines' names and addresses, on a control
  channel (net.js hvCard): `vm net` moves a running C4IX guest at once (a
  Linux guest from its next start). The way out is a relay (the
  libjs-wsnet work's RelayPort: a websockproxy over a WebSocket, an
  address leased by DHCP), `?relay=URL`, the site's, or the page's
  server's `/relay`; `vm forward` works as on the PC, from the relay's
  side. `vm net NAME bridge` (or `lan`) puts a machine on the relay with
  an address of its own, from its next start.
- **Sound** (since 2026-12-27; hvhub.js hear): as on the PC, a guest has
  a sound card of its own when VM 0 has one (the page's `?snd=0` takes
  them all away), and one machine is heard: the attached guest, else one
  whose view in Machines holds the keys, else VM 0 (hv.c hv_snd_fill).
  Each machine's card plays into an AudioContext of its own, made when
  it is first heard and suspended while another is; one not heard keeps
  its OPL's registers, its volume and its MIDI set-up, so its music comes
  back with its instruments, and its samples meanwhile are dropped, as
  hv.c's mixes not heard are. Before then guests had no card (a game
  ran silent: snd-demo said "no sound card"). Linux on OpenRISC has none.
  `libjs/tests/test-hvsound.mjs` checks it under node: worker.js running
  snd-demo as a guest of the page's hub, with the Web Audio API stubbed.
  Under `cli.js --hv` guests still have no card.
- **Linux on OpenRISC 1000** (`vm create NAME 64 0 linux-openrisc1000`): a
  guest of another machine's. It is jor1k's OpenRISC emulator running
  Linux 4.1 (`libjs/or1k.js`, `libjs/or1k/README.md`), not a c4m.
  - It has one CPU and no disk (its files are the host's sysroot, in
    memory). It is on nat like the other systems (since 2026-12-23): a port
    on the switch behind the router, its address, gateway, DNS and
    `/etc/hosts` written into its `/etc` by the page. `net=lan` (or `vm net
    NAME lan`) bridges it onto the relay instead, where its own udhcpc
    leases its address, as jor1k does. A vm.cfg made before then says `net
    bridge` and stays bridged.
  - Its console, counters, screen and card fill its slot as other guests do,
    so `vm log`, `vm info`, Machines and attach work.
  - `vm stop` powers Linux off.
  - It is libjs's own emulator (libjs/or1k.js). On a PC the hypervisor runs
    c4or1k, compiled into c4pc, instead ("Linux on OpenRISC 1000", above).
- **Not in the browser (yet)**: CD images and VM 0's CD drive for guests,
  swap images (taken, not used: libjs's swap is in memory),
  and a suspend kept on the disk.
- **Under node**: `node libjs/cli.js --hv --hv-disk DIR -d
  src/c4bb/images/disk --mmu src/c4bb/images/c4ix32.c4r` runs the same,
  the guests on threads, their consoles on stderr; `libjs/tests/test-hv.mjs`
  is its test (two guests, a disk kept across a restart, pings, the
  networks, the cap), and test-pcdisk.mjs and test-nat.mjs the store's and
  the router's and networks'.

## Stages

1. **Done**: the manager, machines made from VM 0's files, attach and
   detach (Ctrl+Alt+Home, `detach`), `vm`.
2. **Done**: guest disks and CDs as VM 0's files (SYS_FMAP, extents),
   VM 0's CD shared, vm.cfg, `vm create`, `vm up`, `vmd`, the GRUB
   entries.
3. **The Machines app**, Proxmox-like (Q8: the user finds VMware's
   library annoying). **Built (2026-11-24)**, above, with Delete and
   Pause (the same day). Not yet: a guest's memory in use (the
   hypervisor knows only what it was given), a disk image added to a
   machine after it was made (edit Hardware's row), a pause kept on the
   disk (suspend), and freeing a big image faster (a 1.5 GB image's
   delete takes about 10 s: ext2 frees its blocks one at a time).
4. **Host-only networking between guests (Q9)**: **its first milestone
   built (2026-11-26, docs/c4pc-network.md)**: a card in each machine (the
   NET window at 0x580, a frame a command), a switch in c4pc (net.c) with
   VM 0 at 10.4.0.1 and guest N at 10.4.0.N+1, and in C4IX Ethernet, ARP,
   IPv4, ICMP echo and UDP, sockets as fds; `ping`, `ifconfig`, `nc -u`;
   `make test-c4pc-net`. TCP next, then networking to outside machines.
5. Guests on their own processors (a second smp per machine in par.c),
   sound for the attached guest, pause/save, raw partitions.
6. **Done (plan-mixedword, 2026-12-26)**: 32-bit and 64-bit machines side
   by side in c4pcw64.elf's hypervisor, the engine built twice into it
   ("Two words", above). c4pc.elf and c4pc64.elf still run 32-bit
   machines alone.
