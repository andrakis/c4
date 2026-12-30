// C4IX userland: c4exporter -- this machine's numbers for Prometheus, as
// node_exporter gives a Linux machine's: GET /metrics on TCP port 9110, in
// Prometheus's text format (docs/c4ix-metrics.md).
//
//   c4exporter on [-p PORT]   serve now and at every boot: its line in the
//                             boot script (/etc/rc), saved (sync)
//   c4exporter off            stop it and take its line out
//   c4exporter                whether it is on, and running
//   c4exporter -d [-p PORT]   serve in the background (the boot script's
//                             line): a copy started, its task id in
//                             /var/run/c4exporter.pid, and this one done
//   c4exporter -f [-p PORT]   serve, in the foreground
//   c4exporter -1             the metrics once, on standard output
//
// Every number is read when Prometheus asks, from /proc and the kernel's
// calls: the CPUs' time (/proc/stat), the load (/proc/loadavg), memory and
// swap (/proc/meminfo), the disks mounted (/proc/mounts, statfs) and their
// reads and writes (/proc/diskstats), the network card (SYS_NETCTL), the
// tasks, the clock, the name and the kernel (/proc/version). The names are
// node_exporter's where the number means the same, so its dashboards'
// queries work; c4ix_ where C4IX's differs or Linux has none.
//
// Off until turned on, as sshd is: a fresh boot of any image serves
// nothing. Anyone who can reach the port can read the numbers (nothing in
// them is secret, but they say what the machine is and does); keep it on a
// network you trust.

#include "c4ix_user.h"
#include "c4ix_net.h"

enum {
    PORT = 9110, OBMAX = 65536, RQ = 2048, TIMEOUT = 5000,
    O_NONBLOCK = 2048, C4X_O_EXCL = 8192, CR = 13, SIGTERM = 15, SIGKILL = 9,
    SYS_STATFS = 251, MAXS = 64, PBUF = 4096
};

static char *me = "c4exporter";
static char *RC = "/etc/rc";
static char *RUNDIR = "/var/run";
static char *PIDF = "/var/run/c4exporter.pid";
// where a c4exporter before 2026-12-25 wrote it: read, so `off` still stops
// one running, but only if root wrote the file and the task it names is a
// c4exporter of root's. /tmp is anyone's; never written here
static char *OLDPIDF = "/tmp/c4exporter.pid";
static char *BIN = "/bin/c4exporter";

static int ksys(int num, long a, long b, long c) { return __c4_opcode(c, b, a, num); }

static int usage() {
    ufprintf(STDERR, "usage: c4exporter on [-p PORT]   serve /metrics now and at every boot (port %d)\n", PORT);
    ufprintf(STDERR, "       c4exporter off            stop, and not at boot\n");
    ufprintf(STDERR, "       c4exporter                whether it is on\n");
    ufprintf(STDERR, "       c4exporter -d|-f [-p PORT] serve, in the background or the foreground\n");
    ufprintf(STDERR, "       c4exporter -1             the metrics once, on standard output\n");
    return 2;
}

// ---- the text: a buffer, and the numbers into it --------------------------

static char *ob;
static int on_, ob_full;

static void s_(char *s) {
    while (*s) {
        if (on_ >= OBMAX - 1) { ob_full = 1; return; }
        ob[on_++] = *s++;
    }
    ob[on_] = 0;
}
static void c_(int c) { char b[2]; b[0] = c; b[1] = 0; s_(b); }
static void ll_(long long v) {
    char d[24];
    int n;
    if (v < 0) { c_('-'); v = 0 - v; }
    n = 0;
    d[n++] = '0' + (int)(v % 10); v = v / 10;
    while (v) { d[n++] = '0' + (int)(v % 10); v = v / 10; }
    while (n) c_(d[--n]);
}
static void d_(int v) { ll_((long long)v); }
// a word read as unsigned: a counter the kernel keeps in a word is still
// counting up past 2^31 on a 32-bit machine (a 64-bit word never gets there;
// a long, as the kernel's records are)
static long long u32(long v) {
    long long x;
    if (v >= 0 || sizeof(long) > 4) return (long long)v;
    x = (long long)(v & 2147483647);
    x = x + 1073741824;
    return x + 1073741824;
}
static void u_(long v) { ll_(u32(v)); }
// MS milliseconds as seconds, "12.345"
static void ms_(long long ms) {
    int f;
    if (ms < 0) ms = 0;
    ll_(ms / 1000);
    f = (int)(ms % 1000);
    c_('.');
    c_('0' + f / 100); c_('0' + f / 10 % 10); c_('0' + f % 10);
}
// a label's value, its \ " and newlines escaped
static void lv_(char *s) {
    while (*s) {
        if (*s == '\\' || *s == '"') { c_('\\'); c_(*s); }
        else if (*s == 10) { c_('\\'); c_('n'); }
        else if (*s >= 32) c_(*s);
        ++s;
    }
}

// HELP and TYPE once a metric, before its first sample
static void meta(char *name, char *type, char *help) {
    s_("# HELP "); s_(name); c_(' '); s_(help); c_(10);
    s_("# TYPE "); s_(name); c_(' '); s_(type); c_(10);
}
// a sample's name and its labels: name{k="v",...} up to the value
static void name0(char *name) { s_(name); }
static void lab(char *k, char *v, int first) {
    c_(first ? '{' : ',');
    s_(k); s_("=\""); lv_(v); c_('"');
}
static void endl() { c_('}'); }
// whole samples
static void g_ll(char *name, long long v) { s_(name); c_(' '); ll_(v); c_(10); }
static void g_one(char *name, char *type, char *help, long long v) { meta(name, type, help); g_ll(name, v); }

