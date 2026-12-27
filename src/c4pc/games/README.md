# c4pc/games: the games' accelerators in C

Each game ported to c4 ([games/](../../../games/README.md)) can hand its
innermost loops to the host: the renderer's spans and columns, blits, fixed-point
helpers, and a timedemo's checksum. On libjs these are the game's own
`c4/accel.mjs`. Here each one is the same operations in C, behind libjs's loader
numbers, so a game finds them on c4pc as it does in the browser. Each does what
`accel.mjs` does: the same pixels, written in the same order.

| File | Game | Follows |
|---|---|---|
| [blood.c](blood.c) | Blood | games/blood/c4/accel.mjs |
| [doom.c](doom.c) | Doom | games/doom/c4/accel.mjs |
| [duke3d.c](duke3d.c) | Duke Nukem 3D | games/duke3d/c4/accel.mjs |
| [quake.c](quake.c) | Quake | games/quake/c4/accel.mjs |
| [rott.c](rott.c) | Rise of the Triad | games/rott/c4/accel.mjs |
| [sbk.c](sbk.c) | Super Blit Kart | games/sbk/c4/accel.mjs |
| [sw.c](sw.c) | Shadow Warrior | games/sw/c4/accel.mjs |
| [tyrian.c](tyrian.c) | OpenTyrian | games/tyrian/c4/accel.mjs |
| [wolf3d.c](wolf3d.c) | Wolfenstein 3D | games/wolf3d/c4/accel.mjs |

They read guest memory through the kit in [../accel.h](../accel.h). The
Makefile builds them into every c4pc kernel and `c4pc-host` (`C4PC_MODS`).
`c4pcw64.elf` builds them again with its 32-bit engine, the one the games run on.

Each game's acceltest passes on c4pc-host and on `c4pc.elf`
in QEMU with libjs's count of cases. A game's timedemo shows the same frames with
its accelerators and without. [docs/accel.md](../../../docs/accel.md) describes
the loader, and each game's `README.c4.md` lists its operations.
