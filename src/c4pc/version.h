/* version.h -- c4pc's own version (docs/c4pc.md, "Version").
 *
 * MAJOR.MINOR.PATCH, kept by hand here and nowhere else, bumped in the
 * commit that changes a c4pc that is published (the kernel packages'
 * /boot, the ISO): PATCH for a fix, MINOR when what a machine can see or
 * use grows (a device, a window's register, a hypervisor command), MAJOR
 * when something a C4IX or a guest relied on goes or changes. C4IX's own
 * version is apart (src/c4ix/c4ix.h C4IX_VERSION): the kernel packages
 * carry both (tools/mkpkg.py: kernel-version, machine-version).
 *
 * It is said in c4pc's first line on a PC, on the screen and COM1
 * ("c4pc: version 1.1.0 (64-bit, hypervisor)"), by c4pc-host --version, and to the
 * machine in the world window's WHOST (dev.c world_rd), where C4IX reads
 * it: its boot's "host: c4m (c4pc 1.1.0), ..." line, /proc/cpuinfo's model
 * name and /proc/version's host line.
 *
 * C4PC_COMMIT, the git commit it was built from, is added to that first
 * line only by a build that asks for it (make C4PC_COMMIT=...: Makefile,
 * "c4pc's version"); by default it is not, so that the same sources make
 * the same bytes whichever commit they are at.
 *
 * 1.1.0 is the first (2026-12-26), the number C4IX had then: the two are
 * kept apart from here on. 1.2.0 (2026-12-27): what a machine can use grew
 * since the 2026-12-26 set -- a sparse guest image gives back what its guest
 * frees (plan-trim), the 64-bit machine runs 32-bit tasks with their
 * display, sound and windows (plan-compat32), the disks' merged writes
 * (plan-fastdisk D5) -- so MINOR; nothing was taken away. */
#ifndef C4PC_VERSION_H
#define C4PC_VERSION_H

#define C4PC_VERSION_MAJOR 1
#define C4PC_VERSION_MINOR 2
#define C4PC_VERSION_PATCH 0
#define C4PC_VERSION_S2(x) #x
#define C4PC_VERSION_S(x) C4PC_VERSION_S2(x)
#define C4PC_VERSION C4PC_VERSION_S(C4PC_VERSION_MAJOR) "." C4PC_VERSION_S(C4PC_VERSION_MINOR) "." C4PC_VERSION_S(C4PC_VERSION_PATCH)

/* WHOST's kind (bits 24-31): the program that is the machine. libjs is 1
 * (libjs/world.js), c4m.c's native machine has no world window at all */
#define WHOST_LIBJS    1
#define WHOST_C4PC     2                 /* c4pc.elf, c4pc64.elf, c4pcw64.elf on a PC */
#define WHOST_C4PCHOST 3                 /* c4pc-host, c4pc-host64w: c4pc's engine as a Linux program */
#define C4PC_WHOST(kind) (((kind) << 24) | (C4PC_VERSION_MAJOR << 16) | (C4PC_VERSION_MINOR << 8) | C4PC_VERSION_PATCH)

#ifndef C4PC_COMMIT
#define C4PC_COMMIT ""
#endif

#endif
