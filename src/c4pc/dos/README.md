# c4pc/dos: C4PC.COM, the DOS loader

`C4PC.COM` boots `c4pc.elf` from DOS, as LOADLIN boots Linux. DOSBox can boot no
multiboot kernel, so this is how c4pc runs in DOSBox and DOSBox-X. It is
written for a real DOS too. It reads a `.CFG` that names the kernel, its
command line and its modules, loads them, and jumps into the kernel in
protected mode as a multiboot loader would.

| File | What it is |
|---|---|
| [c4pcload.c](c4pcload.c) | The loader: `C4PC [file.cfg]` (default `C4PC.CFG`) |
| [start.S](start.S) | Its entry, and the jump into protected mode |
| [com.ld](com.ld) | A `.COM`: one segment, loaded at 0x100 |
| [C4PC.CFG](C4PC.CFG) | C4IX at its text console |
| [DESKTOP.CFG](DESKTOP.CFG) | C4IX's desktop in a VESA mode, with the MMU |
| [dosbox.conf](dosbox.conf) | DOSBox-X's settings for it |

`gcc -m16` compiles it: 32-bit C run in real mode, in one 64 KB segment.

```
make C4PC.COM          # the loader
make c4pc-dos          # a folder for DOSBox-X: the loader, c4pc.elf, the kernel and the disk
```

Copy the folder to a DOSBox drive, start DOSBox-X with `-conf DOSBOX.CONF` from
it, and run `C4PC` for the text console, or `C4PC DESKTOP.CFG` for the desktop.