// ---- reading /proc -------------------------------------------------------

static char pb[PBUF];
static int slurp(char *path) {
    int n;
    n = uslurp(path, pb, PBUF - 1);
    if (n < 0) n = 0;
    pb[n] = 0;
    return n;
}
// the number after "KEY " at a line's start in BUF; DEF if none
static long long kv(char *buf, char *key, long long def) {
    char *p;
    int k;
    long long v;
    p = buf;
    while (*p) {
        k = 0;
        while (key[k] && p[k] == key[k]) ++k;
        if (!key[k] && p[k] == ' ') {
            p = p + k + 1;
            v = 0;
            while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); ++p; }
            return v;
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return def;
}
// the word after "KEY " into OUT (MAX bytes), "" if none
static char *kw(char *buf, char *key, char *out, int max) {
    char *p;
    int k;
    out[0] = 0;
    p = buf;
    while (*p) {
        k = 0;
        while (key[k] && p[k] == key[k]) ++k;
        if (!key[k] && p[k] == ' ') {
            p = p + k + 1;
            k = 0;
            while (*p && *p != 10 && *p != ' ' && k < max - 1) out[k++] = *p++;
            out[k] = 0;
            return out;
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return out;
}
// a decimal at *PP, and past it and the blanks after
static long long num(char **pp) {
    char *p;
    long long v;
    p = *pp;
    v = 0;
    while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); ++p; }
    while (*p == ' ' || *p == 9) ++p;
    *pp = p;
    return v;
}
// a word at *PP into OUT, and past it and the blanks after
static char *word(char **pp, char *out, int max) {
    char *p;
    int k;
    p = *pp;
    k = 0;
    while (*p && *p != ' ' && *p != 10 && *p != 9) { if (k < max - 1) out[k++] = *p; ++p; }
    out[k] = 0;
    while (*p == ' ' || *p == 9) ++p;
    *pp = p;
    return out;
}
static char *nextline(char *p) { while (*p && *p != 10) ++p; return *p ? p + 1 : p; }

// ---- the metrics ----------------------------------------------------------

// the machine: its clock, how long it has been up, its name, its kernel
static void m_system() {
    long ts[2], up[2];
    char host[68], v[32], kb[16], id[16], bits[8], flags[256], *p;
    int hasdate, k;
    hasdate = uclock(0, ts) == 0;
    if (uclock(1, up) < 0) { up[0] = 0; up[1] = 0; slurp("/proc/uptime"); p = pb; up[0] = (int)num(&p); }
    meta("node_time_seconds", "gauge", "The machine's clock, seconds since 1970 (UTC).");
    if (hasdate) g_ll("node_time_seconds", u32(ts[0]));
    meta("node_boot_time_seconds", "gauge", "When the machine booted, seconds since 1970.");
    if (hasdate) g_ll("node_boot_time_seconds", u32(ts[0]) - up[0]);
    meta("c4ix_uptime_seconds", "gauge", "Seconds since the kernel started (the machine's clock).");
    s_("c4ix_uptime_seconds "); ms_((long long)up[0] * 1000 + up[1] / 1000000); c_(10);

    if (ugethostname(host, 68) < 0) ustrcpy(host, "c4ix");
    slurp("/proc/version");
    kw(pb, "release", v, 32);
    kw(pb, "bits", bits, 8);
    p = pb;
    kb[0] = 0; id[0] = 0;
    while (*p) {
        if (ustarts(p, "image ")) { p = p + 6; word(&p, kb, 16); word(&p, id, 16); break; }
        p = nextline(p);
    }
    meta("node_uname_info", "gauge", "The system's names, as uname gives them.");
    name0("node_uname_info");
    lab("sysname", "C4IX", 1); lab("release", v[0] ? v : "1", 0); lab("version", id, 0);
    lab("machine", bits[0] == '6' ? "c4m64" : "c4m32", 0); lab("nodename", host, 0); lab("domainname", "(none)", 0);
    endl(); s_(" 1\n");
    // the processors' flags, from /proc/cpuinfo's first block
    slurp("/proc/cpuinfo");
    flags[0] = 0;
    p = pb;
    while (*p) {
        if (ustarts(p, "flags")) {
            while (*p && *p != ':') ++p;
            if (*p) ++p;
            while (*p == ' ' || *p == 9) ++p;
            k = 0;
            while (*p && *p != 10 && k < 255) flags[k++] = *p++;
            flags[k] = 0;
            break;
        }
        p = nextline(p);
    }
    slurp("/proc/version");
    meta("c4ix_kernel_info", "gauge", "The kernel: its release, word size, image size in KB and image id (/proc/version), and the host's flags.");
    name0("c4ix_kernel_info");
    kw(pb, "release", v, 32);
    lab("release", v, 1); lab("bits", bits, 0); lab("image_kb", kb, 0); lab("image_id", id, 0); lab("flags", flags, 0);
    endl(); s_(" 1\n");
}

