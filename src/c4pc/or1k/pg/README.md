# PostgreSQL for Linux-on-OpenRISC guests

PostgreSQL 17.12, the version C4IX's postgres package has, cross-built for the
guests (or1k-linux-musl, 32-bit, big-endian) by the cross gcc that
`src/c4pc/or1k/gcc` builds: or1k-gcc `b1a601a26d`, the shipped gcc's commit.
It is for the installable package postgres-or1k (plan-or1kpkg) and for the
comparison of PostgreSQL on the OpenRISC guest against C4IX (plan-or1kpg). It is
not in the guests' set and not on the disc.

## How

`build.sh` builds zlib 1.2.8 into a staging folder, only to build against (the
guests have libz.so.1 from the same release). Then it configures PostgreSQL:

```
--host=or1k-linux-musl --prefix=/opt/pgsql
--without-readline --without-icu --without-openssl --without-llvm --without-zstd --without-lz4
--with-zlib --disable-rpath     CFLAGS=-Os (or -O2)
```

- `/opt/pgsql`: packages install under /opt, on the guest's own disk, since the
  guest's root forgets everything at a stop (plan-or1kpkg Q2).
- The libraries left out are those C4IX's build leaves out.
- **Three answers are given to configure**:
  - `ac_cv_func_syncfs=no`, where musl 1.1.6 differs from what PostgreSQL 17
    expects. musl before 1.1.20 declares `syncfs()` void, not int, so
    PostgreSQL syncs file by file, as on a system without it.
  - `-Wl,--export-dynamic` and `-Wl,--as-needed` are taken as working.
    configure tries each by running a program, which a cross build cannot do,
    so it assumes no. Without `--export-dynamic` the server exports none of
    its functions, and its loadable modules cannot load: initdb fails at the
    snowball dictionaries. The build checks that `postgres` exports `palloc`.
- build.sh unsets make's MAKELEVEL and MAKEFLAGS. Run from c4's `make or1k-pg`,
  PostgreSQL's make would otherwise not be the top level, and its
  Makefile.global makes the generated headers (`utils/errcodes.h` and others)
  only there.
- The time zones are compiled by the build machine's `zic` (PostgreSQL's own is
  cross-built and cannot run there).

What configure finds (config.txt in the build):
- **real spinlocks**: `HAVE_GCC__SYNC_INT32_TAS`, l.lwa/l.swa loops, which c4or1k
  emulates. C4IX's PostgreSQL has emulated ones;
- 32-bit `__sync` and `__atomic`, and **no 64-bit atomics**, which PostgreSQL
  emulates with a spinlock, as on other 32-bit CPUs;
- unnamed POSIX semaphores, and SysV shared memory (the kernel's
  `CONFIG_SYSVIPC=y`, kernel/c4pc.config);
- `double` is soft-float: the toolchain has no hard float for it.

Then it builds the server, the programs and `src/test/regress` (pg_regress,
regress.so and the tests' files under `share/regress`: sql, expected, data,
parallel_schedule and resultmap, for a regression run in the guest). It installs
with DESTDIR, strips every ELF file, and drops static libraries and headers.

| | -Os | -O2 |
|---|---|---|
| installed | 36 MB | 37 MB |
| root.tar.gz | 10.0 MB | 10.7 MB |

There are 36 programs. postgres needs only `libz.so.1` and `libc.so`.

## Building

```
make or1k-pg                    # into .c4pc/or1kpg, -Os
make or1k-pg OR1K_PG_OPT=-O2
bash src/c4pc/or1k/pg/build.sh DL XGCC.tar.gz -Os OUT
```

pg.sh caches each build in `OR1K_DL/build/pg-KEY`, keyed by build.sh,
SHA256SUMS, the gcc build and the level, as user.sh does: about 2 minutes on 8
processors when it is not in the cache. It builds in `~/or1k-pg-KEY`, a folder
whose name is fixed for each key. Two builds of a key by the same user are then
the same bytes. configure records the build's paths in pg_config, postgres,
Makefile.global and the .pc files, so a different `$HOME` gives different bytes
in those files. It needs `postgresql-17.12.tar.bz2` and
`zlib-1.2.8.tar.gz` in `OR1K_DL/userland` (their sha256s are in `SHA256SUMS`;
PostgreSQL's from ftp.postgresql.org), and `zic` on the build machine.

## The test

`make test-c4pc-or1kpg` (tools/check.txt's full tier, KVM) runs it in Linux on
OpenRISC as a 512 MB guest of c4pc64.elf's hypervisor in QEMU
(`src/c4pc/tests/test-c4pc-or1kpg.sh`):
- the install, relocated to `/home/pg`, on the guest's own `/home` disk, an ext2
  image made by `mke2fs -d`, with an empty `/home/pgdata` (the image's
  `/home/pgdata` and `/home/pglog` given to the guest's user, uid 1000);
- the guest's script (`or1kpg-run.sh`) run with `vm send`, as its console's user:
  - the loopback device up, through `su` to root, since the guest's rcS leaves it
    down;
  - initdb, with the settings of C4IX's PostgreSQL (16MB of shared buffers, 12
    connections, 127.0.0.1, no unix socket);
  - psql;
  - regression batch A, the 21 tests C4IX's test-postgres runs;
  - pgbench -i -s 1, then 20 s each of TPC-B and of `-S`;
  - a stop;
- home.img, read back from VM 0's disk, is clean by e2fsck, and keeps the logs.

On talos the guest's times at -Os were:

| step | time |
|---|---|
| initdb | 76 s |
| batch A | 122 s |
| pgbench -i | 39 s |

TPC-B ran at 35 tps and `-S` at 183, one client each. The whole test takes about
7 minutes.

The hypervisor gives a Linux guest up to 512 MB (pc/hv.c). Before, the most was
256 MB.

## Licence

PostgreSQL: the PostgreSQL Licence; the package keeps its COPYRIGHT
(/opt/pgsql/COPYRIGHT). zlib: the zlib licence. The binaries hold libgcc (GCC
Runtime Library Exception) and musl (MIT). build.sh and pg.sh are c4's.
