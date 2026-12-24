# C4DOS's network: NET.SYS and its programs

C4DOS 1.1's network, as a driver that loads: `DEVICE=NET.SYS` in
`CONFIG.SYS` (below `DEVICE=CLOCK.SYS`), and the programs here. A C4DOS
without the line is as it was. The plan, with what comes next (grin's
windows, https, updates), is helios `~/gate/plans/plan-c4dos-net.md`.

## Where it runs

On any machine with the c4net card (`docs/c4pc-network.md`):
- libjs: the page with `?net=relay` or `?net=N`, and `cli.js --net
  udp:...` or `--net relay:URL`;
- c4pc: every hypervisor machine, inside the switch's NAT (10.4.0.ID+1,
  router 10.4.0.254) or bridged;
- c4pc-host: `--net udp:` or `--net lan:`.

With no card, NET.SYS says `not installed: no network card`, and nothing
else changes. It is 32-bit for now, like the bare libc it is linked with.

## NET.SYS

```
DEVICE=NET.SYS [IP=a.b.c.d/n] [GW=a.b.c.d] [DNS=a.b.c.d] [SOCKETS=n] [WIN=n] [QUIET]
```

| file | what |
|---|---|
| `netsys.c` | the driver: the card, ARP, IPv4, ICMP echo (answered here), UDP, TCP, loopback, and sockets. The protocol code is C4IX's (`src/c4ix/net.c`), with the same names; TCP cut down for windows of `WIN` bytes (8 KB): no window scaling, SACK or segments held out of order |
| `dosnet.h` | its table, as a program sees it: `drv_get("NET")` (DOS's API v9, slot 37) |
| `dosnet.c`, `dosnetc.h` | linked into the programs that wait: deadline receives, sleeps that keep the stack going, DNS, a name's address, TCP's waits, a connection read a line at a time (waiting, or not: `dn_rd_poll`), POSIX cksum |
| `dostls.c`, `dostls.h` | (N7) what C4IX's `tls.c`, built with `-D TLS_C4DOS`, asks of the machine: NET.SYS's socket through dosnet, a name to dial, the world window's random numbers' strength; FETCH's reader over TLS |
| `update.c` | (N8) UPDATE: C4DOS's system from a signed repository (`tools/mkdosrepo.py` writes one): /CHECK, install into the home drive's \SYSTEM, /SOURCE, /UNDO, and /BOOT for C4DOS's chain; INDEX's signature by the accelerators, the serials as pkg's (docs/c4dos-net.md, "Updating C4DOS") |
| `ftpdcore.c`, `ftpdcore.h` | FTPD's server, a step at a time (`ftpd_poll`): what FTPD runs in a loop, and grin's FTP Server window from a timer |

**Cooperative.** Nothing interrupts. The stack runs when a program calls
it (every call looks at the card first), when DOS waits at the prompt
(NET.SYS's idle hook), and on each of grin's passes. While a program that
never calls runs (a game), frames wait in the switch's queue of 64 and
are dropped past it.

**Memory.** Everything NET.SYS holds is in its data (~170 KB) or
allocated as it loads (each socket's TCP rings, `WIN` bytes each way),
none of it later. A call from another program runs in that
program's heap generation.

**Ownership.** A socket belongs to the program that made it, and DOS's
unload hook closes it when the program goes.

## The programs

| command | what |
|---|---|
| `IFCONFIG [NET0] [/ALL]` | the card (MAC, link), its address, mask, gateway, DNS, MTU, and frames each way |
| `IFCONFIG NET0 a.b.c.d[/n] [GW g] [DNS d]` | an address of one's own |
| `IFCONFIG NET0 DHCP`, `/RENEW`, `/RELEASE` | the card's address again; no address |
| `IPCONFIG ...` | `IFCONFIG` by its Windows name (it passes its words on) |
| `DHCP [/RENEW [/W S] \| /ON \| /OFF]` | the address in use and where it came from; the card's again, waited for; kept as one's own |
| `PING [-c N] [-i MS] [-s BYTES] [-W MS] HOST` | Linux's ping (`-n`, `-l`, `-w` too) |
| `NSLOOKUP NAME [SERVER]` | a name's address: the switch's machines, then DNS |
| `NETSTAT` | the sockets (TCP's state, queues, peers) and the counts |
| `NC [-v] [-w S] [-d] [-f FILE] [-c] HOST PORT`, `NC ... -l PORT`, `NC -u ...` | netcat: a TCP connection or one listened for, or UDP; `-f` sends a file, `-c` counts what comes (with `-v`, its POSIX cksum) |
| `FETCH [-o FILE] [-q] [-I] [-v] [-w S] URL` | an http:// URL's body (redirects followed, chunked bodies put together); `-I` the headers; `-v` the bytes, the rate and the cksum |
| `FTP [-s:FILE] [-r:S] [-n] [-v] [HOST [PORT]]` | DOS's and Windows' ftp: open, user, ls, dir, cd, lcd, get, put, delete, mkdir, size, cksum, quote, bye; passive mode; -r:S keeps trying a refused connection for S seconds |
| `FTPD [-p PORT] [-w] [-u USER:PASS] [-n COUNT] [-v] [DIR]` | DIR over FTP, one session at a time: anonymous and read-only unless `-u` and `-w`; passive mode |

**DHCP.** Every host already gives the card its address:
- libjs leases one for a card on the relay;
- c4pc leases one for a bridged machine, and c4pc-host for `--net lan:`;
- the switch gives the machines inside theirs.

NET.SYS takes it from the card, as C4IX's kernel does, and follows the
card when it changes (STATUS's 4). `DHCP` shows it and takes it again.

## Tests

`make test-c4dos-net` (`src/c4dos/tests/test-c4dos-net.sh`), on libjs's
`cli.js` (50 checks):
- **The driver:** C4DOS 1.1's banner, a driver file that is not there,
  and NET.SYS's refusals. With a card on `--net udp:`: IFCONFIG,
  IPCONFIG, and the prompt reading the console without blocking.
- **The protocols,** against `dosnet-peer.mjs`, a node machine at
  10.4.0.254 on the cable: PING with ARP, localhost and nobody, NSLOOKUP
  by its DNS, and its pings answered while C4DOS waits at `A:\>`.
- **DHCP,** on `libjs/tests/test-wsnet.mjs`'s own relay (`--c4dos DIR`):
  the lease, DHCP, `/OFF`, `/ON`, and PING to the gateway.
- **TCP:** 1 MB between two C4DOS machines; a round trip with C4IX
  (`src/c4bb/images`, or `C4IX_IMAGES`), checked by cksum at C4DOS's end;
  1 MB each way with C4DOS under `c4pc-host` (`./c4pc-host`, or
  `C4PC_HOST`). Measured: ~240-640 KB/s under `cli.js`, 2.4-3.9 MB/s
  under `c4pc-host`.
- **grin** (`make test-grin-net`, `libjs/tests/test-grin-net.mjs`): Control
  Panel's Network, Network Status, Ping, Download, File Transfer and FTP
  Server, with a second C4DOS on an in-process cable (docs/grin.md 3.7b).
- `make dosnet64` builds NET.SYS and the programs at 64 bits
  (`.dosnet64`), for 64-bit C4DOS; `make test-grin64` runs them at the
  prompt of c4pc-host64w, and grin's network windows on its display,
  against a 32-bit C4DOS under cli.js.
- **FETCH and FTP:** FETCH from C4IX's `httpd` (1 MB, its cksum, a 404,
  `-I`); FTP between two C4DOS machines (ls, dir, get with its cksum, a
  read-only FTPD refusing a put, FTPD `-w` taking one).