// the CPUs' time, by mode (/proc/stat's cycles over cpms), the load, the
// tasks and the switches between them
static char st[PBUF];
static void m_cpu() {
    char *p, w[16], cpu[8];
    long long user, sys, idle, cpms;
    int nap, n, k;
    slurp("/proc/stat");
    ustrcpy(st, pb);
    cpms = kv(st, "cpms", 0);
    meta("node_cpu_seconds_total", "counter", "Seconds each CPU spent in each mode: its tasks' own (user), the kernel's for them (system), and idle (its idle task, and its naps).");
    p = st;
    while (*p) {
        if (ustarts(p, "cpu") && p[3] >= '0' && p[3] <= '9' && cpms > 0) {
            p = p + 3;
            word(&p, cpu, 8);
            user = num(&p); sys = num(&p); idle = num(&p); nap = (int)num(&p);
            name0("node_cpu_seconds_total"); lab("cpu", cpu, 1); lab("mode", "user", 0); endl(); c_(' '); ms_(user / cpms); c_(10);
            name0("node_cpu_seconds_total"); lab("cpu", cpu, 1); lab("mode", "system", 0); endl(); c_(' '); ms_(sys / cpms); c_(10);
            name0("node_cpu_seconds_total"); lab("cpu", cpu, 1); lab("mode", "idle", 0); endl(); c_(' '); ms_(idle / cpms + nap); c_(10);
        }
        p = nextline(p);
    }
    meta("c4ix_cpu_cycles_total", "counter", "Cycles each CPU ran, by mode: user, system (the kernel's for the tasks) and idle.");
    p = st;
    while (*p) {
        if (ustarts(p, "cpu") && p[3] >= '0' && p[3] <= '9') {
            p = p + 3;
            word(&p, cpu, 8);
            user = num(&p); sys = num(&p); idle = num(&p);
            name0("c4ix_cpu_cycles_total"); lab("cpu", cpu, 1); lab("mode", "user", 0); endl(); c_(' '); ll_(user); c_(10);
            name0("c4ix_cpu_cycles_total"); lab("cpu", cpu, 1); lab("mode", "system", 0); endl(); c_(' '); ll_(sys); c_(10);
            name0("c4ix_cpu_cycles_total"); lab("cpu", cpu, 1); lab("mode", "idle", 0); endl(); c_(' '); ll_(idle); c_(10);
        }
        p = nextline(p);
    }
    meta("c4ix_cpu_nap_seconds_total", "counter", "Seconds each CPU napped or parked with nothing to run (part of node_cpu_seconds_total's idle).");
    p = st;
    while (*p) {
        if (ustarts(p, "cpu") && p[3] >= '0' && p[3] <= '9') {
            p = p + 3;
            word(&p, cpu, 8);
            num(&p); num(&p); num(&p); nap = (int)num(&p);
            name0("c4ix_cpu_nap_seconds_total"); lab("cpu", cpu, 1); endl(); c_(' '); ms_((long long)nap); c_(10);
        }
        p = nextline(p);
    }
    g_one("c4ix_cpu_cycles_per_second", "gauge", "The CPUs' rate, as the kernel measured it at boot and then learned from busy CPUs (0: not measured).", cpms * 1000);
    g_one("node_context_switches_total", "counter", "Context switches since boot.", kv(st, "ctxt", 0));
    g_one("node_forks_total", "counter", "Tasks made since boot.", kv(st, "created", 0));
    g_one("node_procs_running", "gauge", "Tasks that could run now: running, or ready for a CPU.", kv(st, "running", 0));
    meta("c4ix_tasks", "gauge", "Tasks by state (the CPUs' idle tasks not counted).");
    k = 0;
    while (k < 6) {
        if (k == 0) ustrcpy(w, "running");
        if (k == 1) ustrcpy(w, "sleeping");
        if (k == 2) ustrcpy(w, "waiting");
        if (k == 3) ustrcpy(w, "blocked");
        if (k == 4) ustrcpy(w, "vfork");
        if (k == 5) ustrcpy(w, "zombie");
        name0("c4ix_tasks"); lab("state", w, 1); endl(); c_(' '); ll_(kv(st, w, 0)); c_(10);
        ++k;
    }
    // /proc/loadavg: "0.12 0.05 0.01 1/23 45"
    n = slurp("/proc/loadavg");
    if (n > 0) {
        p = pb;
        k = 0;
        while (k < 3) {
            word(&p, w, 16);
            if (k == 0) meta("node_load1", "gauge", "The load average over 1 minute: tasks that could run.");
            if (k == 1) meta("node_load5", "gauge", "The load average over 5 minutes.");
            if (k == 2) meta("node_load15", "gauge", "The load average over 15 minutes.");
            s_(k == 0 ? "node_load1 " : k == 1 ? "node_load5 " : "node_load15 "); s_(w); c_(10);
            ++k;
        }
    }
}

