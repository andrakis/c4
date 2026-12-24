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

Names: dotted addresses and `localhost`, then a HOSTS file (`\NET\HOSTS`,
then the current directory's: an address and its names a line, `#` a
comment, as Windows' and `/etc/hosts`), then the switch's machines, then
DNS.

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
| `FETCH [-o FILE] URL` | `http://` or `https://` to a file (`-I` the headers alone; `--ca FILE` other roots) |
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

## https

`FETCH https://` speaks TLS 1.2 with C4IX's libtls over BearSSL
(`src/c4ix/tls/tls.c`, built with `-D TLS_C4DOS` and
`src/c4dos/net/dostls.c`): the server's certificate is checked against
the roots in `\NET\CACERTS.CRT` (C4IX's bundle, `third_party/ca-certificates`)
or `--ca FILE`, its name against the URL's host, its dates against the
machine's date. The date and the random numbers for the keys are the
host's, through the world window; with no random numbers FETCH refuses.
Where the machine has the accelerators (c4pc, c4pc-host: measured there),
BearSSL's hashes and ciphers are the host's, about four times as quick.
FETCH is ~780 KB at 32 bits with BearSSL in it, ~1.4 MB at 64.

    A:\>FETCH -v -o PAGE.HTM https://example.com/

(-v names the TLS version and suite, the bytes, the rate and their
cksum.) A refusal says why: `unknown-issuer`, `expired`, `wrong-host`, `no-date`.

## Updating C4DOS

`UPDATE` brings C4DOS up to a newer version from a repository over the
network (plan-c4dos-net.md N8; the design is `~/gate/plans/n8-design.md`):

| command | does |
|---|---|
| `UPDATE /CHECK` | what the repository has, and which files differ from this system's |
| `UPDATE` | fetches the new system, checks it, and keeps it in the home drive's `\SYSTEM`: it starts when the machine starts again |
| `UPDATE /SOURCE URL` | another repository from now on (`HOME:\UPDATE.INI`) |
| `UPDATE /UNDO` | back to the system the disk has |

Control Panel's **Update** (System Update) runs the same in a DOS Prompt.

How it is trusted:
- A repository (`tools/mkdosrepo.py`) is an `INDEX`, its `INDEX.sig` and
  the files. INDEX starts `serial: STAMP`, then `c4dos MAJOR.MINOR BITS`,
  then a line per file: its path, size and SHA-256.
- INDEX.sig is the Ed25519 signature of INDEX, as the C4IX packages' is,
  by the packages' key (UPDATE carries its public half) or one in
  `\NET\KEYS\*.PUB`. So http is enough: nothing on the way can change an
  update unnoticed.
- The check is the machine's crypto accelerators' (c4pc, and libjs's for
  C4IX). Where there are none, UPDATE refuses: an update is never taken
  unchecked.
- Replays: the highest serial taken from each repository is kept, and an
  older INDEX (or one with no serial, once one was kept) is refused, as pkg
  does.

Where it goes: the page's system drive A: is the site's and cannot be
written, so an update lives in the home drive's `\SYSTEM`.
- Every file of the new system is staged in `HOME:\UPDATE`, fetched or
  copied, and checked, before `\SYSTEM` is replaced (its VERSION last).
- At boot, C4DOS reads `HOME:\SYSTEM\VERSION`. If it is newer, C4DOS runs
  the system drive's `\NET\UPDATE /BOOT`, which checks the signature and
  every file again, and starts the new C4DOS from `\SYSTEM` (with
  `/UPDATED`, so it never chains on).
- The new C4DOS reads a system file from `HOME:\SYSTEM` before A:: the
  overlay ([c4dos-design.md](c4dos-design.md)).

The public repository (`https://pkgs.jaithe.dev/c4dos/32/` and `64/`) is
published only on the user's word, as the packages are.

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
| FETCH https:// on c4pc-host, 256 KB | 1.6-1.7 MB/s; 400 KB/s with the accelerators off |
| the page's relay | 40 KB/s at most (the relay's limit) |

## Tests

| target | what |
|---|---|
| `make test-c4dos-net` | NET.SYS and every program under cli.js: two C4DOS machines and C4IX on localhost UDP cables, the DHCP relay test-wsnet makes, c4pc-host; FTPD's refusals |
| `make test-grin-net` | grin's network windows on the page's engine, with a second C4DOS on an in-process cable |
| `make test-grin64` | the programs and grin's windows at 64 bits, on c4pc-host64w's display, against a 32-bit C4DOS |
| `make test-c4dos-update` | the overlay and the boot's chain (cli.js); UPDATE against repositories of its own at 32 and 64 bits: what it refuses (signature, key, a changed INDEX, a file not INDEX's, an older version, a replay, no serial, no accelerators), the install, the next boot into it, a damaged staged file, /UNDO |
| `make test-c4dos-tls` | FETCH over https at 32 and 64 bits, against test-tls's servers and test CA through a QEMU user network: RSA, ECDSA, 256 KB by cksum; expired, untrusted and wrong-host certificates refused; the accelerators off; no random numbers refused |

The page on the public relay (`?system=c4dos`: `PING 8.8.8.8`, `FETCH
http://example.com/`) is checked by hand; the tests use relays of their
own.

## Still to come

The public update repository, on the user's word; a page check by hand
of `?system=c4dos` on the relay.
