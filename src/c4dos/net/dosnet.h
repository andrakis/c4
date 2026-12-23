// dosnet.h -- C4DOS's network driver, NET.SYS, as a program sees it
// (plan-c4dos-net.md; docs/c4dos-design.md, "Drivers that load").
//
// NET.SYS is loaded by CONFIG.SYS's DEVICE=NET.SYS, stays resident and
// offers this table to every program by name: DOS's drv_get("NET"), API
// v9's slot 37. Its calls never wait; a program that wants to wait loops,
// calling dos_idle() between looks so that the stack and a shell's loop
// both get their turns.
//
// Words of the table. Calls are code addresses, called directly (the
// machines this runs on have indirect calls); a slot is 0 where this
// version of NET.SYS has nothing there yet.
enum {
    NETT_MAGIC = 0,     // NETT_MAGIC_V
    NETT_VERSION = 1,   // 1: N0, the card and its address
    NETT_POLL = 2,      // poll() -> ms until it wants another turn: the card and the timers looked at
    NETT_IFINFO = 3,    // ifinfo(int *out, int n) -> words written: NETI_* below
    NETT_IFSET = 4,     // ifset(op, a, b) -> 0, or -1: NETS_* below
    NETT_WORDS = 24     // the table's size; the sockets (N1 on) fill the rest
};
#define NETT_MAGIC_V 0x43344e54   /* "C4NT" */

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
    NETI_WORDS = 16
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