// memory and swap (/proc/meminfo, in KB)
static void m_memory() {
    long long heap, used, cached, files, swap, swapfree, v;
    slurp("/proc/meminfo");
    heap = kv(pb, "heap", 0 - 1);
    used = kv(pb, "used", 0 - 1);
    cached = kv(pb, "cached", 0);
    files = kv(pb, "files", 0);
    if (heap >= 0) g_one("node_memory_MemTotal_bytes", "gauge", "The machine's memory: C4IX's heap.", heap * 1024);
    if (used >= 0) {
        g_one("node_memory_MemFree_bytes", "gauge", "Memory not in use.", (heap - used) * 1024);
        g_one("node_memory_MemAvailable_bytes", "gauge", "Memory a program could have: what is free, and the cache of the host's files, which is dropped when memory is wanted.", (heap - used + cached) * 1024);
        g_one("c4ix_memory_used_bytes", "gauge", "Memory in use, the cache among it.", used * 1024);
    }
    g_one("node_memory_Cached_bytes", "gauge", "Files read from the host and kept (the cache).", cached * 1024);
    g_one("c4ix_memory_files_bytes", "gauge", "Files in memory not yet saved anywhere: written since the last sync, and /tmp's.", files * 1024);
    v = kv(pb, "largest", 0 - 1);
    if (v >= 0) g_one("c4ix_memory_largest_free_bytes", "gauge", "The biggest block of free memory.", v * 1024);
    v = kv(pb, "frames", 0 - 1);
    if (v >= 0) g_one("c4ix_memory_frames_bytes", "gauge", "Under the MMU: the heap's blocks of single pages.", v * 1024);
    swap = kv(pb, "swap", 0 - 1);
    swapfree = kv(pb, "swapfree", 0);
    meta("node_memory_SwapTotal_bytes", "gauge", "Swap space (0: none).");
    g_ll("node_memory_SwapTotal_bytes", swap > 0 ? swap * 1024 : 0);
    meta("node_memory_SwapFree_bytes", "gauge", "Swap space not in use.");
    g_ll("node_memory_SwapFree_bytes", swap > 0 ? swapfree * 1024 : 0);
    if (swap > 0) {
        g_one("node_vmstat_pswpin", "untyped", "Pages read in from swap since boot.", kv(pb, "swapins", 0));
        g_one("node_vmstat_pswpout", "untyped", "Pages written out to swap since boot.", kv(pb, "swapouts", 0));
        g_one("c4ix_swap_held_tasks", "gauge", "Tasks load control holds while the machine pages.", kv(pb, "held", 0));
    }
}

// the filesystems: / in memory unless a disk is mounted there, and each
// disk mounted (/proc/mounts, statfs); each disk's reads and writes
static void fs_row(char *dev, char *at, char *type, int ro, long long size, long long free_, int which) {
    name0(which == 0 ? "node_filesystem_size_bytes" : which == 1 ? "node_filesystem_free_bytes" :
          which == 2 ? "node_filesystem_avail_bytes" : "node_filesystem_readonly");
    lab("device", dev, 1); lab("mountpoint", at, 0); lab("fstype", type, 0); endl();
    c_(' ');
    if (which == 0) ll_(size);
    else if (which == 3) d_(ro);
    else ll_(free_);
    c_(10);
}
static char mt[PBUF];
static void m_disks() {
    char dev[32], at[256], type[16], rw[8], *p;
    long long heap, used, size, free_;
    long long a[4];
    long fs[8];
    int k, rootdisk, bs;
    slurp("/proc/mounts");
    ustrcpy(mt, pb);
    slurp("/proc/meminfo");
    heap = kv(pb, "heap", 0 - 1);
    used = kv(pb, "used", 0 - 1);
    rootdisk = 0;
    p = mt;
    while (*p) { word(&p, dev, 32); word(&p, at, 256); if (!ustrcmp(at, "/")) rootdisk = 1; p = nextline(p); }
    k = 0;
    while (k < 4) {
        if (k == 0) meta("node_filesystem_size_bytes", "gauge", "Each filesystem's size: / in memory (ramfs, the heap), and each disk mounted.");
        if (k == 1) meta("node_filesystem_free_bytes", "gauge", "Each filesystem's free space.");
        if (k == 2) meta("node_filesystem_avail_bytes", "gauge", "Each filesystem's space a program can have (ext2's reserved blocks not taken off).");
        if (k == 3) meta("node_filesystem_readonly", "gauge", "1 if the filesystem is mounted read-only.");
        if (!rootdisk && heap >= 0 && used >= 0) fs_row("ram", "/", "ramfs", 0, heap * 1024, (heap - used) * 1024, k);
        p = mt;
        while (*p) {
            word(&p, dev, 32); word(&p, at, 256); word(&p, type, 16); word(&p, rw, 8);
            p = nextline(p);
            if (!at[0] || ksys(SYS_STATFS, (long)at, (long)fs, 0) < 0) continue;
            bs = fs[0];
            size = u32(fs[1]) * bs;
            free_ = u32(fs[2]) * bs;
            fs_row(dev, at, type[0] ? type : "ext2", rw[0] == 'r' && rw[1] == 'o', size, free_, k);
        }
        ++k;
    }
    // /proc/diskstats: "hd0 READS SECTORS WRITES SECTORS"
    slurp("/proc/diskstats");
    k = 0;
    while (k < 4) {
        if (k == 0) meta("node_disk_reads_completed_total", "counter", "Reads each disk has done since boot.");
        if (k == 1) meta("node_disk_read_bytes_total", "counter", "Bytes read from each disk since boot.");
        if (k == 2) meta("node_disk_writes_completed_total", "counter", "Writes each disk has done since boot.");
        if (k == 3) meta("node_disk_written_bytes_total", "counter", "Bytes written to each disk since boot.");
        p = pb;
        while (*p) {
            word(&p, dev, 32);
            a[0] = num(&p); a[1] = num(&p); a[2] = num(&p); a[3] = num(&p);
            p = nextline(p);
            if (!dev[0]) continue;
            name0(k == 0 ? "node_disk_reads_completed_total" : k == 1 ? "node_disk_read_bytes_total" :
                  k == 2 ? "node_disk_writes_completed_total" : "node_disk_written_bytes_total");
            lab("device", dev, 1); endl(); c_(' ');
            ll_(k == 1 || k == 3 ? a[k] * 512 : a[k]);
            c_(10);
        }
        ++k;
    }
}

