// dosnet.h -- C4DOS's network driver, NET.SYS, as a program sees it
// (plan-c4dos-net.md; docs/c4dos-design.md, "Drivers that load").
//
// NET.SYS is loaded by CONFIG.SYS's DEVICE=NET.SYS, stays resident and
// offers this table to every program by name: DOS's drv_get("NET"), API
// v9's slot 37. Its calls never wait; a program that wants to wait loops,
// calling poll (or dos_idle()) between looks. dosnet.c, linked into a
// program, has the waits, a name's address (DNS included) and the
// address's spelling.
//
// Words of the table. Calls are code addresses, called directly (the
// machines this runs on have indirect calls); a slot is 0 where this
// version of NET.SYS has nothing there yet.
enum {
    NETT_MAGIC = 0,     // NETT_MAGIC_V
    NETT_VERSION = 1,   // 1: N0, the card and its address; 2: N1, ARP, IPv4, ICMP, UDP; 3: N3, TCP
    NETT_POLL = 2,      // poll() -> ms until it wants another turn (-1: none due): the card and the timers looked at
    NETT_IFINFO = 3,    // ifinfo(int *out, int n) -> words written: NETI_* below
    NETT_IFSET = 4,     // ifset(op, a, b) -> 0, or -1: NETS_* below
    // N1
    NETT_SOCKET = 5,    // socket(kind) -> a socket, or -1: NETK_UDP, NETK_ICMP
    NETT_BIND = 6,      // bind(s, port) -> the port, or -1: a UDP port, an ICMP ident (0: one is chosen)
    NETT_SENDTO = 7,    // sendto(s, int *msg) -> bytes, or -1 (no route): msg = {buf, len, ip, port}
    NETT_RECVFROM = 8,  // recvfrom(s, int *msg) -> bytes, NET_AGAIN (none yet), or -1: msg = {buf, len, ip out, port out}
    NETT_CLOSE = 9,     // close(s) -> 0, or -1
    NETT_RESOLVE = 10,  // resolve(char *name) -> the address, or 0: dotted, localhost, a machine on the switch (vmN, its name); not DNS (dosnet.c's net_resolve has that)
    NETT_SOCKETS = 11,  // sockets(int *out, int n) -> sockets written, NETO_WORDS each: NETO_* below
    // N3: TCP (socket(NETK_TCP), bind, close as above)
    NETT_CONNECT = 12,  // connect(s, ip, port) -> NET_AGAIN (asked again until it is not), 0 connected, NET_REFUSED, NET_TIMEDOUT, -1
    NETT_LISTEN = 13,   // listen(s, backlog) -> 0, or -1: after bind
    NETT_ACCEPT = 14,   // accept(s, int *peer) -> a connection, or NET_AGAIN: peer = {ip, port} (or 0)
    NETT_SEND = 15,     // send(s, buf, len) -> bytes taken into the send ring (0: no room yet), -1 can send no more
    NETT_RECV = 16,     // recv(s, buf, len) -> bytes, NET_AGAIN none yet, 0 the end (state's err says if reset)
    NETT_SHUTDOWN = 17, // shutdown(s) -> 0, or -1: the FIN after what is queued
    NETT_STATE = 18,    // state(s, int *out) -> 0, or -1: NETST_WORDS words, NETST_* below
    NETT_WORDS = 24     // the table's size
};
#define NETT_MAGIC_V 0x43344e54   /* "C4NT" */

enum { NETK_UDP = 1, NETK_ICMP = 2, NETK_TCP = 3 };
enum { NET_AGAIN = -11, NET_TIMEDOUT = -2, NET_REFUSED = -4 };
// an ICMP socket's recvfrom gives the reply's TTL where a UDP one gives the port

// ifinfo's words
enum {
    NETI_FLAGS = 0,     // NETF_* below
    NETI_MAC0 = 1,      // the MAC's bytes 0-3, the first in the low byte
    NETI_MAC1 = 2,      // ... and 4-5
    NETI_IP = 3,        // the address in use, 0 none (a.b.c.d is a << 24 | ...)
    NETI_BITS = 4,      // its prefix, e.g. 24
    NETI_GW = 5,        // the gateway, 0 none
    NETI_DNS = 6,       // the DNS server, 0 none
    NETI_MTU = 7,
    NETI_RXF = 8, NETI_RXB = 9, NETI_TXF = 10, NETI_TXB = 11, NETI_DROP = 12,
    NETI_SOURCE = 13,   // NETSRC_* below: where the address came from
    NETI_UNLOADS = 14,  // programs DOS has unloaded since NET.SYS came (its unload hook)
    NETI_POLLS = 15,    // turns it has had (poll and the idle hook)
    NETI_ECHO = 16,     // pings answered
    NETI_BAD = 17,      // frames refused (bad sums, lengths)
    NETI_NOPORT = 18,   // UDP to no socket's port
    NETI_LOOP = 19,     // datagrams round inside (loopback)
    NETI_SOCKS = 20,    // sockets open
    NETI_TSEG = 21,     // TCP segments sent
    NETI_TREX = 22,     // ... sent again (a timeout, or fast retransmit)
    NETI_TRST = 23,     // ... RSTs
    NETI_WORDS = 24
};
enum { NETF_CARD = 1, NETF_LINK = 2 };
enum { NETSRC_NONE = 0, NETSRC_CARD = 1, NETSRC_FIXED = 2 };

// ifset's ops
enum {
    NETS_ADDR = 1,      // a the address, b its prefix bits: a fixed address (b 0: 24)
    NETS_GW = 2,        // a the gateway (0 none), with a fixed address
    NETS_DNS = 3,       // a the DNS server (0 none)
    NETS_CARD = 4,      // the card's address and route again (DHCP: the lease, the switch's)
    NETS_RELEASE = 5    // no address until NETS_CARD (IPCONFIG /RELEASE)
};

// sockets()'s words for each: QUEUED is datagrams waiting, or a
// connection's bytes; SENDQ its bytes not yet acknowledged
enum { NETO_KIND = 0, NETO_PORT = 1, NETO_QUEUED = 2, NETO_DROPS = 3, NETO_OWNER = 4,
       NETO_STATE = 5, NETO_RIP = 6, NETO_RPORT = 7, NETO_SENDQ = 8, NETO_WORDS = 9 };

// state()'s words
enum { NETST_KIND = 0, NETST_STATE = 1, NETST_PORT = 2, NETST_RIP = 3, NETST_RPORT = 4,
       NETST_IN = 5, NETST_OUT = 6, NETST_ERR = 7, NETST_READY = 8, NETST_WORDS = 9 };
// TCP's states (RFC 793's order), its errors, and readiness's bits (poll's)
enum { NETT_CLOSED = 0, NETT_LISTENING = 1, NETT_SYNSENT = 2, NETT_SYNRCVD = 3, NETT_EST = 4,
       NETT_FW1 = 5, NETT_FW2 = 6, NETT_CLOSEWAIT = 7, NETT_CLOSING = 8, NETT_LASTACK = 9, NETT_TIMEWAIT = 10 };
enum { NETE_REFUSED = 1, NETE_TIMEDOUT = 2, NETE_RESET = 3 };
enum { NETR_IN = 1, NETR_OUT = 4, NETR_ERR = 8, NETR_HUP = 16 };
