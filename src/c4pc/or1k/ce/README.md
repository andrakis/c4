# cedb for Linux on OpenRISC

`make or1k-cedb` builds `.c4pc/or1kce/cedb`. This is the code engine's database
server (`src/c4ix/ce`, the same sources as C4IX's cedb), built for the guest.
plan-or1kpg runs it there against C4IX's (O3, O5).

- It is `tools/ce/cedb-host.sh`'s own build, unchanged. `NATIVE_CC` is the guests'
  cross gcc 4.9.1 (`make or1k-gcc`'s), and the line is the script's own:
  `-O2 -fwrapv -w -D CE_HOST -D PGW_HOST`, over cedb.c, ce_ces1.c, c4rx.c,
  pgwire.c and cepg.c.
- It is linked **static**, because the guest's musl is not the cross gcc's. It is
  stripped, about 170 KB.
- It is built with `CE_HOST_ANY=1`, so it serves on every address, not 127.0.0.1
  only. Its client is the guest's host, through the hypervisor's router.
- OpenRISC is ILP32 and big-endian, so there is no `CE_ILP64`. cedb reads its
  stores in a fixed byte order.

One binary serves both backends:
- a CES1 store: `cedb -f -p 7091 -D DIR`;
- PostgreSQL (the `postgres-or1k` build, `make or1k-pg`): `cedb -f -p 7091 -b pg
  -P 127.0.0.1:5432 -U USER -B DATABASE`.

`cedb.sh GCCOUT OUT` runs on its own too, from c4's top folder. It unpacks the
cross gcc once, into `.c4pc/or1kxgcc`.