static char *ipstr(int ip, char *out) { return uipstr(ip, out); }
static long sk[MAXS * NS_WORDS];
// the network: the card (net0) and loopback (lo), TCP's counts, the sockets
static void m_net() {
    long v[NI_WORDS];
    int n, k, est, lis, other;
    char mac[24], ip[20], mask[20], gw[20], *hx;
    if (unetinfo(v) < NI_WORDS) return;
    hx = "0123456789abcdef";
    k = 0;
    while (k < 6) {
        mac[k * 3] = hx[(v[NI_MAC + k] >> 4) & 15];
        mac[k * 3 + 1] = hx[v[NI_MAC + k] & 15];
        mac[k * 3 + 2] = k < 5 ? ':' : 0;
        ++k;
    }
    meta("node_network_up", "gauge", "1 if the interface is up and has a link.");
    if (v[NI_UP]) { name0("node_network_up"); lab("device", "net0", 1); endl(); s_(v[NI_UP] == 1 ? " 1\n" : " 0\n"); }
    s_("node_network_up{device=\"lo\"} 1\n");
    meta("node_network_info", "gauge", "Each interface: its MAC address, state, and IPv4 address, mask and gateway.");
    if (v[NI_UP]) {
        name0("node_network_info"); lab("device", "net0", 1); lab("address", mac, 0);
        lab("operstate", v[NI_UP] == 1 ? "up" : "down", 0);
        lab("ip", v[NI_UP] == 1 ? ipstr(v[NI_IP], ip) : "", 0);
        lab("netmask", v[NI_UP] == 1 ? ipstr(v[NI_MASK], mask) : "", 0);
        lab("gateway", v[NI_GW] ? ipstr(v[NI_GW], gw) : "", 0);
        endl(); s_(" 1\n");
    }
    s_("node_network_info{device=\"lo\",address=\"00:00:00:00:00:00\",operstate=\"unknown\",ip=\"127.0.0.1\",netmask=\"255.0.0.0\",gateway=\"\"} 1\n");
    if (v[NI_UP]) {
        meta("node_network_mtu_bytes", "gauge", "Each interface's MTU.");
        s_("node_network_mtu_bytes{device=\"net0\"} "); d_(v[NI_MTU] > 0 ? v[NI_MTU] : 1500); c_(10);
    }
    k = 0;
    while (k < 7) {
        if (k == 0) meta("node_network_receive_bytes_total", "counter", "Bytes each interface received.");
        if (k == 1) meta("node_network_receive_packets_total", "counter", "Packets each interface received (lo: the packets it carried).");
        if (k == 2) meta("node_network_transmit_bytes_total", "counter", "Bytes each interface sent.");
        if (k == 3) meta("node_network_transmit_packets_total", "counter", "Packets each interface sent (lo: the packets it carried).");
        if (k == 4) meta("node_network_receive_drop_total", "counter", "Packets each interface dropped.");
        if (k == 5) meta("node_network_receive_errs_total", "counter", "Malformed packets each interface received.");
        if (k == 6) meta("c4ix_network_receive_noport_total", "counter", "Packets received for a port nothing listens on.");
        if (v[NI_UP]) {
            name0(k == 0 ? "node_network_receive_bytes_total" : k == 1 ? "node_network_receive_packets_total" :
                  k == 2 ? "node_network_transmit_bytes_total" : k == 3 ? "node_network_transmit_packets_total" :
                  k == 4 ? "node_network_receive_drop_total" : k == 5 ? "node_network_receive_errs_total" :
                  "c4ix_network_receive_noport_total");
            lab("device", "net0", 1); endl(); c_(' ');
            u_(k == 0 ? v[NI_RXB] : k == 1 ? v[NI_RX] : k == 2 ? v[NI_TXB] : k == 3 ? v[NI_TX] :
               k == 4 ? v[NI_DROP] : k == 5 ? v[NI_BAD] : v[NI_NOPORT]);
            c_(10);
        }
        if (k == 1 || k == 3) { name0(k == 1 ? "node_network_receive_packets_total" : "node_network_transmit_packets_total"); s_("{device=\"lo\"} "); u_(v[NI_LO]); c_(10); }
        ++k;
    }
    g_one("node_netstat_Tcp_OutSegs", "untyped", "TCP segments sent.", (long long)v[NI_TSEG]);
    g_one("node_netstat_Tcp_OutRsts", "untyped", "TCP resets sent.", (long long)v[NI_TRST]);
    g_one("c4ix_tcp_timeouts_total", "counter", "TCP retransmission timeouts.", (long long)v[NI_TREX]);
    g_one("c4ix_sockets", "gauge", "Sockets open.", (long long)v[NI_SOCKS]);
    n = unetsocks(sk, MAXS * NS_WORDS);
    est = 0; lis = 0; other = 0;
    k = 0;
    while (k < n) {
        if (sk[k * NS_WORDS + NS_KIND] == SOCK_TCP) {
            if (sk[k * NS_WORDS + NS_STATE] == 4) ++est;
            else if (sk[k * NS_WORDS + NS_STATE] == 1) ++lis;
            else ++other;
        }
        ++k;
    }
    g_one("node_netstat_Tcp_CurrEstab", "gauge", "TCP connections established now.", (long long)est);
    meta("c4ix_tcp_sockets", "gauge", "TCP sockets by state: listening, established, and the rest (opening or closing).");
    s_("c4ix_tcp_sockets{state=\"listen\"} "); d_(lis); c_(10);
    s_("c4ix_tcp_sockets{state=\"established\"} "); d_(est); c_(10);
    s_("c4ix_tcp_sockets{state=\"other\"} "); d_(other); c_(10);
}

