# c4pc/or1k: Linux on OpenRISC as a hypervisor guest

Besides its c4 machines, c4pc's hypervisor can run Linux on an emulated
OpenRISC 1000. `vm create NAME 64 0 linux-openrisc1000` makes one. The emulator
is c4or1k ([src/c4or1k](../../c4or1k/)), a C port of jor1k, compiled into the
c4pc kernels ([../pc/hvor1k.c](../pc/hvor1k.c)). It is an optional guest:
C4IX is the system c4pc boots, and the control machine is always C4IX.

This folder builds what such a guest boots, from named sources, so that what
ships comes with the source it was built from:

| Folder | What it builds |
|---|---|
| [kernel/](kernel/README.md) | Linux 5.8 for OpenRISC, our own build by jor1k's 2020 recipe (`make or1k-kernel`) |
| [gcc/](gcc/README.md) | The guests' native gcc and binutils, rebuilt from the exact commits they came from (`make or1k-gcc`) |
| [userland/](userland/README.md) | The few programs whose shipped sources are gone, rebuilt from the nearest ones (`make or1k-user`) |
| [etc/](etc/) | c4pc's own lines laid over the guests' `/etc`: `inittab` (a shell on the framebuffer's console, for its window in Machines), `init.d/rcS`, `emulator_info` |

`make or1k-set` puts the kernel and the guests' file sets (`full`: bash, gcc,
perl, python, git, vim, X, SDL and more; `base`: busybox and `/etc`) into the
disc's `/boot/or1k`. [../or1k-NOTICE.txt](../or1k-NOTICE.txt) goes beside them,
with every licence. Their GPL sources are published beside the disc.

The guest's console, display, network, `/home` disk and clock are described in
[docs/c4pc-hypervisor.md, "Linux on OpenRISC 1000"](../../../docs/c4pc-hypervisor.md#linux-on-openrisc-1000).
`make test-c4pc-or1k` checks it in QEMU with KVM.
