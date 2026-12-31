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

## The test

`make test-c4pc-or1kce` is test-c4pc-or1kpg with `OR1K_CE=1`, full tier. It puts
test-ce-pg's store on the guest's /home disk with this cedb, the check's SQL and
ce-dbtest's quick list. The store has builds 1 and 2 (c4lc's tests compiled two
ways) and build 3 (four 64-bit programs). In the guest, as tools/ce/ce-pg-run.sh
does it in C4IX:
- `cedb load` of each build, every table checked against the store;
- a load of a build already there refused, build 2 dropped and loaded again;
- the 725 requests answered by `cedb -1`, from PostgreSQL and from the store.
Every answer is compared with the oracle's on the host.

On talos at -Os in a 512 MB guest:

| step | time |
|---|---|
| loads | 14, 10 and 27 s |
| the 725 requests, from PostgreSQL | 57 s |
| the 725 requests, from the store | 15 s |

The whole test takes about 10 minutes once its products are built.