static int scrapes;
// every metric into ob; its length
static int metrics() {
    long t0[2], t1[2];
    int f, d;
    long long us;
    on_ = 0; ob_full = 0; ob[0] = 0;
    uclock(1, t0);
    ++scrapes;
    m_system();
    m_cpu();
    m_memory();
    m_disks();
    m_net();
    g_one("c4ix_exporter_scrapes_total", "counter", "Times c4exporter has been asked for the metrics since it started.", (long long)scrapes);
    uclock(1, t1);
    us = ((long long)t1[0] - t0[0]) * 1000000 + (t1[1] - t0[1]) / 1000;
    meta("c4ix_exporter_scrape_duration_seconds", "gauge", "How long these numbers took to gather.");
    s_("c4ix_exporter_scrape_duration_seconds "); ll_(us / 1000000); c_('.');
    f = (int)(us % 1000000);
    d = 100000;
    while (d) { c_('0' + f / d % 10); d = d / 10; }
    c_(10);
    if (ob_full) ufprintf(STDERR, "%s: the metrics were cut short at %d bytes\n", me, OBMAX);
    return on_;
}

// ---- serving --------------------------------------------------------------

// cat for an HTTP head: each \n as CR LF (c4lc's '\r' is a 10: 13 it is)
static char *hcat(char *p, char *s) {
    while (*s) { if (*s == 10) *p++ = CR; *p++ = *s++; }
    *p = 0;
    return p;
}
static char *cat(char *p, char *s) { while (*s) *p++ = *s++; *p = 0; return p; }

// all of LEN bytes of BUF to FD (not waiting: poll for room), or give up
// after TIMEOUT with nothing moving
static int sendall(int fd, char *buf, int len) {
    long p[3];
    int k, last;
    last = __time();
    while (len > 0) {
        k = write(fd, buf, len);
        if (k > 0) { buf = buf + k; len = len - k; last = __time(); continue; }
        if (__time() - last >= TIMEOUT) return 0 - 1;
        p[0] = fd; p[1] = POLL_OUT; p[2] = 0;
        if (upoll(p, 1, 1000) < 0 || (p[2] & (POLL_ERR | POLL_HUP | POLL_NVAL))) return 0 - 1;
    }
    return 0;
}

static char rq[RQ];
static char hd[512];
// one connection: its request read to its empty line, answered, closed
static void serve(int fd) {
    int n, k;
    long p[3];
    int start, code, len, head;
    char *path, *h, b[12];
    n = 0;
    start = __time();
    while (n < RQ - 1) {
        k = uread(fd, rq + n, RQ - 1 - n);
        if (k > 0) {
            n = n + k;
            rq[n] = 0;
            // the head ends at an empty line, CR LF or LF
            k = 0;
            while (k + 1 < n) {
                if (rq[k] == 10 && (rq[k + 1] == 10 || (rq[k + 1] == CR && k + 2 < n && rq[k + 2] == 10))) break;
                ++k;
            }
            if (k + 1 < n) break;
            continue;
        }
        if (k == 0) break;                  // the client's end
        if (__time() - start >= TIMEOUT) { uclose(fd); return; }
        p[0] = fd; p[1] = POLL_IN; p[2] = 0;
        if (upoll(p, 1, 1000) < 0) { uclose(fd); return; }
    }
    rq[n] = 0;
    head = ustarts(rq, "HEAD ");
    path = rq;
    while (*path && *path != ' ') ++path;
    while (*path == ' ') ++path;
    code = 200;
    len = 0;
    if (!ustarts(rq, "GET ") && !head) code = 405;
    else if (ustarts(path, "/metrics") && (path[8] == ' ' || path[8] == '?' || path[8] == CR || path[8] == 10 || !path[8])) len = metrics();
    else if (path[0] == '/' && (path[1] == ' ' || path[1] == CR || path[1] == 10 || !path[1])) {
        on_ = 0; ob[0] = 0;
        s_("<html><head><title>c4exporter</title></head><body><h1>c4exporter</h1>\n"
           "<p>C4IX's numbers for Prometheus: <a href=\"/metrics\">/metrics</a></p></body></html>\n");
        len = on_;
        code = 1;
    } else code = 404;
    h = hd;
    if (code == 200 || code == 1) {
        h = cat(h, "HTTP/1.0 200 OK");
        h = hcat(h, code == 1 ? "\nContent-Type: text/html\n" : "\nContent-Type: text/plain; version=0.0.4; charset=utf-8\n");
    } else if (code == 404) {
        h = cat(h, "HTTP/1.0 404 Not Found");
        h = hcat(h, "\nContent-Type: text/plain\n");
        on_ = 0; ob[0] = 0; s_("not found: try /metrics\n"); len = on_;
    } else {
        h = cat(h, "HTTP/1.0 405 Method Not Allowed");
        h = hcat(h, "\nAllow: GET, HEAD\nContent-Type: text/plain\n");
        on_ = 0; ob[0] = 0; s_("GET /metrics\n"); len = on_;
    }
    h = hcat(h, "Server: c4exporter\nConnection: close\nContent-Length: ");
    h = cat(h, uitoa(len, b));
    h = hcat(h, "\n\n");
    if (sendall(fd, hd, h - hd) == 0 && !head) sendall(fd, ob, len);
    uclose(fd);
}

static int listenon(int port) {
    int fd;
    if ((fd = usocket(SOCK_TCP)) < 0) { ufprintf(STDERR, "%s: no socket (no network in this kernel?)\n", me); return 0 - 1; }
    if (ubind(fd, port) < 0) { ufprintf(STDERR, "%s: port %d is taken\n", me, port); uclose(fd); return 0 - 1; }
    if (ulisten(fd, 8) < 0) { ufprintf(STDERR, "%s: cannot listen on %d\n", me, port); uclose(fd); return 0 - 1; }
    return fd;
}

