# Networking for C4IX on c4pc: the plan

Written 2026-11-26 for the user's question: *"Plan the networking feature.
I'm unsure if full TCP/IP is the way to go first and want to see what you
propose. Try to get a version working -- I'd like to see tools like `ping`
and some way to talk between VMs on the hypervisor. Outside networking not
needed yet."*

Branch `c4pc-net` (helios `~/git/c4-pc-net`, cut from c4pc 968eafa). A copy
of this file is `docs/c4pc-network.md` there, with what was built and
measured added as it went.

## The recommendation, in short

**Real protocols on a paravirtual card, from the first day -- but only the
small half of TCP/IP to start: Ethernet, ARP, IPv4, ICMP echo and UDP. TCP
second.**

- Not full TCP/IP first. TCP is most of a stack's code and nearly all of
  its subtlety (state machine, retransmission, windows, the timers), and
  nothing the user asked for -- `ping`, and VMs talking -- needs it: ICMP
  echo is ping, and UDP datagrams carry a chat or a `nc -u` session.
- Not a private VM-to-VM channel either. A pipe between two machines would
  be quicker to build by a day, then thrown away: it shares nothing with
  what real networking needs. Ethernet frames, ARP and IPv4 cost little
  (about 600 lines of c4 in the kernel), and with them the switch is an
  ordinary learning switch, frames can be dumped as pcap and read in
  Wireshark, and the day a real NIC is added the same frames go out of it.
