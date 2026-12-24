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
- `fsck.ps1 -Vm N -Vdi FILE`: e2fsck -fn of the disk in a checker VM (Alpine's
  virt ISO, its e2fsprogs from the CD: G:\c4pc-big\alpine).

Results 2026-12-24 (A1, c4pc-2gb 25da9e27): 6 GB and 40 GB installs, 3 GB and
1 GB written, sums kept over a reboot, e2fsck clean; 1.5 TB: 1048575 MB used
at both words. Writes run about 1.2 MB/s (C4IX's ext2 on c4pc in VirtualBox).