// the server: connections one at a time (a scrape takes milliseconds)
static int serve_forever(int fd) {
    long p[3];
    int c, ip, port;
    while (1) {
        p[0] = fd; p[1] = POLL_IN; p[2] = 0;
        if (upoll(p, 1, 0 - 1) < 0) { ufprintf(STDERR, "%s: poll failed\n", me); return 1; }
        if (!(p[2] & POLL_IN)) continue;
        if ((c = uaccept4(fd, &ip, &port, O_NONBLOCK)) < 0) continue;
        serve(c);
    }
    return 0;
}

// ---- on, off, and whether it is ---------------------------------------------

static int exists(char *path) {
    long st[4];
    return ustat(path, st) == 0 && st[0] == 2;
}
// task PID there, not ended, a c4exporter (its program's name) and root's,
// or nobody's (the server is, once it has its port: plan-nonroot.md NR1):
// a pid file may be an old boot's (a disk's /var/run is kept) or, the old
// one, anyone's, so be sure of what is stopped
static int alive(int pid) {
    long info[TASKINFO_WORDS];
    int i;
    char *name, *base;
    if (pid <= 1) return 0;
    i = 0;
    while (utaskinfo(i, info)) {
        if (info[0] == pid) {
            if (info[2] == TS_ZOMBIE || (info[TI_UID] != 0 && info[TI_UID] != 65534)) return 0;
            name = (char *)(info + 8);
            base = name;
            while (*name) { if (*name == '/') base = name + 1; ++name; }
            return !ustrcmp(base, "c4exporter");
        }
        ++i;
    }
    return 0;
}
// the number in pid file PATH, if root wrote it: a file, not a link,
// root's and no one else's to write (as sh judges /tmp/c4ix-desktop); else 0
static int pidin(char *path) {
    char buf[32];
    int fd, n;
    long st[ST_WORDS];
    if ((fd = uopen(path, O_RD | O_NOFOLLOW)) < 0) return 0;
    if (ufstat(fd, st, ST_WORDS) < 0 || st[ST_TYPE] != 2 ||
        st[ST_UID] != 0 || (st[ST_MODE] & 18)) { uclose(fd); return 0; }
    n = uread(fd, buf, 31);
    uclose(fd);
    if (n <= 0) return 0;
    buf[n] = 0;
    return uatoi(buf);
}
// the pid files gone: the old one only if root's (someone else's is left be)
static void unpid() {
    uunlink(PIDF);
    if (pidin(OLDPIDF)) uunlink(OLDPIDF);
}
static int running() {
    int pid;
    if ((pid = pidin(PIDF)) && alive(pid)) return pid;
    if ((pid = pidin(OLDPIDF)) && alive(pid)) return pid;
    return 0;
}
// /var/run, made if none: 1 if it is a folder of root's only root writes
static int rundir() {
    long st[ST_WORDS];
    umkdir("/var");
    umkdir2(RUNDIR, 493 | UMODE_GIVEN);
    return ulstat2(RUNDIR, st, ST_WORDS) == 0 && st[ST_TYPE] == 1 &&
           st[ST_UID] == 0 && !(st[ST_MODE] & 18);
}
// a copy serving in the background, its id in the pid file: the id, or 0
static int start(int port) {
    char *av[4], pt[12];
    int pid, fd;
    // the pid file is root's folder's, or none started: one that could not
    // be stopped
    if (!rundir()) { ufprintf(STDERR, "%s: %s is not a folder only root writes\n", me, RUNDIR); return 0; }
    av[0] = "c4exporter"; av[1] = "-f"; av[2] = "-p"; av[3] = uitoa(port, pt);
    if ((pid = spawn(BIN, 4, av)) < 0) { ufprintf(STDERR, "%s: cannot start %s\n", me, BIN); return 0; }
    // written afresh: never through a link, nor into a file left there (an
    // old boot's is unlinked first, then O_EXCL)
    uunlink(PIDF);
    if ((fd = uopen3(PIDF, O_WR | O_CREATE | C4X_O_EXCL | O_NOFOLLOW, 420 | UMODE_GIVEN)) >= 0) {
        uitoa(pid, pt);
        write(fd, pt, ustrlen(pt));
        write(fd, "\n", 1);
        uclose(fd);
    }
    return pid;
}
static int stop() {
    int pid, k;
    if (!(pid = running())) { unpid(); return 0; }
    ukill(pid, SIGTERM);
    k = 0;
    while (k < 100 && alive(pid)) { umsleep(50); ++k; }
    if (alive(pid)) ukill(pid, SIGKILL);
    unpid();
    uprintf("%s: stopped (task %d)\n", me, pid);
    return 1;
}

