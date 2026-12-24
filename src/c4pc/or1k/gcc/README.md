# gcc and binutils for Linux-on-OpenRISC guests

jor1k-sysroot's full set has a native gcc 4.9.1 and binutils
2.24.51.20140817. Their sources are not named anywhere, so this folder
rebuilds both from the exact commits they came from. The binaries the guests
run then match the published source by construction.
`make or1k-set` lays the result over the sysroot's (`mkbootfs.js --tree`).

## Which sources

| | Source | Why this one |
|---|---|---|
| gcc | [openrisc/or1k-gcc](https://github.com/openrisc/or1k-gcc) `b1a601a26d93493aa48adf087f589d1cc069ec37` (branch musl-4.9.1) | The shipped cc1 has the older `l.and ... # cmpxchg: mask` sequence. f8c519cbb864, the commit after it, changes it. |
| binutils | [openrisc/binutils-gdb](https://github.com/openrisc/binutils-gdb) `d2db64e9143227f9b945405ccafc40e33fc5d667` | Its version is 2.24.51.20140817, the shipped one's; 87ea0aeaa318, its child, is 20140818. |
| GMP | gmp-6.0.0a (ftp.gnu.org) | in the shipped cc1: "6.0.0" |
| MPFR | mpfr-3.1.2 (ftp.gnu.org) | in the shipped cc1: "3.1.2" |
| MPC | mpc-1.0.2 (ftp.gnu.org) | in the shipped cc1: "1.0.2" |
| zlib | zlib-1.2.8 (zlib.net/fossils) | built only to compile against (`--with-system-zlib`); the guests have its libz.so.1.2.8, and it is not shipped from here |

The compiler is the or1k-linux-musl gcc 4.9.1 toolchain (andrakis/openrisc-toolchain).
`SHA256SUMS` names every archive, and build.sh checks each before use. The
GNU archives' .sig files are kept next to them, but are not checked: there
were no GNU keys to check them with.

## How

build.sh has five stages:
1. zlib.
2. binutils, configured as the shipped binutils was. Its programs say so:
   shared libbfd and libopcodes, NLS, `--with-sysroot`, and the
   `src/binutils` layout.
3. A cross gcc, from this machine to or1k-linux-musl, from the same gcc
   commit, with Fortran. The 4.9.1 toolchain has no gfortran.
4. The guests' gcc. Its configure line is the shipped gcc's own, as its
   `gcc -v` prints it, plus `--build`. GMP, MPFR and MPC are in gcc's tree,
   each with gcc's config.sub and config.guess, since theirs predate
   OpenRISC. The cross gcc compiles its libraries, so those come from this
   gcc commit too.
5. The shipped layout:
   - stripped programs and shared libraries;
   - `c++` and `ld` as symlinks;
   - no target-prefixed copies, tool folder, libtool files, static copies of
     the shared libraries, or bfd headers.

The whole build takes about 25 minutes on 3 processors and about 4 GB.
`make or1k-gcc`, which or1k-set runs, gets the result through gcc.sh from a
cache in `~/git/or1k-dl/build`, as the kernel does. The cache is keyed by
build.sh and SHA256SUMS, the two files that decide the result.

## Against the shipped binaries

- The same 963 paths are in both. The programs are within 1% of the
  shipped sizes, except gcc-ar, gcc-nm and gcc-ranlib, which are 8% smaller.
- The shipped and our cc1 both have 27,251 distinct strings, and 158 differ:
  the source paths of the shipped build, and the bytes around them.
- as, ld and libbfd differ by fewer than 16 strings each.
- Every program and library in the set that uses one of the replaced
  libraries (65 of them) finds each symbol it took from the shipped one in
  ours.

What differs on purpose:
- libstdc++.so.6.0.20 has symbol versions (CXXABI, GLIBCXX), as a normal
  build does. The shipped one has none, and it is a different build from the
  toolchain's too. It exports 422 fewer symbols, all of them internal: no
  program in the set uses one.
- libgcc_s.so.1 comes from the cross gcc (stage 3). The shipped gcc's
  configure line builds libgcc static only, and the guests' C++ programs
  need libgcc_s.
- libgfortran.a is new. The shipped set has gfortran and f951 but no
  libgfortran, so a Fortran program could not link.
- Seven libstdc++ pb_ds headers had their names cut in the shipped set (to
  `...0000644`). Ours have their real names, and `remove.txt` takes the cut
  ones out.

## Licences

- gcc, cc1, cc1plus, f951 and the drivers: GPL-3.0-or-later.
- libgcc, libstdc++, libgomp, libatomic and libgfortran: GPL-3.0-or-later with
  the GCC Runtime Library Exception.
- binutils, libbfd and libopcodes: GPL-3.0-or-later.
- GMP, MPFR and MPC, linked into cc1, cc1plus and f951: LGPL-3.0-or-later.
- build.sh, gcc.sh and remove.txt: c4's own.