- The guest's card is **paravirtual** (a window of registers, as the disks'
  BLK window is), not an emulated NE2000/RTL8139/e1000. An emulated card is
  device-model code in c4pc *and* libjs plus a harder driver in C4IX, and
  buys nothing for c4 guests: nobody runs another OS's driver against it.
  An emulated real card's register set is what the *PC* needs at the
  outside edge (c4pc driving the PC's e1000), and that is the host's
  driver, not the guest's (milestone N4).

## The layers, and where each lives

```
 C4IX userland     ping   ifconfig   nc -u   (talk = nc -u both ways)
                   ---- syscalls: SOCKET BIND SENDTO RECVFROM NETCTL ----
 C4IX kernel       net.c: sockets (fds, VN_SOCK), UDP, ICMP, IPv4, ARP,
                   loopback, the c4net driver (polled each ms, in the trap)
                   ---- page 0: the NET window, 0x580-0x59c (kernel's) ----
 c4 machine        c4net card: MAC, address, a queue of received frames
 (c4pc net.c)      ---- frames ----
 hypervisor        the switch (c4pc net.c): a port per machine, by MAC,
                   broadcast to all; wakes a napping machine on delivery
 later             an uplink port: the PC's NIC (e1000) bridged or NATed (N4);
                   libjs: a port over BroadcastChannel or a WebSocket (N2)
```

### The card: the NET window

Eight registers in every machine's page 0, the kernel's alone (the MMU's
IOPM gives user mode none of it, as with BLK), present when the machine has
a port (INFO's bit `C4I_NET`, 0x1000000):

| reg | | |
|---|---|---|
| 0x580 STATUS | r | 1 a port (the link: none while unplugged, vm net NAME none), 2 frames waiting, 4 the MAC, address or route changed (vm net: "Bridged" and "Networks" below) |
| 0x584 MAC0 | r | the MAC's first four bytes (low byte first) |
| 0x588 MAC1 | r | its last two |
| 0x58c IP | r | the port's address: 10.4.0.N+1 for VM N inside, the LAN's when bridged; 0 none yet |
| 0x590 ADDR | w | physical address for the next command |
| 0x594 LEN | w | its length |
| 0x598 CMD | w | 1 send LEN bytes at ADDR; 2 the next frame received into ADDR (LEN at most); 3 an address for the name at ADDR; 4 the route (N4): word LEN of {gateway, DNS server, prefix bits, MTU}, 0 with no router; 5 the change seen (STATUS's 4 cleared); r: the result (bytes, or the address; -1) |
| 0x59c RXQ | r | frames waiting |

A frame is copied on each command, as a disk's sectors are. Rings shared
with the host (virtio's way) would save the copy and the register writes;
at a few thousand frames a second they are not worth it yet, and the
window can grow a ring mode later without the stack changing.

### The switch

In c4pc's `net.c`: up to 16 ports, one per machine, each with a queue of 64
frames. A frame goes to the port whose MAC it names, or to every other
port when broadcast or multicast; one for a MAC no port has is dropped
(on nat it goes to the uplink, when there is one). The switch gives each
port its MAC, so it never has to learn one. (libjs's switch learns them:
"libjs's switch", below.) Delivery wakes the machine if it naps (a
guest's nap ended as `vm send` ends it; VM 0's nap loop looks at its
queue). The switch has its own lock: machines on different processors send
at once. MACs are 52:54:00:c4:00:ID, addresses 10.4.0.(ID+1)/24 -- VM 0 is
10.4.0.1 -- and CMD 3 answers a machine's name (`ping one`) or `vmN`.

### The kernel

`src/c4ix/net.c`, one module: the driver (polled each millisecond of the
machine's clock where the scheduler looks at its queues -- a register read
when nothing waits), ARP (a table of 16, one packet held while it asks),
IPv4 (no options, no fragments: the MTU is 1500 and UDP payloads stop at
1472), ICMP (echo answered in the kernel; replies to ping's sockets), UDP,
and loopback (127.0.0.1 and the machine's own address never reach the
card). Sockets are file descriptors (a new vnode type, VN_SOCK): a task
blocks in RECVFROM as a pipe's reader does (the scheduler's poll queue),
with a deadline, and close() frees it.

Syscalls (three words each, as every C4IX syscall):

| | | |
|---|---|---|
| 258 SOCKET (kind) | 1 UDP, 2 ICMP echo | an fd |
| 259 BIND (fd, port) | a UDP port, or ICMP's ident (0: one is chosen) | the port |
| 260 SENDTO (fd, msg) | msg = {buf, len, ip, port} | bytes, or -1 (no route, ARP gave up) |
| 261 RECVFROM (fd, msg) | msg = {buf, len, ip out, port out, deadline ms (0 none, -1 don't wait)} | bytes, -1, -2 timed out |
| 262 NETCTL (op, a, b) | 0 the card's counts into a (b words), 1 set the address (a ip, b mask bits), 2 resolve the name at a, 3 the sockets into a (8 words each, b words at most) | |
| 263 CONNECT (fd, ip, port) | a TCP connection (N3) | 0, -1 no route or reset, -4 refused, -2 timed out (5 s) |
| 264 LISTEN (fd, backlog) | after BIND; backlog 1 to 32 | 0 or -1 |
| 265 ACCEPT (fd, peer) | the next connection, waited for; peer = {ip, port} out (or 0) | its fd; -24 (EMFILE) no fd free, the connection left queued |
| 266 SHUTSOCK (fd) | no more to send: the FIN after what is queued | 0 or -1 |
| 267 POLL (list, n, ms) | n entries {fd, events, revents} (64 at most), any fds: POLLIN 1, POLLOUT 4, POLLERR 8, POLLHUP 16, POLLNVAL 32; ms -1 no limit, 0 none | how many have revents, 0 timed out, -1 |
| 269 FCNTL (fd, cmd, arg) | (N5) any fd, Linux's numbers: 3 F_GETFL and 4 F_SETFL (O_NONBLOCK 2048 and O_APPEND, on what the fd's dups share), 1 F_GETFD and 2 F_SETFD (FD_CLOEXEC), 0 F_DUPFD (the lowest free fd from arg) | the flags, 0, or the new fd; -1 |
| 270 SOCKINFO (fd, op, out) | (N5) 0 its own {ip, port} into out (ip 0 until it has a peer), 1 its peer's, 2 its kind, 3 what a connect has come to, left for CONNECT to take | 0; op 1 -1 with no peer; op 2 the kind; op 3 0, -5 under way, -4 refused, -2 timed out, -6 reset or no route; -1 not a socket |

(N5) CONNECT on a UDP socket gives it a peer: only the peer's datagrams are
taken, write sends one to it and read takes the next; ip 0 forgets it.

ACCEPT's third word, C4IX_O_NONBLOCK (2048), makes the connection's fd
not wait (accept4's SOCK_NONBLOCK): a read with nothing is -1, a write
takes what there is room for.

With no fd free ACCEPT is -24, EMFILE, at once, and the connection stays
on the queue for an accept once one is closed, as POSIX's accept leaves
it. It once took the connection first and, with no fd for it, closed it:
its client, its request sent, got a reset (httpd out of fds under hload).
Should the fd be gone by the time the connection is taken (another of the
program's threads opened one), the connection goes back on the queue in
its place (`net_requeue`).

A TCP socket's fd is read and written as a pipe's: read waits for bytes
and returns 0 at the connection's end; write waits for room for all of
them (8 KB at most at once); AVAIL (`uavail`) is the bytes waiting, -1 at
the end; SYS_EVWAIT with pipes set wakes for a socket too.

### Userland

- `ifconfig` -- net0 (its MAC, address, mask, frames and bytes each way,
  drops) and lo; `ifconfig net0 10.4.0.9/24` sets it.
- `ping [-c N] [-i MS] [-s BYTES] HOST` -- Linux's output and summary
  (transmitted, received, loss, min/avg/max). HOST: a dotted address, a
  machine's name, or `vmN`.
- `nc -u HOST PORT` and `nc -u -l PORT` -- netcat's UDP mode: stdin's lines
  out as datagrams, what comes printed. Two machines each running one is
  the talk program; `echo hi | nc -u one 7000` a one-shot message.
- (N3) `nc HOST PORT` and `nc -l PORT` -- the same over TCP, until both
  sides have closed (stdin's end sends the FIN; the other side's FIN ends
  nc at once only when it is typed at the console, else stdin still goes
  out to its end); `-w SECS` ends an idle connection; `nc -l -e PROG
  PORT` runs PROG with the connection as its stdin, stdout and stderr
  (`nc -l -e sh 2323`: a machine's shell for another; `nc -l -e cat 7`
  an echo server).
- (N3) `netstat` -- each socket (protocol, bytes queued each way, local and
  peer's address, TCP state) and TCP's counts (segments, timeouts, resets).
- `httpd [-p PORT] [-q] [-d] [-n COUNT] [-A PREFIX=UPSTREAM]... [-Q N] [DIR]`
  -- a directory's files over HTTP/1.0 (GET, HEAD; a directory's
  index.html or a list of it), DIR `/var/www` if it is not given, read as
  `www` (or `nobody`) whoever starts it, its connections at once in one task through
  poll; `-d` in the background; keep-alive when asked (2026-12). `-A`
  passes a path's requests to a program, through pipes or TCP
  (docs/codeengine.md, "httpd's upstreams").
- `hload [-n N] [-c C] [-t T] [-k] [-i] [-s S] [-q] [-B] URL` -- an HTTP load
  maker after Apache's `ab`: N requests, C at once, from T threads, and
  ab's report (2026-12, below).

### libjs, the browser machine

Nothing above is c4pc's alone except the switch: the NET window is plain
page-0 registers, so `libjs/net.js` would be the same eight registers
(frames to and from a JS port). Ports for libjs: two tabs of the same page
through a BroadcastChannel (two browser machines pinging each other with
no server at all), or serve.mjs as a switch over a WebSocket, and cli.js
over a UDP socket to another cli.js or c4pc-host -- the same frames, so a
browser machine and a c4pc guest could share one switch. The kernel is the
same kernel: it looks for `C4I_NET` and stays quiet without it. That is
milestone N2.

Since 2026-12-07 the page's C4IX also has the internet, jor1k's way: the
card on a relay, a WebSocket whose messages are frames, with libjs leasing
the address by DHCP and handing it down through the window, as c4pc does
for a bridged machine. See "libjs on a relay" below.

## Milestones

- **N1 (this session): host-only ping and talk.** The NET window and the
  switch in c4pc (hypervisor guests and VM 0), net.c in C4IX, `ping`,
  `ifconfig`, `nc`; a QEMU test (`src/c4pc/tests/test-c4pc-net.sh`): VM 0 and two
  guests, ping each way, a datagram across, the counters. The ISO's steps
  below.
- **N2: the card outside the hypervisor.** c4pc-host `--net udp:PORT:PEER`
  (two hosts on one PC ping each other: a fast test with no QEMU); libjs
  net.js with a BroadcastChannel port and cli.js's UDP; Machines' Network
  tab (each port's counts in INFO). **Built (2026-11-26): below.**
- **N3: TCP.** connect/listen/accept, streams as fds (read and write, so
  `cat`, sh's redirections and pipes work over a connection),
  retransmission and a fixed window first; `nc` without -u, a `telnetd`
  giving a guest's shell to another machine, a small `httpd`; select/poll
  over sockets (uevwait learns them). **Built (2026-11-26): below**; the
  httpd and a real poll with N2. `nc -l -e sh` is the telnetd.
- **N4: the outside world.** c4pc drives the PC's NIC (e1000/82540EM: QEMU,
  VMware and VirtualBox all offer it; virtio-net after), and the switch
  gets an uplink port: NAT for the guests (simplest for the user: no
  addresses to hand out on the LAN) or a bridge; a DHCP client for VM 0, a
  DNS resolver; packet dumps (`vm netdump`, pcap). **Built (2026-12-04):
  NAT, below**; the bridge, virtio-net and `vm netdump` not yet.
- **N5**: the C4IX socket API in libc as BSD's (`socket`, `sendto`, ...),
  so ports that want networking (jor1k's, games' multiplayer) compile.
  **Built (2026-12-05): below**; Quake's LAN play and Busybox's network
  applets on it come after.

## Risks

- **Waking a napping machine.** C4IX naps up to 100 ms when idle; a frame
  must end the nap or ping times are 100 ms. Guests: the switch ends the
  nap as `vm send` does; VM 0: its nap loop checks the queue. Measured in
  N1's test.
- **Processors at once.** Guests run on processors of their own: the
  switch's queues are under its own lock, and each machine's card is only
  its kernel's (one command at a time under its own klock).
- **Copies and polls.** Per-frame register commands and a poll each ms are
  fine for ping and chat; bulk transfers (N3) may want rings and an
  interrupt (a hard IRQ trap) -- measure first.
- **No TCP yet** means no streams: `nc` is UDP only and a lost datagram is
  lost (the switch drops only when a queue of 64 is full). *(N3 has TCP.)*
- **c4's C** (c4lc): no unsigned arithmetic the stack can lean on; header
  fields are built a byte at a time with masks, and checksums in ints.
- **The shared files.** The CPU 0 session is changing `engine.c`, `hv.c`
  and `pc.c`: the net code is in new files (`src/c4pc/net.c`,
  `src/c4ix/net.c`, the programs), and those three get a few lines each.

## N1: what was built (2026-11-26)

Everything in N1 above works, in QEMU with KVM: `make test-c4pc-net`
(`src/c4pc/tests/test-c4pc-net.sh`) passes on 4 processors (the guests on their
own) and on 1 (everything on processor 0 in turn).

| file | |
|---|---|
| `src/c4pc/net.c` (new) | the card (NET window) and the switch |
| `src/c4pc/pc/hv.c` | a port for each machine as it starts, VM 0's at `hv_init`; a frame ends a guest's nap (`hv_net_kick`), and a nap asked for with a frame waiting is none |
| `src/c4pc/engine.c`, `c4pc.h` | the window in `dev_rd`/`dev_wr`; INFO's `C4I_NET` |
| `src/c4pc/pc/pc.c`, `par.c` | VM 0's nap ends for a frame (its nap loop, and `par_after` when its other CPUs run) |
| `src/c4ix/net.c` (new) | the kernel's stack |
| `src/c4ix/sys.c`, `vfs.c`, `sched.c`, `boot.c`, `c4ix.h` | syscalls 258-262, VN_SOCK, the poll each ms in the trap, `net_init` |
| `src/c4ix/include/c4ix_net.h`, `user/ping.c`, `ifconfig.c`, `nc.c` (new) | userland |
| `src/c4pc/tests/test-c4pc-net.sh`, `qser.py` (new) | the test |

**Measured** (QEMU KVM on helios, 4 processors): ping VM 0 to a guest 2 ms,
guest to guest 1-2 ms, a guest to VM 0 1-4 ms, loopback under 1 ms (C4IX's
clock counts whole milliseconds). Getting there took two fixes:

- The trap took frames in *after* the scheduler had polled its blocked
  tasks, so ping's reply reached its socket just after the look, and the
  idle task's 100 ms nap came first: pings of 100-300 ms. The card is now
  read first.
- VM 0 runs on two CPUs (par.c). When its CPU 0 napped while the other ran,
  `par_after` slept the whole nap without looking at the card: VM 0's first
  answer to a guest came 95 ms late. It now looks every 2 ms.

Not done in N1: TCP, `write()` on a socket (no connected sockets yet), ICMP
"port unreachable", ARP entries never expire (MACs are fixed by machine id,
so nothing goes stale), Machines' Network tab (`net_counts` is there for
INFO), c4pc-host and libjs (N2).

## N3: TCP (2026-11-26)

TCP in the kernel's `src/c4ix/net.c`, nothing in c4pc: the card and the
switch carry its segments as any frame. `make test-c4pc-net` has it, and
passes on 4 processors and on 1.

**What it does.** The handshake both ways (CONNECT; LISTEN with a backlog
of up to 32 and ACCEPT), the MSS option on a SYN, both closes (SHUTSOCK, and
close() sending the FIN, or a RST when bytes came that were never read),
TIME_WAIT (2 s), a RST for a port nobody listens on (`connection
refused`). A retransmission timer from a round-trip estimate (RFC 6298:
200 ms at least, doubling to 8 s), going back to the first byte
unacknowledged; a shut window probed a byte at a time; a peer silent
through 8 timeouts (5 for the handshake, about 5 s) gets a RST and the
socket an error. Sequence numbers work on the 64-bit word too (`sdiff`).

*(As built in N3 the window was 8 KB each way, later 32 KB, and what came
out of order was dropped. Since 2026-12-21 the rings grow, both ends
scale the window, what comes out of order is held and SACKed, and the
sender has a congestion window and fast retransmit: "Long round trips",
below.)*

**What it leaves out:** Nagle, delayed ACKs (each segment with data is
ACKed), urgent data, timestamps, simultaneous open, keepalives. A
connection is 64 KB of the kernel's to start with (its two rings of 32 KB,
in its tcb), made the first time a slot is used and kept for the next; a
ring that grew is given back when the slot is; 64 sockets at most.

**Streams as fds.** read() waits as a pipe's reader does (the scheduler's
poll queue) and says 0 at the end; write() waits a millisecond at a time
for room (a TCP ack wakes nothing a blocked task sleeps on) and takes all
of a write of up to the send ring's size at once, so programs that never look for a short
write (cat) are right; AVAIL is the bytes waiting, -1 at the end;
SYS_EVWAIT's pipes include sockets (`sched_netgen`), so a program waiting
for its stdin or a socket sleeps until either has something. So `nc -l -e
sh` gives a shell (it reads its stdin and writes its stdout as it would a
terminal's), and the test copies VM 0's `/bin/sh` (41 KB) to b's `nc -l -e
cat` and back, the CRCs the same.

**Loopback** (a connection to localhost or the machine's own address)
needed one change: a datagram round inside is queued and taken in as the
net call that sent it ends. Taken in at once, from inside the send, TCP's
answer arrived before the sender had noted what it had sent: the ACK of a
FIN was taken for one of something never sent, and the connection sat in
LAST_ACK until the timer sent the FIN again.

**Measured** (QEMU KVM, helios, 4 processors): the whole test sends 257
segments from VM 0 with no timeouts and no resets: nothing was sent
twice.

| file | |
|---|---|
| `src/c4ix/net.c` | TCP (`tcp_*`), the sockets' slots (`sock_new`), loopback's queue (`lo_drain`, `net_unlock`) |
| `src/c4ix/sys.c` | syscalls 263-266; write() on a socket (`sys_nap`: a ms, and the syscall again) |
| `src/c4ix/vfs.c`, `sched.c`, `c4ix.h` | write and AVAIL on VN_SOCK; `sched_netgen`, sockets in SYS_EVWAIT; the trap's net_tick while TCP sockets are open |
| `src/c4ix/include/c4ix_net.h`, `user/nc.c`, `user/netstat.c` (new) | `uconnect`, `ulisten`, `uaccept`, `ushutdown`, `unetsocks`; nc's TCP, `-e`, `-w`; netstat |
| `src/c4pc/tests/test-c4pc-net.sh` | TCP's checks |

Not done in N3: an `httpd`; `select`/`poll` proper (SYS_EVWAIT does for
now) -- both since, below; SO_REUSEADDR and friends (a listener's port may
be bound again while its old connections finish, nothing else); the BSD
socket API (N5).

## poll, httpd and N2 (2026-11-26)

**poll** (syscall 267, `upoll` in `c4ix_net.h`; `uselect` over it, its sets
two words of 32 fds) works on any fd: a pipe (POLLIN with data, POLLHUP
with no writer left; its write end always POLLOUT, a pipe grows), a socket
(POLLIN as AVAIL says, a listener with a connection waiting; POLLOUT with
room in the send ring; POLLHUP closed both ways; POLLERR reset or timed
out), the console (POLLIN with a key), and files (always both). It looks
once; with nothing, the task sleeps on the scheduler's poll queue, and each
millisecond the scheduler looks again -- but only when some pipe or socket
has changed since (`sched_pipegen`, as SYS_EVWAIT's), or the console is
among them. What it waits for is copied into the kernel (a slot each in
sys.c's table, `sys_pollready`): under the MMU another task's trap cannot
read the poller's own list. A wake runs the call again (`sys_restart`),
which finds its slot and its deadline; the slot is freed when the call
returns or the task ends (`sys_pollgone`). `nc` waits with it now (its
connection and its stdin) where it looked every 10 ms.

**httpd** (`src/c4ix/user/httpd.c`): one task, 16 connections at once, each
taken with ACCEPT's C4IX_O_NONBLOCK so that nothing waits but the poll: a
request read as it comes, its answer sent as there is room, a file 2 KB at
a time, a directory's list made as it is sent. HTTP/1.0, `Connection:
close`; 301 for a directory named without its `/`, 403, 404, 501, a 503
for the seventeenth; a request ends at its empty line or at the client's
FIN, so `echo "GET / HTTP/1.0" | nc host 80` is one. It takes no more connections
at once than it has fds for, two each (its socket's and its file's, of
those free when it starts): more wait on the queue, the listener not
polled, until one is closed. An accept that fails (EMFILE, ENFILE: the
connection left queued) with none open is tried again 100 ms on, not at
once, which would fail at once again, over and over. `-d` starts a copy and
returns (so `vm send b httpd -d /` gives a guest one
in the background), `-n COUNT` ends it after COUNT answers.

**N2, the card outside the hypervisor.** c4pc's switch has an uplink
(`net_uplink_fn`, `net_inject`): every frame no port is named by goes out
of it, broadcasts too, and what comes in goes to the ports as a machine's
would. `c4pc-host --net udp:LPORT:[HOST:]PPORT --net-id N` makes the uplink
a UDP socket (a frame a datagram) and the machine N on it (MAC
52:54:00:c4:00:N, 10.4.0.N+1). libjs has the same card (`libjs/net.js`,
the same registers, INFO's C4I_NET): `cli.js --net udp:...` the same way,
so a cli.js and a c4pc-host are machines on one cable, and in the page,
`?net=N` (Settings: Network) puts the tab on a hub of the page's tabs (a
BroadcastChannel), machine N. Beyond the switch, `vmN` resolves to
10.4.0.N+1. A machine with --net runs on the real clock, its naps waited
out on the socket (c4pc-host) or paced with the time a frame cut short
given back (cli.js, as the page's worker does for a key): TCP's timers
mean the same on both ends.

`c4pc-host --net lan:IFACE` (2026-12-12, docs/c4ix-pi.md) bridges the
card onto the host's own Ethernet instead: a raw socket (AF_PACKET,
CAP_NET_RAW) is the switch's PC card, as e1000 is in the bridged mode
below, and the machine is a station of the LAN with a MAC of its own
(06:...) and the LAN's DHCP lease. It is how C4IX is on the LAN from a
Raspberry Pi.

Machines' **Network** tab (Load) shows each machine's card: its address,
frames in and out, drops, and bytes a second each way over the last minute
(INFO's `net` and `netip`, from hv.c); Overview's net box the switch's
traffic, all of it.

Inside any C4IX -- a guest, the control, the bare PC, the page -- the
desktop's System Monitor has a **Network** tab of its own machine's card
(`taskmgr.c`, 2026-12): where it is (bridged, behind the router, or the
switch alone, as `ifconfig` decides), its address, mask, gateway, DNS and
MAC, its counts, a minute of bytes a second each way, and the sockets as
`netstat` lists them. It reads NETCTL 0 and 3 each second, so a bridged
machine's new lease shows at the next; with no card (the page without
`?net`) it says loopback is all there is.

`make test-c4pc-hostnet` (`src/c4pc/tests/test-c4pc-hostnet.sh`, no QEMU): two
c4pc-hosts, then cli.js and a c4pc-host, a ping each way's replies, b's
`/bin/` over HTTP, a line over TCP; round trips of 1 to 20 ms. `make
test-c4pc-net` has httpd: b's lists, the 301 and the 404, `/bin/sh`
fetched twice at once (the same bytes), a HEAD typed at a's nc. In a
browser, by hand over CDP, `libjs/tests/web-net.mjs`: two tabs, `?net=1`
and `?net=2`, C4IX's desktop in each, a ping (2-3 ms) and b's `/bin/`
fetched by a; `libjs/tests/test-net.mjs` (in test-libjs) the card itself.

| file | |
|---|---|
| `src/c4ix/sys.c`, `sched.c`, `vfs.c`, `net.c`, `task.c`, `c4ix.h` | SYS_POLL (its table, `sys_pollready`), `vfs_pollev`, `net_pollev`, `net_room`; ACCEPT's O_NONBLOCK, a short write without waiting |
| `src/c4ix/include/c4ix_net.h` | `upoll`, `uselect`, `uaccept4` |
| `src/c4ix/user/httpd.c` (new), `user/nc.c` | httpd; nc's waits through poll |
| `src/c4pc/net.c`, `host.c`, `c4pc.h` | the uplink; c4pc-host's `--net`, `--net-id`, the real clock |
| `src/c4pc/pc/hv.c`, `src/c4ix/user/desktop/machines.c` | INFO's net counts; the Network tab, Overview's net |
| `libjs/net.js` (new), `bus.js`, `boot.js`, `c4m.js`, `ap.js`, `cli.js`, `worker.js`, `page.js`, `web/app.js` | the card; cli.js's `--net`, the page's `?net=N` |
| `src/c4pc/tests/test-c4pc-hostnet.sh` (new), `test-c4pc-net.sh` | the checks |

## hload, keep-alive, and what loading httpd found (2026-12-03)

**hload** (`src/c4ix/user/hload.c`), after Apache's `ab`:

```
hload [-n N] [-c C] [-t T] [-k] [-i] [-s S] [-q] [-B] [http://]HOST[:PORT][/PATH]
```

- N requests (1), C at once (1), from T threads (1; docs/c4ix-threads.md).
  Each thread polls its share of the C connections, 64 at most.
- `-k` asks for keep-alive, and keeps a connection for the next request
  when the answer says it may. `-i` sends HEADs. `-s` is a request's
  limit in seconds (30). `-q` leaves out the "Completed" lines.
- The report is ab's:
  - requests a second, time per request, transfer rate;
  - Connect, Processing, Waiting and Total: min, mean, sd, median, max;
  - the percentiles.
- Times are the machine's milliseconds. Failed requests are counted by
  kind (Connect, Write, Receive, Length, Exceptions) and not timed.
- A socket the kernel has none of is waited for, with the request given
  back, and counted ("Waits for a socket"). The thread goes on polling
  its other connections meanwhile, a millisecond at most each time, and
  tries again: on loopback httpd's sockets are in the same table, and
  only reading their answers frees them.
- A connection is made on a socket that does not wait (`usocket2`, below):
  `uconnect` sends the SYN and says `NET_INPROGRESS`, and the thread polls
  the socket for `POLL_OUT` along with its other connections. `-B` makes
  connections with a `uconnect` that waits instead, the thread's other
  connections waiting meanwhile, as hload did at first.

**httpd** keeps a connection when the request asks for it and the answer
has a length:
- a request asks with `Connection: keep-alive`, or by being HTTP/1.1
  without `Connection: close`;
- it is answered `Connection: keep-alive`;
- bytes after the request's head are kept for the next request
  (pipelining).

A directory's list has no length, so it still closes. httpd holds 63
connections at once (16 before).

**CR.** Without `-conforming`, c4lc read `'\r'` as 10 (until 2026-12-17,
c4lc-design 14.20). That broke both directions:
- httpd's heads were `HTTP/1.0 200 OK\n\nServer: ...`: a client took the
  head to end at its first line.
- httpd's check for a request's `\r\n\r\n` never matched, so a browser's
  or curl's request was answered only at the client's end.

httpd and hload now write a head's lines with `\n` and copy each as CR LF
(`hcat`), and compare against `CR = 13`.

**Measured.** QEMU with KVM, 4 processors: the hypervisor with VM 0 and
guests a and b, httpd on VM 0 and on b, `/bin/hello` (449 bytes). All
figures are requests a second, with the 99th percentile in brackets.

| hload | before | after the two fixes below |
|---|---|---|
| loopback (VM 0) `-c 1` | 12.7 (1508 ms) | 215 (8 ms) |
| loopback `-c 1 -k` | 8.9 (203 ms) | 281 (6 ms) |
| loopback `-c 8 -t 1` | 7.7 (3037 ms) | 535 (18 ms) |
| loopback `-c 8 -t 1 -k` | 897 (11 ms) | 933 (10 ms) |
| VM 0 to b `-c 1` | 10.3 (3025 ms) | 220 (6 ms) |
| VM 0 to b `-c 1 -k` | 322 (4 ms) | 431 (3 ms) |
| VM 0 to b `-c 8 -t 1` | 9.3 (3050 ms) | 424 (23 ms) |
| VM 0 to b `-c 8 -t 4` | 9.4 (3033 ms) | 1194 (8 ms) |
| VM 0 to b `-c 8 -t 4 -k` | 772 (106 ms) | 1364 (8 ms) |
| VM 0 to b `-c 24 -t 4 -k` | 1942 (15 ms) | 1818 (15 ms) |
| VM 0 to b, `/bin/sh` `-c 4 -t 2 -k` | 116, 4.7 MB/s | 111, 4.5 MB/s |
| a to b `-c 8 -t 4` | 11.0 (5033 ms) | 1187 (9 ms) |
| a to b `-c 8 -t 4 -k` | 1789 (6 ms) | 1808 (6 ms) |

**The two fixes**

- **A poller slept through its socket.**
  - A task asleep in `poll` (or in EVWAIT on pipes) is looked at by
    `sched_tick` each millisecond.
  - But with nobody reading the console, CPU 0's idle task naps
    `IDLE_NAP_LONG`, 100 ms, and a socket or pipe that changed did not end
    the nap.
  - So every request on a kept connection waited out the rest of a nap:
    a median of 101 ms on loopback.
  - Now `sched_sleep_due` takes a poller whose pipes or sockets changed
    since it last looked as due in the next millisecond.
  - And `sched_netgen` and `sched_pipewake` on another CPU end CPU 0's
    nap (`sched_pollkick`), as a sleeper's sooner deadline already did.
- **TIME_WAIT filled the socket table.**
  - A connection's closer keeps its socket for 2 s in TIME_WAIT, and the
    kernel had 32 sockets (64 since, below).
  - At a connection a request, closed connections filled the table, and a
    SYN that found no slot was dropped. The peer resent it 200, 400 and
    800 ms later: Connect and Processing tails of 1.5 to 7 s, and 7 to 13
    requests a second.
  - Now, with no slot free, the closed connection longest in TIME_WAIT
    gives its slot up (`sock_twoldest`). Its 2 s are for a late segment
    of the old connection, which a switch's machines do not hold that long.

**A connect that does not wait (2026-12-04).** `uconnect` waited for the
handshake, so a thread making a connection did nothing else meanwhile:
VM 0 to b `-c 8` without `-k` was 424 requests a second from one thread
and 1194 from four. Now:
- `usocket2(kind, C4IX_O_NONBLOCK)` (SYS_SOCKET's `args[1]`, Linux's
  `SOCK_NONBLOCK`) makes a socket whose connect, reads and writes do not
  wait.
- Its `uconnect` sends the SYN and says `NET_INPROGRESS` (-5). `poll` says
  `POLL_OUT` once the connection is made, or `POLL_ERR` once it has failed,
  and `uconnect` again then gives 0 or the failure (`NET_REFUSED`,
  `NET_TIMEDOUT`, -1). Asked earlier, it says `NET_INPROGRESS` again.
- hload makes its connections that way; `-B` keeps the old way.

Measured as above (single runs; `-c 8 -t 4` three each):

| hload, no `-k` | `-B` (waits) | does not wait |
|---|---|---|
| loopback `-c 8 -t 1` | 498 (19 ms) | 571 (15 ms) |
| loopback `-c 8 -t 4` | 496 (18 ms) | 518 (17 ms) |
| VM 0 to b `-c 8 -t 1` | 435 (23 ms) | 926, 1003 (11 ms) |
| VM 0 to b `-c 8 -t 4` | 1173, 1102, 1198 (8-9 ms) | 955, 1072, 1013 (11-12 ms) |
| a to b `-c 8 -t 1` | 522 (16 ms) | 1266 (9 ms) |

- One thread now does what four did: b's httpd, one task, is the limit
  at about 1000 a second without `-k` (`-t 2` gives 1026).
- With four threads, two connections each, not waiting is a little
  slower (about 1013 against 1158): each connection costs a poll more.
- `-c 24 -t 1` (no `-k`) is the next limit: 325 and 735 a second, with
  a 99th percentile of 637 and 296 ms and connects of up to 3 s. A
  thread now sends 24 SYNs at once, and b's listener takes 8 at most
  (`BACKLOG`, `tcp_child`): the rest are dropped and sent again 200,
  400, 800 ms later (VM 0 counted 109 timeouts).

**A bigger backlog and socket table (2026-12-04).** The kernel has 64
sockets now (`NSOCK`, 32 before), a listener's backlog is at most 32
(`BACKLOG`, 8 before), and httpd asks for 32. A connection's 16 KB is
still made the first time its slot is used, so a machine that makes few
connections spends no more. Measured as above, single runs, no `-k`:

| hload | before | after |
|---|---|---|
| loopback `-c 8 -t 1` | 564 (max connect 3 ms) | 538 (2 ms) |
| loopback `-c 16 -t 1 -k` | 701 (1419 ms) | 904 (6 ms) |
| loopback `-c 24 -t 1` | never finished | 509 (8 ms) |
| VM 0 to b `-c 8 -t 1` | 926, 1003 | 905 |
| VM 0 to b `-c 24 -t 1` | 325, 735 (3070 ms) | 1170 (6 ms) |
| VM 0 to b `-c 24 -t 4` | | 1172 (11 ms) |
| VM 0 to b `-c 32 -t 1` | | 1161 (8 ms) |
| VM 0 to b `-c 24 -t 4 -k` | 1873 | 1880 |
| a to b `-c 24 -t 1` | | 1127 |

("before" for VM 0 to b `-c 8` and `-c 24` are the runs above; the old
ISO did not get past loopback `-c 24`.)

**A burst on loopback hung hload.** With more connections than the table
holds for client and server together (`-c 24` with 32 sockets), hload
stopped for good: its sockets held answers it never read, and httpd's
held requests hload never sent. A connection that found no socket was
tried again in a loop, a millisecond's nap each time, and the thread
polled none of its other connections meanwhile; on loopback only reading
those frees sockets (httpd closes first, and its TIME_WAIT is reclaimed;
between machines the peer's table is another one, which hid it). Now
such a connection waits (`S_WAIT`) while the thread polls the others a
millisecond at most, and tries again. Loopback `-c 40` and `-c 60` (81
and 121 sockets wanted) make all 2000 requests, about 400 a second; a
few connects take 5 s, a SYN that met a full table answered on its fifth
resend.

**Still to do**
- On loopback, hload's threads and httpd share VM 0's processors, so
  `-t 4` is slower than `-t 1` there (751 against 933 with `-k`).

## N4: the outside network (2026-12-04)

The machines reach the PC's network, and through it the internet, the way
QEMU's user-mode network gives a guest the host's: **a router below every
machine, in c4pc's C**, with one address outside and NAT for all of them.
Nothing in the PC's VM settings changes: VirtualBox's NAT or bridged
adapter, VMware's NAT or bridged, QEMU's `-nic user` -- all see one card
with one MAC asking DHCP for one address.

```
 machines     VM 0 10.4.0.1   a 10.4.0.2   b 10.4.0.3 ...   (gateway and DNS: 10.4.0.254)
              ---------------- the switch (net.c) -----------------
 router       10.4.0.254, 52:54:00:c4:00:fe: ARP, ping, DNS on 53 (nat.c)
              NAT: TCP, UDP, ICMP echo -> the outside address, ports 40000-59999
 the PC       e1000 (pc/e1000.c), tulip (pc/tulip.c) or netvsc (pc/netvsc.c): DHCP's address, e.g. 10.0.2.15 under QEMU
```

**The card** (`src/c4pc/pc/e1000.c`). Intel's e1000 family, which QEMU,
VirtualBox and VMware all offer: 8086:100E (82540EM, QEMU's and
VirtualBox's default), 100F (82545EM, VMware's), 1004, 100C, 1015, 1026 and
10D3 (82574L, QEMU's and VMware's `e1000e`). Polled, as the sound cards are,
with no interrupt: legacy descriptors, 512 receive buffers of 2048 bytes
and 256 to send (128 and 64 before 2026-12-09); CPU 0 looks after each
slice of the machines' run, in VM 0's naps and in par.c's, and any
machine's processor as it reads its card or sends (see "The card under
load"). The console says what it found:

```
c4pc: net: e1000 8086:100e, 52:54:00:12:34:56, link up
c4pc: net: DHCP: 10.0.2.15/24 via 10.0.2.2, DNS 10.0.2.3, MTU 1500, lease 86400 s
```

**The other card** (`src/c4pc/pc/tulip.c`, since 2026-12-24): a DEC 21140
(1011:0009) or 21143 (1011:0019), the "tulip". Hyper-V's "Legacy Network
Adapter" on a Generation 1 machine is a 21140A, the only card Hyper-V
offers that is not on VMBus (its "Network Adapter" is VMBus's netvsc,
below); QEMU's `-device tulip` is a 21143. c4pc tries
the e1000 first, then the tulip. Polled the same way, through BAR0's I/O
ports: 256 receive slots and 128 to send, each with an OWN bit (the card's
while set), so a ring may be handed over whole; a setup frame for the
address filter (the card's MAC and broadcast), CSR6.PR while a machine is
bridged; the MAC from the serial ROM (a 93C46 or 93C66, byte 20 in
Digital's format, else byte 0). Its watch, counts and card line are the
e1000's (`card tulip rx R tx T ...`; "The card under load"). Its rings are
tested against a card played on Linux (`src/c4pc/tests/test-tulip.c`):

```
c4pc: net: tulip 1011:0009, 00:15:5d:01:02:03 (21140)
```

**Hyper-V's synthetic card** (`src/c4pc/pc/netvsc.c`, on `hyperv.c` and
`vmbus.c`, plan-hvweb W9): what Hyper-V calls a "Network Adapter", the only
card a Generation 2 machine has and the fast one on Generation 1 (gigabit
and more, where the 21140 is 100 Mbit/s). It is not a PCI card but a
channel of VMBus, Hyper-V's own bus: c4pc finds Hyper-V by CPUID, sets up
its hypercall page and the synthetic interrupt controller (whose messages
it polls), makes contact with VMBus (version 5.3 down to 3.0), takes the
channel offered for netvsc's class (f8615163-df3e-46c5-913f-f2d2f965ed0e),
opens it over two rings of 64 KB, and speaks NVSP (6.1 down to 2) and RNDIS
inside it: a 2 MB receive buffer the host writes frames into, frames sent
from 2 KB slots by their pages, the MAC from RNDIS, the packet filter
(promiscuous when bridged), the link from RNDIS's status. c4pc tries it
third, after the e1000 and the tulip; NETINFO's card line is `card netvsc
...`. Tested against a Hyper-V played on Linux (`src/c4pc/tests/test-vmbus.c`,
`make test-vmbus`: the hypervisor's MSRs and hypercalls, VMBus's messages
and rings, NVSP and RNDIS, from the same published documents); on Hyper-V
itself by hand, on a Generation 1 machine with a "Network Adapter".

On Hyper-V (2026-12-25, a Generation 1 machine on Windows 11's Hyper-V, 1 GB,
the hypervisor entries): VMBus 5.3 and NVSP 6.1 agreed, the MAC Hyper-V gave.
NAT: the PC's address from the LAN's DHCP, a ping across the LAN, a 1 MB file
whole (its CRC), `vm forward` and hvweb's page from another PC. Bridged (the
adapter's MAC spoofing on): the control machine's own LAN address by DHCP, a
ping, hvweb's page at that address; the card's counts `97 frames in, 19 out; 0
missed`. Two things found there and not by the played host: Hyper-V answers
RNDIS only when NVSP's message is sent at its whole 40 bytes, and a frame given
to the router in a poll may be answered at once through send, so send takes
nothing the poll holds.

```
c4pc: net: Hyper-V's synthetic network adapter (netvsc), MAC 00:15:5d:c4:01:02, VMBus 5.2, NVSP 6.1
```

`--no-nic` leaves the card alone; `--nic-ip A.B.C.D/N,GW,DNS` sets the
address instead of asking DHCP (a bridged adapter on a LAN with no DHCP).

**The router** (`src/c4pc/nat.c`, portable C: a send hook and frames given
to it, so c4pc-host could have one over a TAP device later). On the switch
it is one more port. It answers ARP and ping for 10.4.0.254 and takes the
frames sent to its MAC:
- **NAT** for TCP, UDP and ICMP echo: 1024 flows, each an outside port of
  40000-59999 (an echo's id), the addresses and ports rewritten and the
  checksums mended (RFC 1624's sums), TTL less one. A TCP flow begins only
  with a SYN; it is dropped 2 hours after the last segment once
  established, 75 s while opening, 120 s after a FIN and 10 s after a RST;
  UDP after 60 s, ICMP after 30 s. A full table drops the flow longest
  unused.
- **The MSS** of a SYN, either way, is cut to the outside MTU less 40.
- **DNS**: UDP to 10.4.0.254:53 goes on to the lease's DNS server (the
  answer back from 10.4.0.254), so a machine's resolver needs no outside
  address.
- **Forwards**: `vm forward tcp 8080 b:80` (HV command FORWARD) gives the
  outside address's port 8080 to b's port 80 -- b's httpd from the LAN, or
  through QEMU's `hostfwd` from the host. 32 of them; not in 40000-59999.
- **Outside**: ARP (8 neighbours, a frame held for each while it asks),
  the DHCP client (DISCOVER, REQUEST, renewed at T1, its message on the
  console), nothing else answered but ping.
- Dropped, and counted: fragments, TTL 1, IP options... `vm forward` lists
  the counts:

  ```
  nic 10.0.2.15/24 gw 10.0.2.2 dns 10.0.2.3 mtu 1500 lease 86400
  nat flows 106 out 886 in 753 drops lease 0 frag 0 ttl 0 noflow 0 proto 0 arp 0 icmperr 0 evicted 0
  forward tcp 8080 10.4.0.3:80
  ```

  (`out`, `in`: frames each way; `noflow`: in with no flow, or a TCP
  segment other than a SYN with none; `proto`: IP options, another
  protocol, an ICMP message other than echo; `evicted`: flows the full
  table dropped.) The router's lock comes before the switch's, never the other
  way: the switch hands a frame to the router after letting its own go.

**The machines** learn the route from the card: command 4 (`C_ROUTE`) gives
the gateway, DNS server, prefix and MTU, 0 when there is no router (no
e1000, `--no-nic`, c4pc-host, libjs -- whose card answers -1 to any command
it does not know, which reads the same). C4IX's net.c sends what is not on
10.4.0.0/24 to the gateway's MAC (it was dropped, "no route"), and
`ifconfig` shows it:

```
net0: gateway and DNS 10.4.0.254 (the switch's router)
        gateway 10.4.0.254  dns 10.4.0.254
```

`ifconfig gw A [dns B]` sets them by hand (NETCTL op 5, root's; 0.0.0.0 none).
NETCTL op 0's words grow to 24: `NI_GW`, `NI_DNS`, `NI_MTU`.

**Names**: `uresolve` (c4ix_net.h) tries a dotted address, `localhost`, the
switch's names, then DNS: an A query over UDP to the DNS server, two tries
of 1.5 s, the answer's first A record. ping, nc and hload take outside
names with it, and `nslookup NAME [SERVER]` is new:

```
$ nslookup github.com
Server:  10.4.0.254
Name:    github.com
Address: 4.237.22.38
```

**TCP over longer paths** (`src/c4ix/net.c`). The retransmission timer was
a fixed 200 ms doubling to 2 s -- far above a switch's milliseconds, too
short for some outside paths. It now follows the round trip, as RFC 6298
has it: one segment at a time is timed, never one sent again (Karn's
rule); SRTT and RTTVAR smoothed by 1/8 and 1/4; RTO = SRTT + 4 RTTVAR, at
least 200 ms (and RTO0, 200 ms, until the first sample), doubling to
8 s. Each way's ring is 32 KB, up from 8 KB, the window a 16-bit field
still holds; a connection's two rings and its block are 65 KB of the
kernel's heap, made at a socket's first use and kept with its slot (64 of
them: 4 MB at most).

**The test**: `make test-c4pc-outside` (`src/c4pc/tests/test-c4pc-outside.sh`),
QEMU with KVM and `-nic user`: the lease; VM 0 and a guest b ping the
host, look up localhost through the router (and github.com, when the host
can), copy a file from a server on the host (VM 0's crc32 against the
host's; b's printed lines against the file) and run hload, 50 requests 4
at once; `vm forward tcp 8080 b:80` with b's httpd, and curl on the host at
QEMU's forward to the PC's 8080 gets b's page, then nothing once `vm
forward -d` takes it away. Then the e1000e and 82545EM cards, VM 0 alone:
the lease, ping and the file. test-c4pc-net and test-c4pc-hostnet pass
unchanged (QEMU gives those an e1000 too, so the router is there).

**Measured** (QEMU KVM on helios, VM 0 to a python server on the host
through slirp):

| | before N4d | after |
|---|---|---|
| a 1 MB file, 5 times | 500 ms each (2050 KB/s) | 403 ms (2540 KB/s) |
| 4 KB, 200 requests, 4 at once | 128.5 ms each | 131.1 ms |
| 60 connections at once (loopback, libjs, 64 MB): the kernel's memory | 3.1 MB | 6.2 MB |

Each connection to the host costs about 200 ms under QEMU's `-nic user`:
slirp answers the first SYN only when the second comes. Its connect to
the host finishes, but nothing wakes QEMU's main loop to see it (the PC's
card makes no interrupts, the vCPUs no exits), so the answer waits for
the SYN sent again at RTO0. That is the small requests' 130 ms, and 200 of
the 1 MB file's 400. VirtualBox's and VMware's NAT and a bridged card are
not slirp; a run under them is still to come.

**Still to do**
- virtio-net, IPv6, fragments (sent or reassembled), TCP's congestion
  window and holding segments out of order (a loss is go-back-N), ICMP
  errors carried back through NAT, `vm netdump`. (The bridge, a machine
  with its own MAC and lease on the LAN, and the router's address in
  Machines' Network tab: "Bridged", below.)
- Busybox's network applets, and Quake's LAN play, on N5's sockets.

## N5: BSD sockets in libc (2026-12-05)

A program written for BSD sockets compiles against C4IX's libc and runs:
`<sys/socket.h>`, `<netinet/in.h>`, `<netinet/tcp.h>`, `<arpa/inet.h>`,
`<netdb.h>`, `<poll.h>`, `<sys/select.h>`, `<sys/time.h>` and
`<sys/ioctl.h>`, with Linux's numbers for every constant and errno, so code
that looks for `EINPROGRESS` or sets `SO_REUSEADDR` means here what it
means there. `src/c4ix/libc/net.c` has the calls and `netdb.c` the names.
The kernel gained what they needed: FCNTL and SOCKINFO (the table above)
and UDP's connect. C4IX's own tools keep `c4ix_net.h`'s `u*` calls.

Addresses in a `struct sockaddr_in` are in network order, as BSD has
them, and libc turns them into the kernel's host-order ints and back.
`in_addr_t` is `unsigned int`, 32 bits of value at both word sizes, so
`sockaddr_in` is 16 bytes at 32 bits and 24 at 64; libc builds at both.

| libc | the kernel |
|---|---|
| `socket(AF_INET, SOCK_STREAM, 0)`; `SOCK_DGRAM`; `SOCK_DGRAM` or `SOCK_RAW` with `IPPROTO_ICMP` | SOCKET: TCP; UDP; ICMP echo. `SOCK_NONBLOCK` and `SOCK_CLOEXEC` honoured |
| `bind` | BIND: a port. The address may be `INADDR_ANY`, 127.x or the machine's own (else `EADDRNOTAVAIL`), and the socket takes what comes to its port whichever it named |
| `listen`, `accept`, `accept4` | LISTEN, ACCEPT |
| `connect` | CONNECT, its answers as `ECONNREFUSED`, `ETIMEDOUT` (5 s), `EINPROGRESS` on a socket that does not wait, then `EALREADY` and `EISCONN`. On UDP, a peer (`AF_UNSPEC` forgets it) |
| `send`, `recv` on TCP | write and read, as a pipe's; `MSG_DONTWAIT`, `MSG_WAITALL` |
| `sendto`, `recvfrom` on UDP and ICMP | SENDTO, RECVFROM (its deadline for `SO_RCVTIMEO` and `MSG_DONTWAIT`); a datagram longer than the buffer is cut, its length said with `MSG_TRUNC` |
| `sendmsg`, `recvmsg` | the same, the pieces gathered into one buffer and scattered back |
| `getsockname`, `getpeername`, `getsockopt(SO_ERROR)` | SOCKINFO |
| `shutdown` | SHUTSOCK (`SHUT_WR`, `SHUT_RDWR`; `SHUT_RD` does nothing) |
| `poll`, `select` | POLL; `select`'s sets are fds 0 to 63, all a task has |
| `fcntl`, `ioctl(FIONBIO)`; `ioctl(FIONREAD)` | FCNTL; AVAIL |
| `getaddrinfo`, `gethostbyname` | a dotted address, `/etc/hosts`, the switch's names (NETCTL 2), DNS |

**ICMP.** A `SOCK_DGRAM` socket with `IPPROTO_ICMP` is Linux's ping socket:
the echo's ident becomes the socket's (bound if it was not), and a reply
comes as the ICMP message alone. `SOCK_RAW` sends the message as it is and
takes every reply, each after an IPv4 header made from its source and TTL,
as Linux's raw sockets give them. Neither needs privileges here.

**Names.** getaddrinfo looks at a dotted address, then `/etc/hosts`
(`localhost` needs no file), then the machines on the hypervisor's switch,
then DNS: an A record, past CNAMEs, asked of `/etc/resolv.conf`'s
nameserver, or else the router's (N4). A DNS server that never answers is
`EAI_AGAIN`, after two tries of 1.5 s. Services are numeric, a short table
of the well-known ones, or `/etc/services`. getnameinfo names an address
from `/etc/hosts` only: no reverse DNS. gethostname says the kernel's
name: `/etc/hostname`'s, else the hypervisor's for the machine, else
`c4ix` (docs/c4ix-design.md, "The hostname"; sethostname sets it).

**Options.** `SO_RCVTIMEO` (recv, recvfrom, accept) and `SO_SNDTIMEO`
(send; connect, `EINPROGRESS` when it runs out, as on Linux) are honoured;
`SO_ERROR`, `SO_TYPE` and `SO_ACCEPTCONN` say what is so. `SO_REUSEADDR`,
`SO_KEEPALIVE`, `SO_BROADCAST`, `SO_LINGER`, the buffer sizes,
`TCP_NODELAY`, `IP_TTL` and `IP_TOS` are kept and read back, and change
nothing; any other is `ENOPROTOOPT`. They are kept in the task, by fd: an
exec loses them, and a dup, dup2 or `F_DUPFD` copies them (since M7 B5:
Busybox's ping moves its raw socket to fd 0).

**Not here:** IPv6 and `AF_UNIX` (`EAFNOSUPPORT`); `MSG_PEEK` and
`MSG_OOB` (`EOPNOTSUPP`); SIGPIPE (never sent: `EPIPE` is all);
reverse DNS; broadcast. A socket's address is its port, so two sockets
cannot share a port on two addresses.

**Tests.** `src/c4ix/libc/tests/nettest.c`, over loopback, line by line
against `nettest.txt`, in test-libjs and in test-c4ix-smp (on 1, 2 and 4
processors, the last in parallel). It covers:
- byte order and addresses as text;
- TCP to a child that echoes, and bind's and connect's errors;
- a connect that does not wait, with poll and `SO_ERROR`, made and refused;
- select, `SO_RCVTIMEO`, `FIONREAD`;
- a write to a connection its peer has reset: `ECONNRESET`, not `EAGAIN`;
- UDP, connected and not, cut datagrams;
- ICMP echo both ways;
- fcntl and `FD_CLOEXEC` across an exec;
- getaddrinfo, getnameinfo and the services.

`nettest get HOST PORT PATH` is HTTP's GET through getaddrinfo, connect,
send and recv alone. test-c4pc-outside fetches the host's file with it
from VM 0, by address and by a name in `/etc/hosts`, and from a guest.
nettest runs at 32 bits, as libc's other tests do.

c4pc's boot disk gets this tree's libc and nettest over the images' own,
as it gets libc4ix: the loader finds a library's functions by name, so a
game linked against the older libc runs on the newer.

## Busybox's network applets (2026-12-05)

Busybox 1.37.0's `wget`, `nc`, `telnet`, `httpd`, `ping` and `nslookup`,
compiled from source by c4lc (docs/busybox-port.md): `/bin/busybox`, with
the applets' names in `/usr/busybox/bin`. They are alternatives beside
C4IX's own tools, not in their place: `busybox wget URL`, or
`PATH=/usr/busybox/bin:$PATH` first. It is a NOMMU build: httpd runs each
connection by re-executing itself from a vfork child (`/proc/self/exe`).
`/bin/busybox-mmu`, with its names in `/usr/busybox/mmu/bin`, is the same
built to fork, which C4IX's MMU allows: its httpd forks for each
connection, about 85 times as fast (docs/busybox-port.md section 9). Both
now have section 1's fourteen applets too, hush and grep among them.

What they do here, tested:
- over loopback (`src/tests/bbport/bbnet.sh`, in test-libjs with the MMU
  and without, and test-c4ix-smp on 1, 2 and 4 processors and threads):
  `httpd -f` to `wget`, every byte of 216 KB and a 404; `nc` both ways
  against C4IX's nc; `telnet` to `nc -l`; `ping -c 3`; `nslookup
  localhost`;
- through the NAT (test-c4pc-outside): `busybox wget` of the host's file,
  and, when the host can see the internet, `busybox nslookup github.com`
  and a `busybox wget` that gets github.com's 301 (https is not built);
- between guests (test-c4pc-net): a's `busybox ping` reaches b.

Not built: wget's https and ftp, httpd's CGI, auth and proxy, IPv6, the
big nslookup.

## Bridged: machines on the PC's LAN (2026-12-06)

A machine can be a station of the PC's own LAN instead of sitting behind
the router: its own MAC, its own address from the LAN's DHCP server (or
given), reached by the rest of the LAN directly, with no `vm forward`.
Per machine: NAT and bridged ones run side by side, and the router stays
for the NAT ones.

```
 inside (NAT)   VM 0 10.4.0.1   c 10.4.0.3   router inside 10.4.0.254
                ------------- segment 0 (as before) --------------
 the LAN        b 192.168.1.23 (06:..:01)    router outside, the card's MAC
                ------------- segment 1: the PC's card -------------
```

**The switch** (`src/c4pc/net.c`). Each port is on a segment: 0 inside, 1
the LAN. A frame stays on its segment. On the LAN:
- a frame for a bridged port's MAC goes to that port;
- a frame for the card's MAC goes to the router's outside, the PC's own
  address (so a bridged machine reaches the router, and through `vm
  forward` the NAT machines, without the wire);
- a broadcast goes to all of them and out of the card;
- anything else from a machine goes out of the card, and anything else
  from the card is dropped, as is a frame of our own coming back.

A bridged port's MAC is locally administered, `06:` and the card's bytes
2-5 and the machine's id, so two PCs' machines on one LAN differ. The card
is promiscuous (RCTL.UPE) while any machine is bridged, and the router's
outside sends through the same switch (`net_lan_from_router`).

**Leases** (`src/c4pc/dhcp.c`). c4pc runs DHCP's client for every address
it has on the LAN, a lease a MAC: the router's own (as N4's), and each
bridged machine's, with its hostname as its host name (the machine's name
until the guest says another), so the LAN's DHCP server lists them by
name; a change of name (`vm rename`, `hostname`) renews the lease at once.
Renewed at T1, rebound at T2, begun again
on a NAK or at the end, given back (RELEASE) when the machine leaves the
LAN or is deleted. The card's frames to UDP port 68 go to it first: the
machines never see DHCP. A machine's lease reaches it through its card:
IP, the route (`C_ROUTE`: the LAN's gateway, DNS server, prefix and MTU),
and STATUS's 4, which C4IX's `net_tick` sees: it reads them again
(`net_conf`), starts ARP again, and resets the connections an old address
had. With no lease after a minute the console says so once.

**Choosing.**
- `vm net` lists each machine: `1 b: bridge 192.168.1.23/24 gw
  192.168.1.1 dns 192.168.1.1 lease 86400, MAC 06:00:12:34:56:01`, or
  `2 c: nat 10.4.0.3, MAC 52:54:00:c4:00:02`.
- `vm net NAME bridge` (DHCP), `vm net NAME bridge A.B.C.D/N[,GW[,DNS]]`
  (given), `vm net NAME nat`. A running machine has it at once; one `vm
  create` made keeps it in its vm.cfg (`net bridge`), and every `vm up`
  gives it the hypervisor before the machine starts.
- The control: `vm net control bridge`, or from the start, c4pc's
  `--control-bridge[=A.B.C.D/N,GW,DNS]`: GRUB's bridged hypervisor
  entries (any PC, an x86-64 PC and, since 2026-12-22, the 64-bit
  system's), on the CD (its hypervisor submenu) and, since 2026-12-07, on
  an installed disk's menu too, which install makes the first when the
  control it runs on is bridged, or the installers' Network says Bridged
  (docs/c4ix-install.md, "The boot menu").
- Machines' Network tab says where each one is ("192.168.1.23/24 on the
  LAN (leased)", "10.4.0.3, inside (NAT)") and, for the control, the
  router's outside address; `ifconfig` says "bridged onto the PC's LAN"
  or "inside: the switch's router, NAT".

**The VM's adapter.** VirtualBox gives a bridged adapter only its own
MAC's frames unless its Promiscuous Mode is "Allow All" (Settings,
Network, Advanced); a host-only network is the same. Over Wi-Fi a host
bridges one MAC only: the bridged machines get nothing (the NAT ones
still work). VMware on Windows passes other MACs on a bridged adapter; a
real PC's e1000-family card does in promiscuous mode.

**Tested** (`make test-c4pc-bridge`): two PCs in QEMU on one LAN (a
multicast socket, no DHCP on it), each with its control and a guest
bridged by address and a guest inside -- pings and hload across, a NAT
guest through its router to the other PC's bridged guest, `vm net b nat`
back inside at once; and one PC on QEMU's user network, booted with
`--control-bridge`: the router's lease, the control's and a guest's each
their own, each reaching the host, a NAT guest beside them, and the
guest's lease back when it goes inside and bridged again.

**VLANs, later.** The segments are numbers so that 802.1Q VLANs can be
more of them: `vm net NAME bridge vlan N` would tag that machine's frames
with VLAN N on the card and take frames tagged N for it (the PC's switch
port a trunk), with the e1000's own tag handling (CTRL.VME, the VFTA
filter) or tags made in software. A lab VLAN with nothing else on it
would want c4pc as its router and DHCP server too (a TP-Link TL-SG3216 has
neither). Proved first under QEMU; VirtualBox on Windows needs the host's
NIC driver to keep tags (Intel's MonitorModeEnabled, Realtek's "Priority
& VLAN"), a bare-metal PC on a trunk port does not.

## Networks: a manager for them (2026-12-06)

The user asked for VirtualBox's way: each machine on a network of its
choosing -- none, NAT, bridged -- and networks that can be made and
changed, with a window that shows them and their traffic. Asked and
settled with them:
- a NAT network may be host-only: its router keeps its gateway address
  (ARP and ping) and lets nothing past it -- no NAT, no DNS, no `vm
  forward` into it -- and the way out is a switch that may be thrown while
  its machines run;
- a machine has one card, on one network or on none;
- Networks is an app of its own beside Machines, and Machines' Hardware
  has a Network choice;
- its graphs are received and sent, each machine's bytes a second stacked
  in its own colour.

**A network** is a segment of the switch with a name. There are eight at
most:

| | | |
|---|---|---|
| 0 `nat` | NAT, built in | 10.4.0.0/24, the router 10.4.0.254, its way out on: what every machine has had. Its subnet and way out may be changed, not its name |
| 1 `lan` | bridged, built in | the PC's LAN ("Bridged", above) |
| 2-7 | NAT, `vm network add` | a subnet of its own (/16 to /28), the router at its last address, its way out on or off |

A machine of a NAT network is at its base + its id + 1 (VM 0 at .1, as on
nat), with MAC 52:54:00:c4:00:ID whatever the network; the router there
is 52:54:00:c4:SEG:fe. Subnets may not overlap, and the networks do not
reach each other: the router drops a datagram for another one ("other").
A machine on `lan` still reaches the PC's outside address, and through it
`vm forward`s, as before.

**None** is a card with no link: STATUS's 1 clear, no address. C4IX's
kernel keeps looking at a card that has no link at its start, so a
machine started unplugged comes up when `vm net` gives it a network.
`ifconfig` says `no link`.

```
vm network                                     the networks, their subnets, gateways, way out, machines
vm network add lab 10.3.0.0/24                 a NAT network with its way out
vm network add iso 10.5.0.0/24 hostonly        one without
vm network set iso outside                     (or a new subnet: its machines' addresses change at once)
vm network del lab                             once no machine is on it
vm net b lab                                   b onto lab: at once if it runs, and in its vm.cfg
vm net b none                                  unplugged
vm net b lan [A.B.C.D/N[,GW[,DNS]]]            bridged (vm net b bridge ... is the same)
```

```
NETWORK   KIND     SUBNET            GATEWAY          WAY OUT    MACHINES
nat       nat      10.4.0.0/24       10.4.0.254       outside    control c
lan       bridged  the PC's LAN      its own          the card   -
lab       nat      10.3.0.0/24       10.3.0.254       outside    a
iso       nat      10.5.0.0/24       10.5.0.254       host-only  b
```

**Kept.** c4pc keeps the networks until it restarts; the control's
`/vm/networks.cfg` keeps them for good, a line each (`lab nat 10.3.0.0/24
outside`), written by every `vm network` change. `vmd` (the boot's
autostart) and `vm up` give c4pc those it has not got before the machines
that are on them start. A vm.cfg's `net` line names its network (`net
lab`, `net none`, `net lan 192.168.1.40/24,192.168.1.1`); a network that is
gone leaves its machine unplugged at its next `vm up`, and says so.

**The router** (`nat.c`) is the gateway of every NAT network (`rn[SEG]`):
ARP and ping at its address; DNS relay, NAT out and NAT in (flows and
forwards) only where the way out is on. Its route for a machine
(`C_ROUTE`) gives the gateway, and the DNS server only with the way out,
so C4IX's kernel says `host-only: no way out` and `ifconfig` the same. A
network's flows go when its addresses or its way out do, its forwards when
its addresses do. It counts each network's frames out and in, those
dropped as host-only and those for another network.

**The hypervisor's commands** (docs/c4pc-hypervisor.md): NETMODE (24)
takes a network's index; NETDEF (26), NETDEL (27) and NETINFO (28), a line
for every network and port:

```
network 2 lab nat 10.3.0.0/24 gw 10.3.0.254 outside frames 812 bytes 90311 rout 0 rin 0 hostonly 0 other 2
network 1 lan bridge card yes frames 0 bytes 0
port 1 a net 2 ip 10.3.0.2 up rx 410 tx 402 rxbytes 45120 txbytes 45191 drops 0
port 2 b net none ip 0.0.0.0 up rx ...
```

The counts are 32 bits and wrap (the 32-bit c4pc.elf has no 64-bit
division); a difference a second survives a wrap. INFO's `netmode` adds the
network's name when it is not `nat` (`netmode nat 10.3.0.3 net lab`;
`netmode nat 10.4.0.3` as before), or says `none`.

**Networks** (`src/c4ix/user/desktop/netmgr.c`, Go > Networks on the
hypervisor's control): the networks on the left, and "(unplugged)" when a
machine is on none; on the right the one chosen -- its subnet and way out
(Apply), the router's counts, its machines each in its colour with its
address, bytes a second each way and Move to... (another network, at once
and in its vm.cfg), then the minute's received and sent graphs, each
machine's bytes a second stacked in its colour, and a legend. New network
and Delete above. What it changes it does through `vm network` and `vm
net`, run in the background; a refusal is shown as vm said it. Machines'
Hardware has Network (written to vm.cfg for the next start), and its Load
> Network says which network a card is on.

**Tested** (`make test-c4pc-net`): lab and the host-only iso made and an
overlapping one refused; a moved onto lab while it runs (10.3.0.2; lab's
gateway answers; b on nat does not), b too (a reaches it by name), then b
onto iso (host-only, its gateway answers); the list; lab not deleted while
used; a unplugged (no link, ping has no route) and back inside; lab
deleted; iso given its way out; `/vm/networks.cfg`.

**In the browser** (2026-12-07): libjs's hypervisor (`?system=hv`,
docs/c4pc-hypervisor.md "In the browser") has the same networks:
`libjs/hvnet.js` keeps net.c's tables and answers NETDEF, NETDEL,
NETINFO and NETMODE alike, a BroadcastChannel a network; `libjs/nat.js`
is nat.c's router with its `rn[]`. A running C4IX guest moved with `vm
net` hears it on the switch's control channel and moves at once; there
is no LAN but the relay (`lan` is bridged onto it). Tested by
`libjs/tests/test-nat.mjs` (the router on lab and a host-only iso, the
commands, a card moved, NETINFO's lines), `test-hv.mjs` (as
test-c4pc-net, under node) and `web-hv.mjs` (a guest onto lab on the
page).

## libjs's switch (2026-12-19)

Until now each of libjs's networks was a hub: one BroadcastChannel, every
frame copied to every machine on it, each card keeping its own MAC's. Now
they are a learning switch's, as c4pc's are a switch's:

- **A port a machine**, 16 at most (its hypervisor id), each listening on
  its network's flood channel and on a channel of its own (`CHANNEL-pID`);
  the router on each NAT network's flood channel and its own there
  (`CHANNEL-rSEG`).
- **The table** (`net.js` `SwitchTable`) is a SharedArrayBuffer that
  `hvnet.js` makes and gives every card in `cardFor`'s spec. As c4pc's
  switch runs on the sending machine's processor, this one runs on the
  sending card's thread: a frame goes from it to the machine it is for,
  with nothing between.
- **Learning.** A port learns the source MACs of what it sends (four at
  most), in its own slot of the table, and nothing else writes there but
  `hvnet.js`, which clears the slot of a machine that has stopped or been
  deleted. One writer a slot, so no lock: a slot's sequence word is odd
  while it is written, and a sender that sees that floods the frame
  instead. A MAC unseen for 300 s is forgotten. A C4IX card's MAC is known
  from its start; a Linux guest's, which it may choose, from its first
  frame out.
- **Delivery.** A broadcast or multicast frame goes to every port of its
  network; one for the router's MAC there (52:54:00:c4:SEG:fe) to the
  router; one for a MAC learnt on a port of the same network to that port
  alone; anything else to every port of the network (flood). One for the
  sender's own port is dropped. The networks stay apart: a MAC learnt on
  another network is never found.
- **The counts.** Each frame on a network is counted once, by its sender,
  so NETINFO's `frames` and `bytes` are every frame on it, as c4pc's are
  (on the hub they were those through the router).
- **The router** (`nat.js`) sends through the table too, and remembers the
  MAC each address of its networks sends from (16 a network), so a machine
  with a MAC of its own still gets its answers. c4pc's `nat.c` works the
  MAC out from the address.
- **Without a SharedArrayBuffer** (a page that is not cross-origin
  isolated) the networks are hubs, as before. The `?net=N` hub of a page's
  tabs is not the hypervisor's, and is a hub still.

On a stream of 1000 frames between two of five ports, the other three
handle none of them on the switch, and all 1000 each on a hub
(`libjs/tests/test-switch.mjs`, `make test-libjs-switch`).

## Copying files: FTP (2026-12-06)

Busybox's ftpd (docs/busybox-port.md 10) serves a machine's files. Once,
in a Terminal of the machine, set root's password:

    busybox passwd

then start the server:

    ftpserver                  /home on port 21, uploads allowed
    ftpserver -r /usr/games    another folder, read-only
    ftpserver status           the ones running
    ftpserver stop             stop them (-p PORT: that one)

`ftpserver [-p PORT] [-r] [-a] [DIR]` (`src/c4ix/user/ftpserver.c`,
2026-12-09) runs Busybox's tcpsvd in the background, which starts ftpd for
each connection, and says where to connect:

```
c4ix@control:/$ ftpserver
ftpserver: serving /home on port 21, uploads allowed, logins by password (Busybox ftpd, the MMU build; task 23)
  connect to ftp://192.168.1.114/ as a user with a password -- plain FTP (in WinSCP: FTP, no encryption);
  passive mode and active mode both work
  (this machine is bridged onto the PC's LAN: any computer there can connect)
  stop it with: ftpserver stop   (log: /tmp/ftpserver-21.log)
```

- **DIR** (default `/home`) is each login's `/` (chroot): nothing above it
  can be read or written.
- **-r**: read-only, no uploads, folders, renames or deletes (ftpd without
  `-w`).
- **-a**: anonymous logins too (any name and password), run as user `ftp`
  (plan-nonroot NR1; `nobody` where `/etc/passwd` has no `ftp`): they reach
  what anyone may. Only on a network you trust. Without it a login is a
  user's, with their password (Busybox's ftpd becomes them).
- **-p PORT**: another port than 21.
- **Which Busybox:** the MMU's (`/usr/busybox/mmu/bin`, ftpd forks) when
  the MMU is on, the NOMMU one (`/usr/busybox/bin`) when it is not.
- **It warns** when root has no password (no login works then), when
  anonymous logins are on, and when the machine is inside NAT (below).
- tcpsvd's task id and its line are kept in `/tmp/ftpserver-PORT.pid`,
  which `stop` and `status` read; tcpsvd and ftpd log to
  `/tmp/ftpserver-PORT.log` (each connection, each refused login).
  Logins already open when it stops go on until their client leaves.

By hand, `ftpserver` is this (the NOMMU build's `/usr/busybox/bin/...` on
a machine without the MMU):

    /usr/busybox/mmu/bin/tcpsvd -vE 0 21 /usr/busybox/mmu/bin/ftpd -w /home &

Any FTP client then logs in as a user, with their password: WinSCP, FileZilla,
Windows Explorer's `ftp://ADDRESS/`, `curl -T FILE
ftp://root:PASSWORD@ADDRESS/`, or another machine's `ftpput` and `ftpget`.
Passive mode (PASV, EPSV) and active mode (PORT) both work.

- **Bridged machines** (`vm net NAME bridge`) are the ones to serve from:
  the clients' passive data connections go to ports ftpd picks, which a
  NAT machine's `vm forward` does not open.
- The folder is the login's `/` (chroot): nothing above it can be read
  or written.
- `ftpd -a ftp` takes anonymous logins, as user `ftp`: only on a network
  you trust.
- A login hashes the password: SHA-256's about 3 s at VirtualBox's pace.
- Every file is dated 1 January 1970: C4IX keeps no time for a file
  (`stat`'s times are 0), though it has the date since TLS0
  (docs/c4ix-tls.md).

**WinSCP showed no files (2026-12-09).** On a bridged VirtualBox machine
WinSCP logged in, but in passive mode never got a listing, and in active
mode showed an empty folder, though `curl --list-only` named the files.
Two faults, both reproduced with Python's ftplib (test-c4pc-ftp):
- **Passive mode named 0.0.0.0.** ftpd answers PASV with its listener's
  address, from `getsockname`; C4IX's kernel never kept the address a
  socket was bound to, so a listener said 0.0.0.0 (`227 PASV ok
  (0,0,0,0,...)`), where no client connects. Now `SYS_BIND` takes it
  (args[2], `net_bind`'s `s_lip`), and `SYS_SOCKINFO` 0 says it until the
  socket has a peer, as BSD's `getsockname` does.
- **LIST had no owner or group.** ftpd's LIST is Busybox's `ls -lA`,
  which without `FEATURE_LS_USERNAME` prints neither column (only `-n`
  would give the numbers): `drwxr-xr-x 1 0 Jan 1 1970 duke3d`. That is
  not the Unix listing WinSCP parses, so it showed nothing; NLST, names
  alone, was right. The option is on now (docs/busybox-port.md 10): `root
  root` in both columns, from libc's `getpwuid`, root built in where a
  chroot hides /etc/passwd.

**duke3d.grp came out wrong (2026-12-09).** The user's 44 MB GRP,
uploaded by WinSCP and then copied with `cp`, failed Duke3D's check.
FTP was not at fault: TYPE is a no-op in Busybox's ftpd (always binary,
no line endings touched), and 44,348,015 random bytes came through intact
in PASV, PORT and WinSCP's way (`NAME.filepart`, then a rename), as
`crc32`, `cp` and Busybox's `cp` on ext2 (double indirect blocks, read
again after a remount, and by the host's debugfs) all said. **RAM files**
were: a RAM file's buffer doubled as it grew, a new block twice its size
while the old was still held, and past 32 MB that was 64 MB in one
piece. With 170 MB of 260 free, a second 44 MB file, or a `cp` of one
into RAM, stopped at 32 MB: `cp` said "no room after 32768 KB", ftpd
answered 451, and each left a 32 MB file behind. `vn_grow` (vfs.c) now
doubles only up to 1 MB, then grows to a quarter more than asked, or
exactly what was asked when that is not there. From 2026-12-14 the third
44 MB file stopped at 41 MB all the same, with 88 MB free: each new buffer
was just above the last, and the holes they left were 37.5 MB at most. A
big file's old and new buffers are now at the free memory's two ends, and
the file ends at its bottom (`vn_far`, `vn_trim`).

`make test-c4pc-ftp` (`src/c4pc/tests/test-c4pc-ftp.sh`) checks it: c4pc in
QEMU, VM 0 bridged onto QEMU's user network (`--control-bridge`), and
`src/c4pc/tests/ftpcheck.py` on the host, ftplib forwarding each data port the
server names through QEMU's monitor: logins, PASV (its address the
machine's), EPSV, PORT, LIST in `ls -l`'s form with the new folder and
file and their sizes, NLST, MKD, STOR, RETR, SIZE, CWD, DELE, RNFR/RNTO,
for ftpd started by hand (NOMMU and MMU) and by `ftpserver` (and `-r -a`:
anonymous, uploads refused), and `ftpserver`'s own messages, `status`
and `stop`; then the 44 MB file three ways into RAM and onto ext2, with
`crc32` and `cp` in the machine.

## libjs on a relay: jor1k's network (2026-12-07)

The page's C4IX reaches the internet the way jor1k's Linux did: through a
**relay**, a WebSocket whose messages are Ethernet frames
([websockproxy](https://github.com/benjamincburns/websockproxy), the one
jor1k and jorconsole used). The relay is a switch with a TAP device behind
it:
- **Addresses:** dnsmasq leases 10.5.0.0/16, with gateway and DNS 10.5.0.1, for 15 minutes.
- **NAT:** iptables NATs what goes out.
- **Firewall:** it drops guests' traffic to private ranges (no LAN), and nothing unsolicited comes in.
- **Rate:** each client gets about 40 KB/s each way.
- **MACs:** it learns each client's MAC and refuses one that another client already has.

```
 C4IX (net.c) -- NET window -- net.js NetCard ==WebSocket== relay -- TAP -- NAT -- internet
                                 Dhcp: the lease      (a frame a message)   10.5.0.1
```

**The card** (`libjs/net.js`). It is the same card, with the rest of
c4pc's window added: STATUS's 4 (the address or route changed), command 4
(the route: gateway, DNS, prefix bits, MTU) and command 5 (the change
seen). C4IX's `net_conf` already reads these for c4pc's bridged machines,
so the kernel is unchanged.

A relay's card (`relayCard`):
- **MAC:** a random MAC of its own, `02:c4:` and 4 random bytes, for each tab and each boot.
- **Address:** none until the lease comes. C4IX logs `net0: c4net, MAC 02:c4:..., waiting for an address`, and loopback works meanwhile.

**The lease** (`Dhcp`, in net.js). libjs runs DHCP's client for the card,
as c4pc runs it for a bridged machine. C4IX has no DHCP client and needs
none.
- **Asking:** DISCOVER, OFFER, REQUEST, ACK, renewing at T1 and rebinding at T2. A NAK or the lease's end starts again.
- **Matching:** the relay floods every client's DHCP, so only replies with the card's xid and MAC are taken.
- **The kernel never sees DHCP:** UDP to port 68 never reaches it.
- **Handing it down:** the ACK sets the card's address and route (option 1 as the prefix, 3 the gateway, the first of 6 the DNS server, 26 the MTU) and STATUS's 4. C4IX reads them again, says `net0: ... 10.5.x.y/16` and `net0: gateway 10.5.0.1, DNS 10.5.0.1`, and `ping`, `nslookup` and Busybox's `wget http://example.com/` work.

**The socket** (`RelayPort`). It is jor1k's `ethernet.js`, reworked:
- **Frames:** binary messages, one frame each, with no FCS.
- **Keep-alive:** a text `ping:X` from an old relay is answered `pong:X`.
- **Reconnects:** when it closes it opens again after 1 s, then 2, 4, up to 30 s. An address held is asked for again (INIT-REBOOT), so a dropped socket keeps its address.
- **Where it runs:** in the page's worker beside the card. Node 22+ has the same WebSocket, so `cli.js` uses it too.

**Settings.**

| where | what |
|---|---|
| the page, no `?net` | C4IX's systems: a card on the relay (other systems: none) |
| `?net=relay` | a card on the relay, any system |
| `?net=0` | no card: loopback alone, as before |
| `?net=N` | the tabs' hub, machine N (10.4.0.N+1), as before |
| `?relay=URL` | the relay: ws://, wss://, or `/relay`, the page's own server's; Settings' Machine tab has both |
| `site.js` `relay` | a site's own default relay, in place of `wss://relay.jaithe.dev/` (`pages.sh` writes `$C4_PAGES_RELAY` when it is set) |
| `cli.js --net relay:URL` | the same card under Node; what the relay and the lease do goes to stderr |

The default relay is c4's own, `wss://relay.jaithe.dev/`: the websockproxy
below, behind nginx on helios and Cloudflare (orange cloud), which pass
WebSockets. nginx lets through only c4's pages by their Origin
(`andrakis.github.io`, `PORT.code.home.stargazer.onl`, localhost) and
clients that send none (`cli.js`); its site is in the user's nginx
repository (`helios/sites/relay.jaithe.dev.conf`). An https page may open
only `wss://`: `relay.widgetry.org`, jor1k's public relay, answered
`ws://` but its certificate expired on 2026-12-06.

`?relay=/relay` uses the page's own server instead: `serve.mjs` passes a
WebSocket asked for there, byte for byte, to a websockproxy at `--relay
HOST:PORT` (else `$C4_RELAY`, else 127.0.0.1:8086), on the page's own
origin, wherever it is served.

**Running a relay.** websockproxy in docker on helios, localhost only, back
after a reboot (docker.service is enabled):

```
docker run -d --restart unless-stopped --privileged -p 127.0.0.1:8086:80 \
  --name c4relay benjamincburns/jor1k-relay:latest
```

`--privileged` lets it make its TAP device. Its iptables and dnsmasq stay
in the container's own network namespace. `docker logs c4relay` shows the
clients and their MACs.

**Tests.**
- **`libjs/tests/test-wsnet.mjs`**, in test-libjs's units, needs no internet. It has a relay of its own (WebSocket framing, a learning switch, a DHCP server and a gateway that answers ARP and ping) and checks:
  - two cards lease two addresses, and the STATUS/ROUTE/ACK registers;
  - a unicast reaches its card alone, and another client's DHCP is taken by neither;
  - a dropped socket comes back with the same address;
  - with `--c4ix`, C4IX under `cli.js --net relay:` takes the lease and pings 10.5.0.1.
- **`libjs/tests/web-wsnet.mjs`** checks the page in a browser over CDP:
  - the desktop leases an address, and pings the relay and 8.8.8.8;
  - `nslookup example.com` answers, and Busybox's `wget` fetches `http://example.com/`;
  - `?net=0` has no card and loopback still answers.

## The card under load (2026-12-09)

**What happened.** The user's VirtualBox PC had a bridged machine serving
FTP (82540EM, bridged, promiscuous "Allow All"). A 44 MB upload to it,
with the host's own traffic reaching the card too, left the card dead
after 27 minutes:
- VirtualBox's counters showed every frame for the guest lost for want of
  a receive buffer (`/Drivers/IntNet-0/Packets/Lost` rising, `Received`
  still) and 37,712 receive overflows before that;
- almost nothing was sent;
- VM 0 itself went on, and reached the machine over its own switch.

**What QEMU showed** (`make test-c4pc-nicload`, with the rings watched
every 2 s). Under a flood of ~30,000 frames a second, CPU 0 came to the
card only once in 2 s:
- VM 0 (bridged, so every broadcast was its too) never napped, and a
  slice that nobody paces runs 20M instructions;
- each visit took the ring's 127 frames, out of 60,000;
- 6 pings of 240 were answered.

The ring itself never went out of step there. The send ring had a bug of
its own, which QEMU cannot show: it sends each frame as TDT is written.

What `pc/e1000.c` does now:
- **The send ring is never handed over whole.** A ring of 64 could be
  filled to TDT == TDH, which an 8254x reads as an empty ring: those
  frames never went, no slot came free again, and every later send was
  dropped. VirtualBox sends from a thread of its own, late when its buffer
  to the host is full. At most 255 of 256 slots wait now (`tx_busy`), each
  freed as the card sets its DD.
- **Any processor takes frames.** Besides CPU 0's loops, a machine's
  processor polls when it reads its own card's STATUS (each ms, C4IX's
  net_tick: VM 0's too, inside its long slices) and when it sends.
  `e1000_poll` takes its lock with a try: one processor takes frames at a
  time, and the others go on.
- **Rings of 512 to receive** (1 MB) **and 256 to send.** RDT is written
  every 32 slots taken and at the end of a poll, not for each frame: each
  write is an exit to the emulator.
- **A watch** (`e1000_watch`, every 100 ms from the polls, one processor
  each time). It adds up MPC and ICR.RXO, and looks for a stopped ring:
  - receiving: RDH has moved past a slot whose DD the driver does not see,
    with no frame taken since the last look;
  - sending: frames the card has not taken for a second, its link up.

  Twice running for receiving (ten times for sending), the card is reset
  and its rings are made anew. The console says why:

```
c4pc: net: e1000: the receive ring stopped (the card wrote slots the driver did not see): the card reset (1 since the boot)
```

- **Counts.** C_NETINFO has a line for the card: `card e1000 rx R tx T
  rxbytes .. txbytes .. txfull F missed M overruns O ringfull G rxbad X
  rxstuck S txstuck U resets Z`. `vm net` and `vm network` end with it:

```
the PC's card (e1000): 812345 frames in, 40211 out; 0 missed, every buffer full 913 times, 0 sends dropped; 0 resets (receiving stopped 0, sending 0)
```

  The serial line also gets them every 30 s, beside the device lock's
  account, whenever the card took or sent anything (`c4pc: hv: the PC's
  card, the last 30 s: ...`).

**Tested** (`make test-c4pc-nicload`):
- `test-e1000.c` builds `pc/e1000.c` on Linux, with its registers an array,
  and plays the card. It checks:
  - a card that sends late or not at all: every frame taken goes, once and
    in order, and TDT never comes round to TDH;
  - floods faster than the polls: each frame taken is whole and in order;
  - a receive ring out of step: found and reset within 300 ms;
  - a card that stops sending: reset after a second, but not while the
    link is down.
- Then two PCs in QEMU on one LAN, as test-c4pc-bridge has them, with
  `nicflood.py` a third station:
  - it floods for 90 s at 6000 frames a second (QEMU's socket LAN
    carries ~8000 to a PC), mostly for no one (`NICFLOOD_MIX`), and
    pings throughout;
  - meanwhile A's bridged b fetches B's 43 MB c4dos.tar three times by
    HTTP (busybox wget, `-T 60`);
  - checks: every copy is the CD's (crc32), every ping is answered after
    the flood, A and b ping B, and `vm network` has the counts.

## Long round trips (2026-12-21)

**What happened.** On the user's PC (VMware, bridged, e1000) a `pkg
upgrade` fetching from `http://pkgs.jaithe.dev/` (lodestar, in Germany,
376 ms away) ran at 68-100 KB/s. Nothing was lost: the card counted 0
missed, 0 full, 0 dropped. TCP itself held it back: a window of 32 KB each
way, no scaling, and 32 KB a round trip at 376 ms is 87 KB/s. Under it was
a worse fault, which `make test-c4pc-longrtt` found:
- **The timer never learnt the round trip.** RTO0 is 200 ms, so on a
  path longer than that the SYN is always sent twice. Karn's rule then
  throws its sample away. Each ACK of new data set the timeout back to
  the 200 ms never measured, and each timeout threw the next sample away
  too. So every round trip the timer ran out and the sender went back to
  the first byte unacknowledged: 59 KB/s, not 87, on a clean path.
  Since then the backed-off timeout stays until a sample comes (RFC 6298
  5.7), and the timeout is the round trip plus at least RTO_MIN (200 ms),
  as Linux has it: with only the clock's granularity added, a big window's
  own queue ran the timer out over and over.

**What TCP does now** (`src/c4ix/net.c`):
- **Window scaling** (RFC 7323): a SYN offers a shift of 6 (`RWS`), and
  both directions scale once both offered it. A peer without it gets
  64 KB windows at most, as before.
- **Rings that grow.** Each connection starts with its two rings of 32 KB
  in its tcb, as before. One doubles, up to 2 MB (`TB_MAX`), when a round
  trip carries half of it or more:
  - the receive ring when that much came in one round trip and less than
    half waits to be read, so a slow reader does not grow it. The reader
    grows it, in `tcp_read`, and the new window goes out at once. Until
    the connection has a round-trip sample, it measures over 1 s;
  - the send ring when the peer's window and the congestion window take
    half of it and a write finds no room. The writer grows it, in
    `net_write`.

  So a ring is about twice what a round trip carries, as Linux sizes its
  own. Grown rings are malloc'd in a syscall, never in the trap. They are
  given back when the slot is (`sock_free`). All of them together stay
  within `tcp_budget()`: a sixteenth of the heap where the host says how
  big it is (4 MB on a 64 MB Pi, 16 MB on a 256 MB guest), else 4 MB. A
  ring never grows if that would put more than three quarters of the heap
  in use. Connections round inside (loopback) keep 32 KB: loopback's
  queue holds 24 datagrams. An httpd's many short connections never carry
  enough in a round trip to grow.
- **Out of order is held.** A segment past a hole goes into the receive
  ring at its place, up to 16 runs (`NOOO`), and joins the rest when the
  hole fills. Every ACK says which runs are held (SACK, RFC 2018, when
  both offer it): the one the last segment went into first, 4 at most. A
  FIN that comes early waits for the bytes before it.
- **The sender** (RFC 5681, 6582, 6928):
  - a congestion window starting at 10 segments: slow start (two
    segments more at most an ACK), then congestion avoidance past
    ssthresh;
  - fast retransmit on 3 duplicate ACKs, then NewReno's recovery. The
    holes the peer's SACK blocks leave go first, one a duplicate ACK and
    one at each partial ACK. Without SACK, only the segment at una;
  - a timeout: the window back to one segment, ssthresh half of what was
    out, the SACK blocks forgotten, go-back-N from una. The receiver's
    held runs make that cheap: its ACK jumps over them.

  A window update is not a duplicate ACK; an ACK with SACK blocks is.
  Loopback has no congestion window.
- **The window never shrinks.** Rounded to the shift, it is never less
  than what is left of the last one offered (RFC 7323).
- **Counts.** `netstat` adds `N sent again early (fast retransmit), N held
  out of order`: NETCTL 0 asked for 26 words (`NI_WORDS2`). An older
  kernel gives 24, and netstat prints the line as before.

**Tested** (`make test-c4pc-longrtt`, about 10 minutes):
- Two PCs in QEMU with KVM, A and B, their e1000s joined by
  `src/c4pc/tests/rttrelay.py`. Without root there is no netem, so the relay
  is a UDP wire between QEMU's socket netdevs. It holds each frame
  188 ms each way (`LONGRTT_MS`, 376 ms round trip). Each way it has a
  link of 2 MB/s (`LONGRTT_KBPS`, 16 Mbit/s) and a router's queue of
  384 KB. Without that queue, bursts at the relay's speed overran
  QEMU's socket, which drops frames where nobody counts them. It can
  drop a share of the frames, and it writes a pcap of every frame's
  headers to `.c4pc/longrtt/relay.pcap`.
- B serves 8 MB of random bytes (httpd). A pings B, and A's guest b
  (64 MB, as a Pi has) loads the file on 8 connections at once. Then A
  loads it by hload and copies it by wget, crc32 the same as B's, first
  with no loss and then with 1% lost each way.
- Both ends are C4IX: B's side sends (scaling, the congestion window,
  fast retransmit, SACK taken), A's receives (runs held, SACK given).

| at 376 ms | before | after |
|---|---|---|
| no loss | 59 KB/s | 947 KB/s (1.6 MB/s once slow start is over; the link is 2 MB/s) |
| 1% lost each way | 39 KB/s | 84 KB/s (Reno's share at 1%: MSS/RTT x 1.22/sqrt(p), ~47 KB/s) |
| b, 64 MB, 8 at once | (not run) | 1093 KB/s together, none failed; largest free block after: 58 MB |

What it leaves out: timestamps (one segment a round trip is timed, which
is enough at these windows), CUBIC or any other congestion control, and
pacing. A long-lived connection that once carried a bulk transfer keeps
its grown rings until it closes.

## Trying it (the ISO)

*(the ISO's path, md5 and time are in the report; the steps:)*

1. Boot `c4pc.iso` in VMware or VirtualBox: 2 or more processors, 2 GB of
   memory, no hard disk needed. In GRUB open **"C4PC hypervisor: run
   virtual machines (NAT or bridged)"** (the second line) and choose
   **"Hypervisor, NAT: the machines behind its router (any PC)"**; on an
   x86-64 PC "Hypervisor on an x86-64 PC, NAT" is faster. The bridged
   ones put the control on your LAN (step 11): they want a wired adapter
   that passes other MACs (VirtualBox: Promiscuous Mode "Allow All";
   VMware: bridged on a wired adapter, e1000), not Wi-Fi.
2. On the control C4IX's desktop (dark, with Machines open), open a
   Terminal and make two guests -- C4IX at its text console starts in a
   couple of seconds:

   ```
   vm create a 0 0 c4ix-text
   vm create b 0 0 c4ix-text
   vm up a
   vm up b
   ifconfig            # net0: 10.4.0.1, the control's
   ping a              # 4 replies from 10.4.0.2; ping vm2, ping 10.4.0.3 for b
   ```

   (/vm is in RAM without a disk: the machines are gone at the next boot.
   With an IDE disk, `mkfs hd0`, `mkdir /vm`, `mount hd0 /vm` first, as
   docs/c4pc-hypervisor.md has it.)
3. Talk between the two: in Machines double-click **a** (or `vm attach a`)
   and type `nc -u -l 7000`; Ctrl+Alt+Home comes back. Attach **b**, type
   `ping a`, then `nc -u a 7000` and a line or two: they show on a's
   screen (attach a to see them), and what is typed at a then goes back to
   b. From the control's Terminal, `echo hello | nc -u a 7000` sends one
   line.
4. `vm send a ping -c 3 b` runs a command in a guest without attaching:
   its output is in `vm log` (and Machines' Log tab).
5. TCP (N3): attach **a** and type `nc -l -e sh 2323` -- a's shell, for
   whoever connects. In the control's Terminal, `nc a 2323` and type
   `ifconfig`, `ls /bin`: a's answers (10.4.0.2). Exit a's shell with
   `exit`. A chat over TCP is `nc -l 7001` on one machine and `nc a 7001`
   on the other; a copy, `nc -l 7002 > /got` on the control and, in a
   guest's own shell, `cat /bin/sh | nc control 7002`. `netstat` shows the
   connections.
6. A web server: `vm send b httpd -d /`, then in the control's Terminal
   `echo GET /bin/ HTTP/1.0 | nc b 80` -- b's /bin as a page. Machines'
   Load, Network: each machine's traffic.
7. Load on it: `hload -n 1000 -c 8 -t 4 -k http://b/bin/hello` in the
   control's Terminal -- 1000 requests, 8 at once from 4 threads, each
   connection kept -- and ab's report. Without `-k` each request is a
   connection of its own; `vm send a hload ...` loads b from a (its report
   in `vm log`), and `httpd -d -q /` on the control with
   `hload ... http://localhost/...` is loopback. Machines' Load shows the
   processors as it runs.
8. The outside (N4): give the VM a network adapter (NAT is simplest;
   bridged works where the LAN has DHCP). The console shows
   `c4pc: net: DHCP: ...` once it has an address. In the control's
   Terminal: `ifconfig` (gateway 10.4.0.254), `nslookup github.com`,
   `ping -c 3 1.1.1.1`, and `echo GET / HTTP/1.0 | nc example.com 80`.
   `vm send a nslookup example.com` does the same from a guest.
9. Busybox (M7): `busybox wget -O /got http://example.com/`,
   `busybox nslookup github.com`, `busybox ping -c 3 10.4.0.2`; or
   `PATH=/usr/busybox/bin:$PATH` and the names alone. `busybox httpd -p
   8080 -h /` serves the control's files (it runs in the background).
10. Serving outside: `vm send b httpd -d /`, then `vm forward tcp 8080 b:80`.
   With a bridged adapter, a browser on the LAN at the PC's address (the
   `c4pc: net: DHCP:` line), port 8080, gets b's page; with NAT, the VM's
   own port forwarding to its 8080 first. `vm forward` lists it.
11. Bridged (above): a bridged adapter with Promiscuous Mode "Allow All",
   then `vm net b bridge` and `vm up b` (or `vm net` on a running one):
   the console's `c4pc: net: DHCP for vm1 b: ...` line is b's own address
   on the LAN, and a browser on another PC of the LAN reaches b's httpd
   there directly. GRUB's bridged hypervisor entries ("Hypervisor,
   bridged", on an x86-64 PC, and the 64-bit one) put the control there
   from the start; `vm net` lists them all.
12. Networks ("Networks", above): Go > Networks. New network makes `lab`
   (10.3.0.0/24, its way out on); a's Move to... on nat's page puts a on
   it (a pings 10.3.0.254, and b at 10.4.0.3 no longer). Another, `iso`,
   host-only: b on it reaches its gateway and nothing further, and its
   page counts what it dropped. `ping -c 100 -i 10 a` in the control's
   Terminal draws the graphs, each machine in its colour. In a Terminal,
   `vm network` lists them; they are in `/vm/networks.cfg` for the next
   boot when /vm is a disk.
