# C4DOS's network: NET.SYS and its programs

C4DOS 1.1's network, as a driver that loads: `DEVICE=NET.SYS` in
`CONFIG.SYS` (below `DEVICE=CLOCK.SYS`), and the programs here. A C4DOS
without the line is as it was. The plan, with what comes next (TCP, FETCH,
FTP and FTPD, grin's windows, https, updates), is helios
`~/gate/plans/plan-c4dos-net.md`.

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
DEVICE=NET.SYS [IP=a.b.c.d/n] [GW=a.b.c.d] [DNS=a.b.c.d] [SOCKETS=n] [QUIET]
```

| file | what |
|---|---|
| `netsys.c` | the driver: the card, ARP, IPv4, ICMP echo (answered here), UDP, loopback, and sockets for UDP and ICMP. The protocol code is C4IX's (`src/c4ix/net.c`), with the same names |
| `dosnet.h` | its table, as a program sees it: `drv_get("NET")` (DOS's API v9, slot 37) |
| `dosnet.c`, `dosnetc.h` | linked into the programs that wait: deadline receives, sleeps that keep the stack going, DNS, a name's address |

**Cooperative.** Nothing interrupts. The stack runs when a program calls
it (every call looks at the card first), when DOS waits at the prompt
(NET.SYS's idle hook), and on each of grin's passes. While a program that
never calls runs (a game), frames wait in the switch's queue of 64 and
are dropped past it.

**Memory.** Everything NET.SYS holds is in its data (~170 KB), none of it
allocated after it loads. A call from another program runs in that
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

**DHCP.** Every host already gives the card its address:
- libjs leases one for a card on the relay;
- c4pc leases one for a bridged machine, and c4pc-host for `--net lan:`;
- the switch gives the machines inside theirs.

NET.SYS takes it from the card, as C4IX's kernel does, and follows the
card when it changes (STATUS's 4). `DHCP` shows it and takes it again.

## Tests

`make test-c4dos-net` (`src/c4dos/tests/test-c4dos-net.sh`), on libjs's
`cli.js` (27 checks):
- **The driver:** C4DOS 1.1's banner, a driver file that is not there,
  and NET.SYS's refusals. With a card on `--net udp:`: IFCONFIG,
  IPCONFIG, and the prompt reading the console without blocking.
- **The protocols,** against `dosnet-peer.mjs`, a node machine at
  10.4.0.254 on the cable: PING with ARP, localhost and nobody, NSLOOKUP
  by its DNS, and its pings answered while C4DOS waits at `A:\>`.
- **DHCP,** on `libjs/tests/test-wsnet.mjs`'s own relay (`--c4dos DIR`):
  the lease, DHCP, `/OFF`, `/ON`, and PING to the gateway.
