# c4pc/pc: the bare PC

What `c4pc.elf`, `c4pc64.elf` and `c4pcw64.elf` add to the engine when there
is no operating system under it: the way in, the PC's own devices, the
hypervisor, and the boot disc's menus. Everything here is built with
`C4PC_BARE`. The engine and the machine's devices are one folder up
([../README.md](../README.md)).

## Booting

| File | What it is |
|---|---|
| [boot.S](boot.S) | The multiboot v1 header (GRUB, QEMU's `-kernel`), a stack, and the interrupt stubs |
| [boot64.S](boot64.S) | The same for the x86-64 builds, and the way from 32-bit protected mode into long mode |
| [mb2.h](mb2.h) | multiboot2's tags (GRUB's UEFI build) turned into the v1 information |
| [link.ld](link.ld) | Loaded at 1 MB |
| [pc.c](pc.c) | The PC under the engine: memory, modules and the command line, the GDT, IDT, PIC and PIT, COM1, the keyboard, PCI, and the main loop |
| [libc.c](libc.c) | The small C library a bare PC needs: strings, memory, malloc, qsort, 64-bit division |
| [ap.c](ap.c), [aptramp.S](aptramp.S) | The other processors, started by INIT and Startup IPIs, for the parallel engine |
| [acpi.c](acpi.c) | Off (ACPI S5), the power button, and a restart |

## Disks

| File | What it is |
|---|---|
| [ata.c](ata.c) | IDE disks (LBA28 and LBA48, bus-master DMA, else PIO) as block devices |
| [ahci.c](ahci.c) | SATA disks on an AHCI controller (QEMU's q35, new VirtualBox and VMware VMs) |
| [virtio.c](virtio.c) | QEMU/KVM's virtio-blk disks |
| [storvsc.c](storvsc.c) | Hyper-V's synthetic SCSI (a Generation 2 VM's disks and DVD) |
| [store.c](store.c) | Drive 1 on a disk, where C4IX's `persist` keeps its saves |

CD drives are [../cdrom.c](../cdrom.c), and C4IX keeps ext2 on the block devices.

## Network cards

The PC's own card, under the router ([../nat.c](../nat.c)):

| File | What it is |
|---|---|
| [e1000.c](e1000.c) | Intel's 8254x and 82574L: QEMU's, VirtualBox's and VMware's default |
| [tulip.c](tulip.c) | The DEC 21140/21143: Hyper-V's legacy adapter on a Generation 1 VM |
| [netvsc.c](netvsc.c) | Hyper-V's synthetic network adapter |
| [hyperv.c](hyperv.c), [hyperv.h](hyperv.h), [vmbus.c](vmbus.c), [vmbus.h](vmbus.h) | c4pc as a Hyper-V guest: the hypercall page, the synthetic interrupt controller, VMBus channels |

## Screen, keyboard, mouse and sound

| File | What it is |
|---|---|
| [screen.c](screen.c) | The display on a linear framebuffer (VMware's SVGA II, VirtualBox's VMSVGA, the BGA, or GRUB's), the PS/2 mouse |
| [vterm.h](vterm.h) | An 80 x 25 text screen written as a terminal, for the console and text guests |
| [vmware.c](vmware.c), [vbox.c](vbox.c) | VMware's and VirtualBox's absolute mouse, without their guest tools |
| [hvkbd.c](hvkbd.c), [hvmouse.c](hvmouse.c) | Hyper-V's synthetic keyboard and mouse (Generation 2 has no 8042) |
| [sb16.c](sb16.c), [hda.c](hda.c), [es137x.c](es137x.c), [aring.h](aring.h) | The sound card played through a Sound Blaster 16, Intel HD Audio or an Ensoniq AudioPCI |

## The hypervisor

| File | What it is |
|---|---|
| [hv.c](hv.c) | With `--hv`: VM 0 and the guests, the machine manager's commands, disks and CDs given to guests, the screen and keyboard attached, the networks ([docs/c4pc-hypervisor.md](../../../docs/c4pc-hypervisor.md)) |
| [tiles.h](tiles.h) | A guest's screen changes packed as 16 x 16 tiles, for hvweb's view in a browser |
| [hvor1k.c](hvor1k.c), [hvor1k.h](hvor1k.h), [or1kshim.h](or1kshim.h) | Linux on OpenRISC as a guest: c4or1k ([src/c4or1k](../../c4or1k/)) compiled into the kernel and run in slices |

## The disc and installed disks

| File | What it is |
|---|---|
| [grub.cfg](grub.cfg) | `c4pc.iso`'s menu: C4IX's desktop and text console at 32 and 64 bits, the hypervisor's entries (NAT or bridged), the installer |
| [grub-efi-early.cfg](grub-efi-early.cfg) | The UEFI GRUB's first menu, which finds the disc's |
| [grub-disk.cfg](grub-disk.cfg), [grub-disk64.cfg](grub-disk64.cfg) | The menu of a disk the installer put the 32-bit or 64-bit C4IX on |
| [versions.txt](versions.txt), [versions.py](versions.py) | The ways an installed C4IX can boot (the installer's GRUB entries), and their check |
| [grubdisk.py](grubdisk.py) | GRUB's boot sectors for an installed disk, as grub-bios-setup would set them |
| [packdisk.py](packdisk.py) | The boot disk with each file gzipped alone, for the ISO |
| [disksizes.py](disksizes.py) | The boot disk's `c4ix.sizes` |
