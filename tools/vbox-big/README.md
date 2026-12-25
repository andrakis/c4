# Big-disk tests in VirtualBox (plan-2gb)

helios has no room for disks of many GB, so these run on a Windows PC with
VirtualBox (Icarus): a VM of their own (never the user's), dynamic VDIs
under G:\c4pc-big (they cost what is written), COM1 a TCP server that
`vbox-big.py` drives as qser.py drives QEMU's. Python 3 and VirtualBox 7.

- `t1.ps1 -Name N -Iso ISO -Mb MB -Word 32|64 -Gb G`: install C4IX from the
  CD onto a blank disk of MB, boot it alone, write G files of 1 GB, their
  crc32s, a reboot, the same crc32s.
- `t2.ps1 -Iso ISO [-Mb 1536000]`: a disk past 1 TB on the CD's 32- and
  64-bit systems: its first 1 TB used, the boot says so.
- `t4.ps1 -Iso ISO [-Phase 1..4]` (and `t4b.ps1`): A3's T4. VM 0 installed
  from the CD (busybox, hypervisor) and started with --hv; a guest on a
  2200 MB image installs C4IX on it (c4si), boots from hd0p1, keeps a file
  over a stop and a start; `t4b` makes a 2500 MB one under the hypervisor;
  e2fsck of VM 0's disk and of the image (a loop device in the checker).
- `t6.ps1 -Iso ISO [-Phase 1..4]`: A5's T6. A 200 GB sparse guest on an
  8 GB VM 0 (its df barely moves); a ballast leaves VM 0 600 MB; the guest
  installs itself and boots from its disk, writes random until VM 0 is
  full (paused, the line), the ballast deleted, `vm resume`, the write ends;
  e2fsck of both, the file read back. VBIG_PROMPT is VM 0's own (c4ix@t6)
  there: the guest's prompt is c4ix@ too. No double quotes in a step:
  PowerShell 5.1 drops them on the way to python.
- `fsck.ps1 -Vm N -Vdi FILE`: e2fsck -fn of the disk in a checker VM (Alpine's
  virt ISO, its e2fsprogs from the CD: G:\c4pc-big\alpine).

Results 2026-12-24 (A1, c4pc-2gb 25da9e27): 6 GB and 40 GB installs, 3 GB and
1 GB written, sums kept over a reboot, e2fsck clean; 1.5 TB: 1048575 MB used
at both words. Writes run about 1.2 MB/s (C4IX's ext2 on c4pc in VirtualBox).

Results 2026-12-25: T4 (A3, the A4 ISO) passed: 172 MB installed in the
guest, booted from hd0p1, a file kept, e2fsck clean. T6 (A5 c4pc-2gb-a5,
ISO 96142b66): the 200 GB image cost VM 0 8 KB; the guest's install 281
MB of it (64 KB pieces; mkfs's zeroed inode tables nothing); VM 0 full at
588 MB of image, the guest paused; resumed, its 384 MB file whole (six
times its 64 MB, cmp), 726 MB in all; e2fsck clean on both.
T6 again on the reviewed A5 (c4pc-2gb-a5 813d5144, ISO 767e7cd3), the
same: 281 MB for the install, full at 588, resumed, 726 MB in all, the file
whole, e2fsck clean on both.