// the boot script's line into LINE ("" if none): 1 if it has one
static int rc_line(char *line) {
    char buf[4096], *p, *q;
    line[0] = 0;
    if (uslurp(RC, buf, 4096) <= 0) return 0;
    p = buf;
    while (*p) {
        q = p;
        while (*q && *q != '\n') ++q;
        if (ustarts(p, "c4exporter ")) {
            if (q - p < 200) { memcpy(line, p, q - p); line[q - p] = 0; }
            return 1;
        }
        p = *q ? q + 1 : q;
    }
    return 0;
}
// the boot script with its c4exporter line taken out, and LINE put in if
// not 0; one left with nothing but comments removed (sshd.c's way)
static int rc_write(char *line) {
    char buf[4096], out[4400], *p, *q, *o;
    int fd, len, other;
    if (!line && !exists(RC)) return 0;
    if ((len = uslurp(RC, buf, 4096)) < 0) { buf[0] = 0; len = 0; }
    if (len == 0)
        ustrcpy(buf, "# /etc/rc: the boot script. sh runs it at every boot, once the system's\n"
                     "# files are there (persist.c, init.c). sshd on and c4exporter on add\n"
                     "# their lines, off takes them out (docs/c4ix-ssh.md, docs/c4ix-metrics.md).\n");
    o = out;
    other = 0;
    p = buf;
    while (*p) {
        q = p;
        while (*q && *q != '\n') ++q;
        if (!ustarts(p, "c4exporter ")) {
            memcpy(o, p, q - p);
            o = o + (q - p);
            *o++ = '\n';
            if (q > p && *p != '#') ++other;
        }
        p = *q ? q + 1 : q;
    }
    if (line) { o = ustpcpy(o, line); *o++ = '\n'; ++other; }
    *o = 0;
    if (!other && uunlink(RC) == 0) return 0;
    if ((fd = uopen(RC, O_WR | O_CREATE | O_TRUNCATE)) < 0) { ufprintf(STDERR, "%s: cannot write %s\n", me, RC); return 0 - 1; }
    write(fd, out, o - out);
    uclose(fd);
    return 0;
}
// the changes saved where this machine keeps them (sync: persist save), and
// said so if nowhere. A system on its own disk (--root, an install: / in
// /proc/mounts) has no persist to save with, and needs none: what is
// written there is kept as it is written (sshd.c's keep)
static void keep() {
    char *av[2], buf[512], *p;
    int pid;
    av[0] = "sync";
    av[1] = 0;
    if ((pid = spawn("/bin/sync", 1, av)) >= 0 && uwait(pid) == 0) return;
    if ((pid = uslurp("/proc/mounts", buf, 511)) > 0) {
        buf[pid] = 0;
        p = buf;
        while (*p) {
            while (*p && *p != ' ' && *p != '\n') ++p;
            if (ustarts(p, " / ")) { uprintf("%s: kept on this machine's disk, which / is\n", me); return; }
            while (*p && *p != '\n') ++p;
            if (*p) ++p;
        }
    }
    uprintf("%s: NOTE: this machine keeps nothing from one boot to the next (no drive for persist, and / is\n", me);
    uprintf("  not on a disk): the boot script's line lasts until it stops\n");
}

static int status() {
    char line[256];
    int on, pid;
    on = rc_line(line);
    pid = running();
    if (on) uprintf("%s: on at boot (%s)\n", me, line); else uprintf("%s: off at boot\n", me);
    if (pid) uprintf("%s: running, task %d\n", me, pid); else uprintf("%s: not running\n", me);
    return 0;
}

int main(int argc, char **argv) {
    int k, port, mode, fd, pid;
    char line[64], pt[12];
    port = PORT;
    mode = 0;
    if (argc == 1 || (argc == 2 && !ustrcmp(argv[1], "status"))) return status();
    k = 1;
    if (!ustrcmp(argv[1], "on")) mode = 'o';
    else if (!ustrcmp(argv[1], "off")) mode = 'x';
    else if (!ustrcmp(argv[1], "-d")) mode = 'd';
    else if (!ustrcmp(argv[1], "-f")) mode = 'f';
    else if (!ustrcmp(argv[1], "-1")) mode = '1';
    else return usage();
    k = 2;
    while (k < argc) {
        if (!ustrcmp(argv[k], "-p") && k + 1 < argc) { port = uatoi(argv[k + 1]); k = k + 2; }
        else return usage();
    }
    if (port <= 0 || port > 65535) return usage();
    if (mode == '1') {
        if (!(ob = (char *)malloc(OBMAX))) { ufprintf(STDERR, "%s: no memory\n", me); return 1; }
        k = metrics();
        write(STDOUT, ob, k);
        return 0;
    }
    if (mode == 'f') {
        if (!(ob = (char *)malloc(OBMAX))) { ufprintf(STDERR, "%s: no memory\n", me); return 1; }
        if ((fd = listenon(port)) < 0) return 1;
        // what it reads is anyone's (/proc, statfs, the network's numbers):
        // root no more once it has its port (plan-nonroot.md NR1)
        if (!ugeteuid() && udropto("nobody") < 0) { ufprintf(STDERR, "%s: cannot stop being root\n", me); return 1; }
        return serve_forever(fd);
    }
    if (mode == 'd') {
        if ((pid = running())) { ufprintf(STDERR, "%s: already running, task %d\n", me, pid); return 0; }
        if (!(pid = start(port))) return 1;
        ufprintf(STDERR, "%s: serving /metrics on TCP port %d, task %d\n", me, port, pid);
        return 0;
    }
    if (mode == 'x') {
        k = stop();
        if (rc_line(line)) { rc_write(0); keep(); uprintf("%s: off; not started at boot\n", me); }
        else if (!k) uprintf("%s: was off\n", me);
        return 0;
    }
    // on: the boot script's line, and the server started now
    ustrcpy(line, "c4exporter -d");
    if (port != PORT) { ustrcat(line, " -p "); ustrcat(line, uitoa(port, pt)); }
    if (rc_write(line) < 0) return 1;
    stop();
    if (!(pid = start(port))) return 1;
    // a server that could not listen has ended by now
    umsleep(300);
    if (!alive(pid)) { ufprintf(STDERR, "%s: the server stopped at once (port %d taken? no network?)\n", me, port); return 1; }
    keep();
    uprintf("%s: on: /metrics on TCP port %d (task %d), and at every boot\n", me, port, pid);
    return 0;
}
