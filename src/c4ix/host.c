//
// C4IX host detection.
//
// One INFO opcode tells the kernel what it is standing on: c4m returns
// its C4I_* feature bits. (Plain c4 has no INFO at all; it runs C4IX
// only through c4m.c, and then C4IX sees c4m.) Anything that depends on
// a feature asks this module instead of probing.
//

#include "c4ix.h"

static int hinfo;
static int detected;

int host_detect() {
    hinfo = __c4_info();
    detected = 1;
    return hinfo;
}

int host_info() {
    if (!detected) host_detect();
    return hinfo;
}

// What a TASK is told. host_info() was read at boot, before the kernel
// installed its trap handler, so it lacks C4I_TRAPH (0x400) -- and that
// bit is the machine's promise that probing a custom opcode is safe,
// which for a task under C4IX it is: every one of them lands in this
// kernel. C4KE's tools test it before asking for OP_VFS_PUT, so without
// it c4cc could not write what it compiled. Everything else verbatim.
int task_info() {
    return host_info() | 0x400;
}

int host_has(int bit) {
    return (host_info() & bit) == bit;
}

// The only host C4IX runs on (boot.c refuses any other).
char *host_name() {
    return host_has(C4IX_I_C4M) ? "c4m" : "not c4m";
}

// ---- the program that is the machine (the world window's WHOST) ----
//
// c4m is the machine; the program that runs it says which it is in the
// world window's WHOST (0x5B0, docs/c4ix-tls.md "The world window";
// libjs/world.js, c4pc's dev.c world_rd): its kind in bits 24-31, and its
// version, MAJOR.MINOR.PATCH a byte each below. 0 from a host before
// WHOST (2026-12-26), which was libjs or c4pc, and from none: native c4m
// has no world window (C4I_WORLD).
enum { HOST_I_WORLD = 0x2000000, HOST_WHOST = 0x5b0,
       HOST_LIBJS = 1, HOST_C4PC = 2, HOST_C4PCHOST = 3 };
static char host_prog_buf[40];

static int host_putdec(char *b, int n, int v) {
    char d[12];
    int k;
    k = 0;
    d[k] = '0' + v % 10; ++k; v = v / 10;
    while (v) { d[k] = '0' + v % 10; ++k; v = v / 10; }
    while (k) { --k; b[n] = d[k]; ++n; }
    return n;
}

// The program's name, and its version where it gives one: "c4pc 1.0.0",
// "c4pc-host 1.0.0", "libjs". A host from before WHOST that is libjs's or
// c4pc's kind (C4IX_I_C4MJS) is "libjs", as the kernel said of both
// before; 0 under native c4m.
char *host_program() {
    int w, n;
    char *s;
    w = host_has(HOST_I_WORLD) ? *(int *)HOST_WHOST : 0;
    n = (w >> 24) & 255;
    if (n == HOST_C4PC) s = "c4pc";
    else if (n == HOST_C4PCHOST) s = "c4pc-host";
    else if (n == HOST_LIBJS || host_has(C4IX_I_C4MJS)) s = "libjs";
    else return 0;
    n = 0;
    while (s[n]) { host_prog_buf[n] = s[n]; ++n; }
    if (w & 0xffffff) {
        host_prog_buf[n] = ' '; ++n;
        n = host_putdec(host_prog_buf, n, (w >> 16) & 255);
        host_prog_buf[n] = '.'; ++n;
        n = host_putdec(host_prog_buf, n, (w >> 8) & 255);
        host_prog_buf[n] = '.'; ++n;
        n = host_putdec(host_prog_buf, n, w & 255);
    }
    host_prog_buf[n] = 0;
    return host_prog_buf;
}
