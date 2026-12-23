# C4DOS's network

C4DOS 1.1 has a network: `NET.SYS`, a driver that CONFIG.SYS loads, with
ARP, IPv4, ICMP, UDP, TCP and loopback, and programs in `\NET` that use
it: `PING`, `IFCONFIG`, `FETCH`, `FTP`, `FTPD` and the rest. grin has
windows for it. It runs wherever C4DOS has a network card: the page
(libjs), c4pc's hypervisor and `c4pc-host`, at 32 bits and at 64. C4DOS
stays single-tasking: the driver does its work while DOS waits (at the
prompt, in a program's waits, between grin's events), through API v9's
idle hooks.

The plan it was built from is `plan-c4dos-net.md` (N0-N8). This page is
how to use it; [c4dos-design.md](c4dos-design.md) has API v9 (slots
36-42), and [src/c4dos/net/README.md](../src/c4dos/net/README.md) has
every program, file and test.

## Turning it on

One line in CONFIG.SYS, below `DEVICE=CLOCK.SYS` (the driver needs the
clock for its timers):

    DEVICE=\NET\NET.SYS

The page's DOS disk (`?system=c4dos`) and c4pc's `c4dos` disk have it,
and `PATH \GRIN;\BIN;\NET` in AUTOEXEC.BAT. Where the machine has no card
the driver says so at boot and is not loaded, which costs nothing else:

    NET.SYS      c4net driver, C4DOS 1.1
                 not installed: no network card

With a card:

    NET.SYS      c4net driver, C4DOS 1.1
                 installed: 52:54:00:c4:00:06  10.4.0.7/24
                 ARP, IPv4, ICMP, UDP, TCP; 8 sockets, windows of 8192 bytes. IFCONFIG shows and sets it

Its options: `DEVICE=\NET\NET.SYS [IP=A.B.C.D/N] [GW=A.B.C.D]
[DNS=A.B.C.D] [SOCKETS=N] [WIN=BYTES] [QUIET]`: a fixed address, the
sockets (8), TCP's window (8 KB, up to 32 KB), no banner. `IFCONFIG` sets
a fixed address while it runs.

## Where the card and the address come from

| machine | the card | the address |
|---|---|---|
| the page, `?system=c4dos` | on the relay, by default (`?net=0` none, `?net=N` the tabs' hub) | libjs's lease from the relay (DHCP) |
| c4pc's hypervisor, NAT | the switch | the switch's 10.4.0.ID+1 |
| c4pc, bridged | the LAN | c4pc's own lease |
| `c4pc-host --net lan:` | the LAN | c4pc-host's lease |
| `c4pc-host --net udp:`, `cli.js --net udp:` | a cable to another machine | fixed: 10.4.0.N+1 (`--net-id N`) |

NET.SYS never speaks DHCP itself: the card's host leases for it, as for
C4IX. `DHCP` shows the address in use and where it came from, `DHCP
/RENEW` takes the card's again (waiting for it), `DHCP /ON` the same
without waiting, and `DHCP /OFF` keeps the one in use whatever the card
says later.

## At the prompt

| command | what it does |
|---|---|
| `IFCONFIG` (or `IPCONFIG`) | the card, the address, the route, DNS; `IFCONFIG NET0 A.B.C.D[/N] [GW A.B.C.D] [DNS A.B.C.D]` sets them, `IFCONFIG NET0 DHCP` takes the card's again |
| `PING HOST` | ICMP echo: `-c COUNT`, `-i MS`, `-s BYTES`, `-W MS` |
| `NSLOOKUP NAME [SERVER]` | a name's address by DNS |
| `DHCP` | the address and where it came from (`/RENEW`, `/ON`, `/OFF`) |
| `NC` | TCP: connect or listen (`-l`), send a file (`-f`), take one (`-d`), and its POSIX cksum (`-c`); `-u` UDP |
| `NETSTAT` | the sockets, and the card's counts |
| `FETCH [-o FILE] URL` | `http://` to a file (`-I` the headers alone) |
| `FTP [HOST]` | DOS's and Windows' ftp: `open`, `ls`, `get`, `put`, `cksum`, `quote`...; `-s:FILE` a script, `-r:S` tries a refused connection again for S seconds |
| `FTPD [DIR]` | serves DIR over FTP, one session at a time: anonymous and read-only unless `-w` and `-u USER:PASS` |

A program that runs while the network is busy is no problem: each one
waits through DOS, so the driver keeps answering pings and keeps TCP's
windows moving. A program that ends closes its sockets (the unload hook).

## In grin

Program Manager's **Network** group shows where NET.SYS has a card:

- **Control Panel > Network**: the address by the lease, or fixed, with
  its prefix, gateway and DNS (GRIN.INI keeps them).
- **Network Status**: the card, the address, frames and bytes each way
  with their rates, the sockets.
- **Ping**, **Download** (`http://` to the home drive, with its progress),
  **File Transfer** (an FTP client: the server's files in a list, Get and
  Put) and **FTP Server** (FTPD's server in a window: B: over FTP).

None of them waits: each takes the next step of what it was asked on a
timer, so grin goes on meanwhile ([grin.md](grin.md) 3.7b).

## Writing a program that uses it

`drv_get("NET")` (API slot 37) is NET.SYS's table: socket, bind, connect,
listen, accept, send, receive, close, the route and the names, as
`src/c4dos/net/dosnet.h` lays them out (magic `C4NT`, version 3). Link
`src/c4dos/net/dosnet.c` for what waits: a receive with a deadline, a
sleep that keeps the stack going, DNS, TCP's waits, a connection read a
line at a time (`dn_rd_line`; `dn_rd_poll` never waits), POSIX cksum. The
Makefile's `dosnet32` and `dosnet64` rules link the programs with the
bare libc; grin's windows link `dosnet.c` beside `import.c`.

## How fast

Measured (plan-c4dos-net.md N3-N5), 1 MB over TCP:

| between | rate |
|---|---|
| two C4DOS machines under cli.js | 240-640 KB/s |
| C4DOS to C4IX, and back | 585 KB/s, 210 KB/s |
| C4DOS on c4pc-host, either way | 2.4-3.9 MB/s |
| FETCH, FTP get under cli.js | 205 KB/s, 174 KB/s |
| the page's relay | 40 KB/s at most (the relay's limit) |

## Tests

| target | what |
|---|---|
| `make test-c4dos-net` | NET.SYS and every program under cli.js: two C4DOS machines and C4IX on localhost UDP cables, the DHCP relay test-wsnet makes, c4pc-host; FTPD's refusals |
| `make test-grin-net` | grin's network windows on the page's engine, with a second C4DOS on an in-process cable |
| `make test-grin64` | the programs and grin's windows at 64 bits, on c4pc-host64w's display, against a 32-bit C4DOS |

The page on the public relay (`?system=c4dos`: `PING 8.8.8.8`, `FETCH
http://example.com/`) is checked by hand; the tests use relays of their
own.

## Still to come

`https://` for FETCH (N7, BearSSL as C4IX has it), and updating C4DOS
over the network (N8).
