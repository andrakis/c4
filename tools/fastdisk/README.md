# tools/fastdisk: measuring C4IX's disk path

plan-fastdisk's measurements (helios `~/gate/plans/plan-fastdisk.md`), kept so its
milestones (D1-D8) can be measured the same way. They measure, and gate nothing: the
pass/fail tests count disk commands in `/proc/diskstats`, which come out the same on
every host and every run.

## The program

`src/c4ix/user/dbench.c`, built by `build.sh` (32- and 64-bit .c4r into `$FASTDISK_DIR/src`):

- `dbench w FILE MB BUF`: write MB MB to FILE, BUF bytes a write();
- `dbench r FILE BUF`: read FILE to its end, BUF bytes a read();
- `dbench rw DEV MB SECT` / `rr`: raw writes / reads of device DEV (hd1 = 1) by
  SYS_BLKIO, SECT sectors (to 256) a call, from sector 2048. **It overwrites that disk.**

Each prints `DB` lines: wall ms, KB/s, each CPU's busy, idle and napped time (cpustat),
and the busiest tasks.

## The step lists

`full32.txt`, `full64.txt` (all the tests), `probe32.txt`, `probe64.txt` (a short
check): one qser.py / vbox-big.py step a line (`expect:`, `sleep:`, `cmd:`). They mount
hd0 (the ext2 image with dbench on it) at /mnt/a and use hd1 (a blank disk) raw.
`alp.txt` is the Alpine ceiling run: `dd` with O_DIRECT on a blank disk.

## Hosts

| script | host | what |
|---|---|---|
| `q.sh WORD NAME STEPS` | QEMU/KVM (helios) | c4pc by -kernel/-initrd, PIIX3 IDE, fs image hd0 + 1 GB raw hd1 |
| `qalp.sh` | QEMU/KVM | Alpine on ide, ahci, virtio and nvme in turn |
| `vbfd.py CTRL WORD LOG STEPS` | VirtualBox (Icarus) | a VM of its own ("fastdisk"), CTRL PIIX3/PIIX4/ICH6, or AHCI (the disks on SATA, the CD on IDE), COM1 TCP 2325 |
| `vbalp.py BUS LOG STEPS` | VirtualBox | Alpine, BUS ide/sata/nvme/virtio/lsi |
| `vmfd.py WORD LOG STEPS` | VMware Workstation (Icarus) | a VM of its own, IDE (FASTDISK_BUS=sata: the disks on SATA), COM1 TCP 2326 |
| `vmalp.py BUS LOG STEPS` | VMware | Alpine, BUS ide/sata/nvme/pvscsi |
| `hvfd.py WORD LOG STEPS` | Hyper-V Gen 1 (Cyron) | a throwaway VM of its own ("c4fastdisk"), 1 GB, IDE, COM1 a named pipe; removed afterwards |
| `summ.py LOG...` | any | a log's tests as a table: KB/s, disk commands, busy cycles |

- On helios run them through `~/bin/c4-lock`, with `< /dev/null`.
- The QEMU scripts make sparse images in `$FASTDISK_DIR` (default `~/gate/fastdisk`)
  and delete them afterwards.
- The Icarus scripts work in `$FASTDISK_DIR` (default `G:\c4pc-fastdisk`), which holds
  `fsv.img` (the ext2 image, from helios), `c4pc.iso` and `logs\`. They make their VM
  and its dynamic disks, run, and delete them, leaving the ISO.
  - `vbfd.py` and `vbalp.py` drive the VM with `../vbox-big/vbox-big.py`.
  - The Alpine ISO is `$FASTDISK_ALPINE` (default plan-2gb's copy on G:).
- Never touch the VMware build VM "talos", and never start the VirtualBox "talos".
