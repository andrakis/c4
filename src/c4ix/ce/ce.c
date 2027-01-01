// C4IX userland: ce -- the code engine on this machine (docs/codeengine.md,
// "ce"): its tree in /var/ce, and its two servers, cedb and an httpd that
// passes /api/ to ceapi.
//
//   ce                    whether it is on and running, and the store's builds
//   ce init               /var/ce's directories, ce.conf, an empty store, and
//                         /var/www/ce a link to /var/ce/www (the page)
//   ce on [--disk hdN] [-p PORT] [--roles R,...] [--cedb HOST:PORT]
//                         ce start now and at every boot: /etc/rc's line
//                         "ce start", in place of cedb's and httpd's own
//                         (httpd's is put back by ce off; ce on stops every
//                         task named httpd, one started by hand on another
//                         port too). --disk: the
//                         store is that disk's, mounted at /var/ce/db.
//                         --roles: what this machine runs of db (cedb and
//                         the store), api (ceapi, httpd's /api/) and web (the
//                         page, httpd's /var/www); all three if not given.
//                         --cedb: the cedb ceapi asks (127.0.0.1:7070), which
//                         a machine without db needs
//   ce off                stopped, and not at boot
//   ce start              (the boot's) the disk mounted, cedb, and
//                         httpd -A /api/=pipe:/bin/c4sp,/var/ce/lib/api.lisp
//                         serving /var/www on PORT (80)
//   ce stop               both stopped
//   ce import ARGS        ceimport --db /var/ce/db ARGS (the store's disk
//                         mounted first): a build's images into the store,
//                         --images DIR --id N [--src TREE] [--skip-games | --games] ...
//                         (cedb sees it at its next request)
//   ce on ... [--backend ces1|pg] [--pg HOST:PORT]
//                         what cedb answers from: the store (ces1), or the
//                         builds cedb load put in PostgreSQL (pg; plan-cepg)
//   ce pg                 PostgreSQL's state here
//   ce pg init            this machine's PostgreSQL made ready for the code
//                         engine (the postgres package's /usr/pgsql): a user
//                         postgres, its data in /var/ce/pg, listening on
//                         127.0.0.1 only, a role cedb and a database ce; left
//                         as it was found, running or not
//   ce pg start | stop    PostgreSQL started or stopped now
//   ce pg load [N...]     the store's builds (all of them, or N...) copied
//                         into PostgreSQL (cedb load); one there is refused
// With backend pg and PostgreSQL on this machine, ce start starts it first
// and ce stop stops it too; with ces1 nothing starts it.
//
// /var/ce/ce.conf, "key = value" lines: port (httpd's, 80), cache (cedb's
// block cache in KB, 4096), disk (hdN, or empty: the store is /var/ce/db
// on /'s own), httpd (the line ce on took out of /etc/rc), roles (db,api,web),
// cedb (HOST:PORT, or empty: this machine's), backend (ces1 or pg), pg
// (PostgreSQL's HOST:PORT, 127.0.0.1:5432).

#include "c4ix_user.h"

enum { SIGTERM = 15, SIGKILL = 9, CONF = 1024 };

static char *me = "ce";
static char *RC = "/etc/rc";
static char *CONFF = "/var/ce/ce.conf";
static char *DB = "/var/ce/db";
static char *CEDB_PID = "/tmp/cedb.pid";
static char *HTTPD_PID = "/tmp/ce-httpd.pid";
static char *API = "/api/=pipe:/bin/c4sp,/var/ce/lib/api.lisp";

static char c_port[16], c_cache[16], c_disk[16], c_httpd[256], c_roles[32], c_cedb[64], cedb_kv[80], c_backend[8], c_pg[64];
static char *PGDATA = "/var/ce/pg", *PGLOG = "/var/log/postgres", *PGBIN = "/usr/pgsql/bin";

static int usage() {
    ufprintf(STDERR, "usage: ce                  whether it is on, and the store's builds\n");
    ufprintf(STDERR, "       ce init             /var/ce, ce.conf, an empty store, /var/www/ce\n");
    ufprintf(STDERR, "       ce on [--disk hdN] [-p PORT] [--roles db,api,web] [--cedb HOST:PORT]   started now and at every boot\n");
    ufprintf(STDERR, "       ce off              stopped, and not at boot\n");
    ufprintf(STDERR, "       ce start | stop     now only\n");
    ufprintf(STDERR, "       ce import --images DIR --id N [--src TREE] [--skip-games | --games] ...   a build into the store (ceimport)\n");
    ufprintf(STDERR, "       ce on ... [--backend ces1|pg] [--pg HOST:PORT]   cedb from the store, or from PostgreSQL\n");
    ufprintf(STDERR, "       ce pg [init | start | stop | load [N...]]   PostgreSQL for the code engine (plan-cepg)\n");
    return 2;
}

static int kind(char *path) {          // 1 a directory, 2 a file, 0 nothing
    long st[4];
    return ustat(path, st) == 0 ? st[0] : 0;
}
static int write_file(char *path, char *s, int n) {
    int fd;
    if ((fd = uopen(path, O_WR | O_CREATE | O_TRUNCATE)) < 0) { ufprintf(STDERR, "%s: cannot write %s\n", me, path); return -1; }
    if (n && write(fd, s, n) != n) { uclose(fd); return -1; }
    return uclose(fd);
}

// ---- ce.conf ----
static void conf_read() {
    char buf[CONF], *p, *q, *k, *v, *d;
    int n;
    ustrcpy(c_port, "80"); ustrcpy(c_cache, "4096"); c_disk[0] = 0; c_httpd[0] = 0;
    ustrcpy(c_roles, "db,api,web"); c_cedb[0] = 0;
    ustrcpy(c_backend, "ces1"); ustrcpy(c_pg, "127.0.0.1:5432");
    if ((n = uslurp(CONFF, buf, CONF - 1)) <= 0) return;
    buf[n] = 0;
    p = buf;
    while (*p) {
        q = p; while (*q && *q != '\n') ++q;
        if (*q) *q++ = 0;
        if (*p != '#') {
            k = p; while (*p && *p != ' ' && *p != '=') ++p;
            v = p; while (*v == ' ' || *v == '=') ++v;
            *p = 0;
            d = 0;
            if (!ustrcmp(k, "port")) d = c_port;
            else if (!ustrcmp(k, "cache")) d = c_cache;
            else if (!ustrcmp(k, "disk")) d = c_disk;
            else if (!ustrcmp(k, "httpd")) { if (ustrlen(v) < 256) ustrcpy(c_httpd, v); }
            else if (!ustrcmp(k, "roles")) { if (ustrlen(v) < 32) ustrcpy(c_roles, v); }
            else if (!ustrcmp(k, "cedb")) { if (ustrlen(v) < 64) ustrcpy(c_cedb, v); }
            else if (!ustrcmp(k, "backend")) { if (!ustrcmp(v, "ces1") || !ustrcmp(v, "pg")) ustrcpy(c_backend, v); }
            else if (!ustrcmp(k, "pg")) { if (*v && ustrlen(v) < 64) ustrcpy(c_pg, v); }
            if (d && ustrlen(v) < 16) ustrcpy(d, v);
        }
        p = q;
    }
}
static int conf_write() {
    char buf[CONF], *o;
    o = ustpcpy(buf, "# /var/ce/ce.conf: the code engine on this machine (docs/codeengine.md, \"ce\").\n"
                     "# port: httpd's; cache: cedb's block cache, KB; disk: the store's disk (hdN), or none;\n"
                     "# httpd: /etc/rc's line for httpd before ce on, which ce off puts back;\n"
                     "# roles: of db, api and web, what this machine runs; cedb: the cedb ceapi asks (HOST:PORT), or this one;\n"
                     "# backend: what cedb answers from, ces1 (the store) or pg (PostgreSQL at pg, HOST:PORT)\n");
    o = ustpcpy(o, "port = "); o = ustpcpy(o, c_port);
    o = ustpcpy(o, "\ncache = "); o = ustpcpy(o, c_cache);
    o = ustpcpy(o, "\ndisk = "); o = ustpcpy(o, c_disk);
    o = ustpcpy(o, "\nhttpd = "); o = ustpcpy(o, c_httpd);
    o = ustpcpy(o, "\nroles = "); o = ustpcpy(o, c_roles);
    o = ustpcpy(o, "\ncedb = "); o = ustpcpy(o, c_cedb);
    o = ustpcpy(o, "\nbackend = "); o = ustpcpy(o, c_backend);
    o = ustpcpy(o, "\npg = "); o = ustpcpy(o, c_pg);
    o = ustpcpy(o, "\n");
    return write_file(CONFF, buf, o - buf);
}

// ---- init ----
static int dir(char *path) {
    if (kind(path) == 1) return 0;
    if (umkdir(path) < 0) { ufprintf(STDERR, "%s: cannot make %s\n", me, path); return -1; }
    return 0;
}
static int init(int say) {
    char t[256];
    int n;
    if (dir("/var/ce") < 0 || dir(DB) < 0 || dir("/var/ce/www") < 0 || dir("/var/ce/lib") < 0 || dir("/var/www") < 0) return -1;
    if (kind(CONFF) != 2) { conf_read(); if (conf_write() < 0) return -1; if (say) uprintf("%s: wrote %s\n", me, CONFF); }
    if (kind("/var/ce/db/MANIFEST") != 2) {
        if (write_file("/var/ce/db/MANIFEST", "CES1\n", 5) < 0) return -1;
        if (say) uprintf("%s: an empty store in %s (import a build: docs/codeengine.md)\n", me, DB);
    }
    n = ureadlink("/var/www/ce", t, 255);
    if (n < 0 && kind("/var/www/ce") == 0) {
        if (usymlink("/var/ce/www", "/var/www/ce") < 0) { ufprintf(STDERR, "%s: cannot link /var/www/ce to /var/ce/www\n", me); return -1; }
        if (say) uprintf("%s: /var/www/ce is /var/ce/www, the page\n", me);
    }
    if (kind("/var/ce/lib/api.lisp") != 2) ufprintf(STDERR, "%s: NOTE: no /var/ce/lib/api.lisp: /api/ will answer 502 (the ce component installs it)\n", me);
    return 0;
}

// ---- the servers ----
static int alive(int pid, char *name) {
    long info_[TASKINFO_WORDS];
    int i;
    char *nm;
    i = 0;
    while (utaskinfo(i, info_)) {
        if (info_[0] == pid) {
            if (info_[2] == TS_ZOMBIE) return 0;
            nm = (char *)(info_ + 8);
            while (*nm) { if (ustarts(nm, name)) return 1; ++nm; }
            return 0;
        }
        ++i;
    }
    return 0;
}
static int pidof(char *file, char *name) {
    char buf[32];
    int pid;
    if (uslurp(file, buf, 31) <= 0) return 0;
    buf[31] = 0;
    pid = uatoi(buf);
    return pid > 0 && alive(pid, name) ? pid : 0;
}
static int kill_(char *file, char *name) {
    int pid, k;
    if (!(pid = pidof(file, name))) { uunlink(file); return 0; }
    ukill(pid, SIGTERM);
    k = 0;
    while (k < 100 && alive(pid, name)) { umsleep(50); ++k; }
    if (alive(pid, name)) ukill(pid, SIGKILL);
    uunlink(file);
    uprintf("%s: stopped %s (task %d)\n", me, name, pid);
    return 1;
}
// every task called NAME (the system's httpd, which keeps no pid file):
// every one, an httpd started by hand on another port too
static void kill_named(char *name) {
    long info_[TASKINFO_WORDS];
    int i, n, k, pids[64];
    char *nm, *b;
    i = 0; n = 0; k = ustrlen(name);
    while (utaskinfo(i, info_) && n < 64) {
        // its name's last part, NAME, alone or before its arguments
        nm = (char *)(info_ + 8); b = nm;
        while (*nm && *nm != ' ') { if (*nm == '/') b = nm + 1; ++nm; }
        if (info_[2] != TS_ZOMBIE && info_[0] != getpid() && ustarts(b, name) && (b[k] == 0 || b[k] == ' ')) pids[n++] = info_[0];
        ++i;
    }
    i = 0;
    while (i < n) {
        ukill(pids[i], SIGTERM);
        uprintf("%s: stopped %s (task %d), which /etc/rc started\n", me, name, pids[i]);
        ++i;
    }
    if (n) umsleep(500);
}
static int mounted() {
    char buf[1024], *p;
    int n;
    if ((n = uslurp("/proc/mounts", buf, 1023)) <= 0) return 0;
    buf[n] = 0;
    p = buf;
    while (*p) {
        while (*p && *p != ' ' && *p != '\n') ++p;
        if (ustarts(p, " /var/ce/db ") || ustarts(p, " /var/ce/db\n")) return 1;
        while (*p && *p != '\n') ++p;
        if (*p) ++p;
    }
    return 0;
}
static int run(char *path, int argc, char **av) {
    int pid;
    if ((pid = spawn(path, argc, av)) < 0) { ufprintf(STDERR, "%s: cannot start %s\n", me, path); return -1; }
    return uwait(pid);
}
// whether ROLE is among ce.conf's roles (a word of the comma-separated list)
static int role(char *r) {
    char *p;
    int n;
    n = ustrlen(r);
    p = c_roles;
    while (*p) {
        if (ustarts(p, r) && (p[n] == 0 || p[n] == ',')) return 1;
        while (*p && *p != ',') ++p;
        if (*p) ++p;
    }
    return 0;
}
// roles R: each one of db, api and web, at least one
static int roles_ok(char *r) {
    char *p, *q;
    int n;
    if (!*r || ustrlen(r) >= 32) return 0;
    p = r;
    while (*p) {
        q = p; while (*q && *q != ',') ++q;
        n = q - p;
        if (!((n == 2 && ustarts(p, "db")) || (n == 3 && (ustarts(p, "api") || ustarts(p, "web"))))) return 0;
        p = *q ? q + 1 : q;
    }
    return 1;
}
// what httpd's children (ceapi) are handed: CEDB=ce.conf's cedb, in place of any
static void cedb_env() {
    char **e, **n;
    int k, c;
    if (!c_cedb[0]) return;
    ustrcpy(cedb_kv, "CEDB="); ustrcat(cedb_kv, c_cedb);
    e = uenviron(); c = 0;
    if (e) while (e[c]) ++c;
    n = (char **)malloc((c + 2) * sizeof(char *));
    k = 0; c = 0;
    if (e) while (e[k]) { if (!ustarts(e[k], "CEDB=")) n[c++] = e[k]; ++k; }
    n[c++] = cedb_kv; n[c] = 0;
    uenviron_set(n);
}
// ---- PostgreSQL (plan-cepg): this machine's, for cedb -b pg ----
// its commands run as the user postgres, in ash with the stack PostgreSQL wants
// (it will not run as root, and its programs need 4 MB of stack)
static int pg_local() { return ustarts(c_pg, "127.0.0.1:") || ustarts(c_pg, "localhost:"); }
static char *pg_portof() { char *p; p = c_pg; while (*p && *p != ':') ++p; return *p ? p + 1 : "5432"; }
static char pgcmd[1200];
static int pg_su(char *cmd) {
    char *av[7];
    ustrcpy(pgcmd, "ulimit -s 4096; export PATH="); ustrcat(pgcmd, PGBIN); ustrcat(pgcmd, ":$PATH; ");
    if (ustrlen(pgcmd) + ustrlen(cmd) >= 1200) return -1;
    ustrcat(pgcmd, cmd);
    av[0] = "su"; av[1] = "-s"; av[2] = "/bin/ash"; av[3] = "-c"; av[4] = pgcmd; av[5] = "postgres"; av[6] = 0;
    return run("/bin/su", 6, av);
}
// the server's task, from its pid file: or 0
static int pg_running() {
    char buf[64], p[128];
    int pid;
    ustrcpy(p, PGDATA); ustrcat(p, "/postmaster.pid");
    if (uslurp(p, buf, 63) <= 0) return 0;
    buf[63] = 0;
    pid = uatoi(buf);
    return pid > 0 && alive(pid, "postgres") ? pid : 0;
}
static int pg_ready() { char p[128]; ustrcpy(p, PGDATA); ustrcat(p, "/PG_VERSION"); return kind(p) == 2; }
static int pwent(char *name, int *uid, int *gid);
static int pg_start() {
    char c[300];
    int pid, uid, gid;
    if ((pid = pg_running())) return 0;
    if (!pg_ready()) { ufprintf(STDERR, "%s: no PostgreSQL in %s (ce pg init)\n", me, PGDATA); return -1; }
    // its log's directory, made again: /var/log is in RAM, gone at every boot
    if (kind(PGLOG) != 1) {
        if (dir("/var/log") < 0 || dir(PGLOG) < 0 || pwent("postgres", &uid, &gid) < 0 || uchown(PGLOG, uid, gid, 0) < 0) {
            ufprintf(STDERR, "%s: cannot make %s for postgres\n", me, PGLOG); return -1;
        }
    }
    ustrcpy(c, "pg_ctl -D "); ustrcat(c, PGDATA); ustrcat(c, " -l "); ustrcat(c, PGLOG); ustrcat(c, "/pg.log -w -t 900 start > /dev/null");
    if (pg_su(c) != 0 || !(pid = pg_running())) { ufprintf(STDERR, "%s: PostgreSQL did not start (%s/pg.log says why)\n", me, PGLOG); return -1; }
    uprintf("%s: PostgreSQL started (task %d, %s)\n", me, pid, c_pg);
    return 0;
}
static int pg_stop() {
    char c[200];
    int pid, k;
    if (!(pid = pg_running())) return 0;
    ustrcpy(c, "pg_ctl -D "); ustrcat(c, PGDATA); ustrcat(c, " -w -t 600 -m fast stop > /dev/null 2>&1");
    pg_su(c);
    // its end waited for here, a minute at most: pg_ctl's own wait has been seen to give up at
    // once under compat32 ("server does not shut down"), the server stopping a moment after
    k = 0;
    while (pg_running() && k < 600) { umsleep(100); ++k; }
    if (pg_running()) { ufprintf(STDERR, "%s: PostgreSQL did not stop (task %d)\n", me, pid); return -1; }
    uprintf("%s: stopped PostgreSQL (task %d)\n", me, pid);
    return 1;
}
// user NAME's uid and gid from /etc/passwd: 0, or -1 if it has none
static int pwent(char *name, int *uid, int *gid) {
    char buf[4096], *p, *f;
    int n, k;
    if ((n = uslurp("/etc/passwd", buf, 4095)) <= 0) return -1;
    buf[n] = 0;
    k = ustrlen(name);
    p = buf;
    while (*p) {
        if (ustarts(p, name) && p[k] == ':') {
            f = p + k + 1;
            while (*f && *f != ':') ++f;           // the password field
            if (*f) ++f;
            *uid = uatoi(f);
            while (*f && *f != ':') ++f;
            if (*f) ++f;
            *gid = uatoi(f);
            return 0;
        }
        while (*p && *p != '\n') ++p;
        if (*p) ++p;
    }
    return -1;
}
// SQL as postgres into the server: its one value of output (OUT, MAX), and its status
static int pg_sql(char *sql, char *out, int max) {
    char c[900], o[128];
    int n;
    ustrcpy(o, PGDATA); ustrcat(o, "/ce-sql.out");
    ustrcpy(c, "psql -h 127.0.0.1 -p "); ustrcat(c, pg_portof()); ustrcat(c, " -U postgres -d postgres -X -q -At -c \"");
    if (ustrlen(c) + ustrlen(sql) + ustrlen(o) + 16 >= 900) return -1;
    ustrcat(c, sql); ustrcat(c, "\" > "); ustrcat(c, o); ustrcat(c, " 2>&1");
    n = pg_su(c);
    out[0] = 0;
    if (out && max > 0) {
        if ((max = uslurp(o, out, max - 1)) < 0) max = 0;
        out[max] = 0;
        while (max > 0 && (out[max - 1] == 10 || out[max - 1] == 13)) out[--max] = 0;
    }
    uunlink(o);
    return n;
}
static int pg_init() {
    char *av[14], conf[128], *buf, *o, ans[256];
    int uid, gid, n, was; long st[4];
    if (ugeteuid()) { ufprintf(STDERR, "%s: ce pg init is root's\n", me); return 1; }
    if (!pg_local()) { ufprintf(STDERR, "%s: ce.conf's pg is %s, another machine's: ce pg init makes this one's (pg = 127.0.0.1:PORT)\n", me, c_pg); return 1; }
    ustrcpy(conf, PGBIN); ustrcat(conf, "/initdb");
    if (kind(conf) != 2) { ufprintf(STDERR, "%s: no PostgreSQL here (%s): pkg install postgres\n", me, conf); return 1; }
    if (kind("/bin/su") != 2 || kind("/bin/ash") != 2) { ufprintf(STDERR, "%s: PostgreSQL's commands need su and ash: pkg install busybox\n", me); return 1; }
    // the user it runs as: no password, no shell
    if (pwent("postgres", &uid, &gid) < 0) {
        if (kind("/bin/adduser") != 2) { ufprintf(STDERR, "%s: no user postgres, and no adduser to make one: pkg install busybox\n", me); return 1; }
        av[0] = "addgroup"; av[1] = "-g"; av[2] = "70"; av[3] = "postgres"; av[4] = 0;
        run("/bin/addgroup", 4, av);
        av[0] = "adduser"; av[1] = "-D"; av[2] = "-H"; av[3] = "-h"; av[4] = PGDATA; av[5] = "-s"; av[6] = "/bin/false";
        av[7] = "-G"; av[8] = "postgres"; av[9] = "-u"; av[10] = "70"; av[11] = "postgres"; av[12] = 0;
        if (run("/bin/adduser", 12, av) != 0 || pwent("postgres", &uid, &gid) < 0) { ufprintf(STDERR, "%s: cannot add the user postgres\n", me); return 1; }
        uprintf("%s: added the user postgres (uid %d), with no password and no shell\n", me, uid);
    }
    // its directories: the data its own (700), the log beside the system's
    if (dir("/var/ce") < 0 || dir(PGDATA) < 0 || dir("/var/log") < 0 || dir(PGLOG) < 0) return 1;
    if (uchown(PGDATA, uid, gid, 0) < 0 || uchown(PGLOG, uid, gid, 0) < 0 || uchmod(PGDATA, 448) < 0) { ufprintf(STDERR, "%s: cannot give %s to postgres\n", me, PGDATA); return 1; }
    if (!pg_ready()) {
        uprintf("%s: initdb %s (a minute or two)\n", me, PGDATA);
        ustrcpy(ans, "initdb -D "); ustrcat(ans, PGDATA);
        ustrcat(ans, " -U postgres --no-locale -E UTF8 --no-instructions -c shared_buffers=16MB -c max_connections=12 > ");
        ustrcat(ans, PGLOG); ustrcat(ans, "/initdb.out 2>&1");
        if (pg_su(ans) != 0 || !pg_ready()) { ufprintf(STDERR, "%s: initdb failed (%s/initdb.out says why)\n", me, PGLOG); return 1; }
        // 127.0.0.1 only, no Unix sockets (C4IX has none), the port of ce.conf's pg
        ustrcpy(conf, PGDATA); ustrcat(conf, "/postgresql.conf");
        if (ustat(conf, st) < 0 || !(buf = (char *)malloc(st[1] + 200))) { ufprintf(STDERR, "%s: cannot read %s\n", me, conf); return 1; }
        n = uslurp(conf, buf, st[1]);
        if (n < 0) n = 0;
        o = buf + n;
        o = ustpcpy(o, "# ce pg init (the code engine, docs/codeengine.md)\nlisten_addresses = '127.0.0.1'\nunix_socket_directories = ''\nport = ");
        o = ustpcpy(o, pg_portof()); o = ustpcpy(o, "\n");
        n = write_file(conf, buf, o - buf);
        free(buf);
        if (n < 0) return 1;
    }
    was = pg_running();
    if (pg_start() < 0) return 1;
    // the code engine's role and database, unless there
    if (pg_sql("SELECT count(*) FROM pg_roles WHERE rolname = 'cedb'", ans, 256) != 0) { ufprintf(STDERR, "%s: psql: %s\n", me, ans); if (!was) pg_stop(); return 1; }
    if (ustrcmp(ans, "1") && (pg_sql("CREATE ROLE cedb LOGIN", ans, 256) != 0 || *ans)) { ufprintf(STDERR, "%s: CREATE ROLE: %s\n", me, ans); if (!was) pg_stop(); return 1; }
    pg_sql("SELECT count(*) FROM pg_database WHERE datname = 'ce'", ans, 256);
    if (ustrcmp(ans, "1") && (pg_sql("CREATE DATABASE ce OWNER cedb ENCODING 'SQL_ASCII' TEMPLATE template0 LC_COLLATE 'C' LC_CTYPE 'C'", ans, 256) != 0 || *ans)) {
        ufprintf(STDERR, "%s: CREATE DATABASE: %s\n", me, ans); if (!was) pg_stop(); return 1;
    }
    if (!was) pg_stop();
    uprintf("%s: PostgreSQL ready in %s for the code engine (role cedb, database ce, %s)%s\n", me, PGDATA, c_pg, was ? ", still running" : ", stopped");
    uprintf("%s: next: ce pg load (the store's builds into it), then ce on --backend pg\n", me);
    return 0;
}
// the store's builds (or IDS) into PostgreSQL, each with cedb load
static int pg_load(int argc, char **argv) {
    char buf[4096], *p, *q, *av[10], id[16];
    int n, k, bad, any;
    if (c_disk[0] && !mounted()) {
        dir(DB);
        av[0] = "mount"; av[1] = c_disk; av[2] = DB; av[3] = 0;
        if (run("/bin/mount", 3, av) != 0) { ufprintf(STDERR, "%s: cannot mount %s at %s\n", me, c_disk, DB); return 1; }
    }
    if (pg_local() && !pg_running() && pg_start() < 0) return 1;
    av[0] = "cedb"; av[1] = "load"; av[3] = "-D"; av[4] = DB; av[5] = "-P"; av[6] = c_pg; av[7] = 0;
    bad = 0; any = 0;
    if (argc > 3) {
        k = 3;
        while (k < argc) { av[2] = argv[k]; if (run("/bin/cedb", 7, av) != 0) bad = 1; any = 1; ++k; }
        return bad;
    }
    if ((n = uslurp("/var/ce/db/MANIFEST", buf, 4095)) <= 0) { ufprintf(STDERR, "%s: no store in %s\n", me, DB); return 1; }
    buf[n] = 0;
    p = buf;
    while (*p) {
        if (ustarts(p, "build ")) {
            q = p + 6; k = 0;
            while (*q >= '0' && *q <= '9' && k < 15) id[k++] = *q++;
            id[k] = 0;
            av[2] = id;
            if (k && run("/bin/cedb", 7, av) != 0) bad = 1;
            any = 1;
        }
        while (*p && *p != '\n') ++p;
        if (*p) ++p;
    }
    if (!any) uprintf("%s: the store has no builds\n", me);
    return bad;
}
static int pg_main(int argc, char **argv) {
    int pid;
    if (argc == 2) {
        pid = pg_running();
        uprintf("%s: cedb answers from %s; PostgreSQL at %s", me, !ustrcmp(c_backend, "pg") ? "PostgreSQL" : "the store (ces1)", c_pg);
        if (pg_local()) uprintf(", %s", !pg_ready() ? "not made here (ce pg init)" : pid ? "running" : "stopped");
        if (pid) uprintf(" (task %d)", pid);
        uprintf("\n");
        return 0;
    }
    if (!ustrcmp(argv[2], "init") && argc == 3) return pg_init();
    if (!ustrcmp(argv[2], "load")) return pg_load(argc, argv);
    if (ugeteuid()) { ufprintf(STDERR, "%s: ce pg %s is root's\n", me, argv[2]); return 1; }
    if (!pg_local()) { ufprintf(STDERR, "%s: PostgreSQL at %s is another machine's\n", me, c_pg); return 1; }
    if (!ustrcmp(argv[2], "start") && argc == 3) return pg_start() < 0;
    if (!ustrcmp(argv[2], "stop") && argc == 3) { if (!pg_stop()) uprintf("%s: PostgreSQL was not running\n", me); return 0; }
    return usage();
}

static int start() {
    char *av[12], pt[12];
    int pid, fd, k, tries;
    if (role("db") && c_disk[0] && !mounted()) {
        dir(DB);
        av[0] = "mount"; av[1] = c_disk; av[2] = DB; av[3] = 0;
        if (run("/bin/mount", 3, av) != 0) { ufprintf(STDERR, "%s: cannot mount %s at %s\n", me, c_disk, DB); return 1; }
    }
    if (init(0) < 0) return 1;
    // cedb -d says it serves before its task has the port: seen running
    // after, and tried for 8 s, as httpd below (the cedb ce on has just
    // stopped may hold 7070 a moment after it is gone)
    // PostgreSQL's builds: this machine's PostgreSQL started first
    if (role("db") && !ustrcmp(c_backend, "pg") && pg_local() && pg_start() < 0) return 1;
    if (role("db") && !pidof(CEDB_PID, "cedb")) {
        tries = 0;
        while (1) {
            av[0] = "cedb"; av[1] = "-d"; av[2] = "-c"; av[3] = c_cache; k = 4;
            if (!ustrcmp(c_backend, "pg")) { av[k++] = "-b"; av[k++] = "pg"; av[k++] = "-P"; av[k++] = c_pg; }
            av[k] = 0;
            if (run("/bin/cedb", k, av) != 0) return 1;
            umsleep(500);
            if (pidof(CEDB_PID, "cedb")) break;
            if (++tries >= 10) { ufprintf(STDERR, "%s: cedb stopped at once, %d times (port 7070 taken? no store in %s?)\n", me, tries, DB); return 1; }
            umsleep(300);
        }
    }
    if (!role("api") && !role("web")) { uprintf("%s: cedb on port 7070 (roles %s)\n", me, c_roles); return 0; }
    if ((pid = pidof(HTTPD_PID, "httpd"))) { uprintf("%s: httpd already running (task %d)\n", me, pid); return 0; }
    cedb_env();
    av[0] = "httpd"; av[1] = "-q"; av[2] = "-p"; av[3] = c_port; k = 4;
    if (role("api")) { av[k++] = "-A"; av[k++] = API; }
    av[k++] = "/var/www"; av[k] = 0;
    // tried for 8 s: the httpd ce on has just stopped (the one /etc/rc
    // started) may hold its port a moment after it is gone
    tries = 0;
    while (1) {
        if ((pid = spawn("/bin/httpd", k, av)) < 0) { ufprintf(STDERR, "%s: cannot start /bin/httpd\n", me); return 1; }
        if ((fd = uopen(HTTPD_PID, O_WR | O_CREATE | O_TRUNCATE)) >= 0) {
            uitoa(pid, pt);
            write(fd, pt, ustrlen(pt)); write(fd, "\n", 1);
            uclose(fd);
        }
        umsleep(300);
        if (alive(pid, "httpd")) break;
        if (++tries >= 10) { ufprintf(STDERR, "%s: httpd stopped at once, %d times (port %s taken?)\n", me, tries, c_port); return 1; }
        umsleep(500);
    }
    if (role("web") && role("api")) uprintf("%s: the page at http://THIS:%s/ce/, its API at /api/ (httpd task %d)\n", me, c_port, pid);
    else if (role("api")) uprintf("%s: the API at http://THIS:%s/api/ (httpd task %d)\n", me, c_port, pid);
    else uprintf("%s: the page at http://THIS:%s/ce/ (httpd task %d)\n", me, c_port, pid);
    if (role("api")) uprintf("%s: ceapi asks the cedb at %s\n", me, c_cedb[0] ? c_cedb : "127.0.0.1:7070 (this machine's)");
    return 0;
}
// httpd and cedb stopped; WITHPG: with backend pg, this machine's PostgreSQL too
// (ce stop, ce off; ce on, which starts the servers again, leaves it running)
static int stop(int withpg) {
    int a, b, c;
    a = kill_(HTTPD_PID, "httpd");
    b = kill_(CEDB_PID, "cedb");
    c = 0;
    if (withpg && role("db") && !ustrcmp(c_backend, "pg") && pg_local() && pg_stop() > 0) c = 1;
    return a + b + c;
}

// ---- /etc/rc ----
static char *RC_HEAD = "# /etc/rc: the boot script. sh runs it at every boot, once the system's\n"
                       "# files are there (init.c). sshd on, c4exporter on, cedb on and ce on add\n"
                       "# their lines, off takes them out (docs/c4ix-ssh.md, docs/codeengine.md).\n";
// RC whole, in a buffer sized from the file (*LEN its bytes; 0 and LEN 0
// when there is none); -1 (said) when it cannot be read whole
static char *rc_read(int *len) {
    long st[4];
    int n;
    char *b;
    *len = 0;
    if (ustat(RC, st) < 0 || st[0] != 2) return 0;
    if (!(b = (char *)malloc(st[1] + 1))) { ufprintf(STDERR, "%s: no memory for %s (%d bytes)\n", me, RC, st[1]); return (char *)-1; }
    if ((n = uslurp(RC, b, st[1] + 1)) != st[1]) {
        ufprintf(STDERR, "%s: cannot read %s whole (%d of %d bytes); left as it is\n", me, RC, n, st[1]);
        free(b);
        return (char *)-1;
    }
    b[n] = 0;
    *len = n;
    return b;
}
// RC's lines but those starting with "ce " (and with DROP_ALL's 1 "cedb ",
// its 2 "httpd "), and LINE at the end if given; *TOOK gets an httpd line taken out
static int rc_edit(char *line, int drop_all, char *took) {
    char *buf, *out, *p, *q, *o;
    int len, other, gone, r;
    if ((buf = rc_read(&len)) == (char *)-1) return -1;
    p = buf ? buf : RC_HEAD;
    if (!(out = (char *)malloc(ustrlen(p) + (line ? ustrlen(line) : 0) + 4))) {
        ufprintf(STDERR, "%s: no memory to edit %s\n", me, RC);
        if (buf) free(buf);
        return -1;
    }
    o = out; other = 0;
    while (*p) {
        q = p; while (*q && *q != '\n') ++q;
        gone = ustarts(p, "ce ") || ((drop_all & 1) && ustarts(p, "cedb ")) || ((drop_all & 2) && ustarts(p, "httpd "));
        if (gone && took && ustarts(p, "httpd ") && q - p < 255) { memcpy(took, p, q - p); took[q - p] = 0; }
        if (!gone) {
            memcpy(o, p, q - p); o = o + (q - p); *o++ = '\n';
            if (q > p && *p != '#') ++other;
        }
        p = *q ? q + 1 : q;
    }
    if (line) { o = ustpcpy(o, line); *o++ = '\n'; ++other; }
    *o = 0;
    if (!other && uunlink(RC) == 0) r = 0;
    else r = write_file(RC, out, o - out);
    free(out);
    if (buf) free(buf);
    return r;
}
static int rc_on() {
    char *buf, *p;
    int n, on;
    if (!(buf = rc_read(&n)) || buf == (char *)-1) return 0;
    on = 0;
    p = buf;
    while (*p && !on) {
        if (ustarts(p, "ce start")) on = 1;
        while (*p && *p != '\n') ++p;
        if (*p) ++p;
    }
    free(buf);
    return on;
}
static void keep() {
    char *av[2];
    int pid;
    av[0] = "sync"; av[1] = 0;
    if ((pid = spawn("/bin/sync", 1, av)) >= 0) uwait(pid);
}

static int status() {
    char buf[4096], *p;
    int n, b, pid;
    conf_read();
    uprintf("%s: %s at boot; roles %s; httpd on port %s", me, rc_on() ? "on" : "off", c_roles, c_port);
    if (c_disk[0]) uprintf(", the store on %s", c_disk);
    if (c_cedb[0]) uprintf(", ceapi asking the cedb at %s", c_cedb);
    if (!ustrcmp(c_backend, "pg")) uprintf(", cedb answering from PostgreSQL at %s", c_pg);
    uprintf("\n");
    if ((pid = pidof(CEDB_PID, "cedb"))) uprintf("%s: cedb running, task %d\n", me, pid); else uprintf("%s: cedb not running\n", me);
    if ((pid = pidof(HTTPD_PID, "httpd"))) uprintf("%s: httpd running, task %d\n", me, pid); else uprintf("%s: httpd not running (as ce's)\n", me);
    if ((n = uslurp("/var/ce/db/MANIFEST", buf, 4095)) <= 0) { uprintf("%s: no store in %s (ce init makes an empty one)\n", me, DB); return 0; }
    buf[n] = 0;
    b = 0;
    p = buf;
    while (*p) {
        if (ustarts(p, "build ")) ++b;
        while (*p && *p != '\n') ++p;
        if (*p) ++p;
    }
    uprintf("%s: the store in %s holds %d build%s\n", me, DB, b, b == 1 ? "" : "s");
    return 0;
}

// ceimport into the store, its disk mounted first
static int import_(int argc, char **argv) {
    char **av, *mv[4];
    int k;
    if (c_disk[0] && !mounted()) {
        dir(DB);
        mv[0] = "mount"; mv[1] = c_disk; mv[2] = DB; mv[3] = 0;
        if (run("/bin/mount", 3, mv) != 0) { ufprintf(STDERR, "%s: cannot mount %s at %s\n", me, c_disk, DB); return 1; }
    }
    av = (char **)malloc((argc + 2) * sizeof(char *));
    av[0] = "ceimport"; av[1] = "--db"; av[2] = DB;
    k = 2;
    while (k < argc) { av[k + 1] = argv[k]; ++k; }
    av[argc + 1] = 0;
    return run("/bin/ceimport", argc + 1, av) != 0;
}

int main(int argc, char **argv) {
    char took[256];
    int k;
    if (argc == 1 || (argc == 2 && !ustrcmp(argv[1], "status"))) return status();
    conf_read();
    if (!ustrcmp(argv[1], "init")) { if (argc != 2) return usage(); return init(1) < 0; }
    if (!ustrcmp(argv[1], "start")) { if (argc != 2) return usage(); return start(); }
    if (!ustrcmp(argv[1], "stop")) { if (argc != 2) return usage(); if (!stop(1)) uprintf("%s: was not running\n", me); return 0; }
    if (!ustrcmp(argv[1], "import")) return import_(argc, argv);
    if (!ustrcmp(argv[1], "pg")) return pg_main(argc, argv);
    if (!ustrcmp(argv[1], "off")) {
        if (argc != 2) return usage();
        stop(1);
        if (rc_edit(c_httpd[0] ? c_httpd : 0, 0, 0) < 0) return 1;
        if (c_httpd[0]) { uprintf("%s: /etc/rc's httpd line is back: %s (at the next boot)\n", me, c_httpd); c_httpd[0] = 0; conf_write(); }
        keep();
        uprintf("%s: off; not started at boot\n", me);
        return 0;
    }
    if (ustrcmp(argv[1], "on")) return usage();
    k = 2;
    while (k < argc) {
        if (k + 1 >= argc) return usage();
        if (!ustrcmp(argv[k], "--disk") && ustarts(argv[k + 1], "hd") && ustrlen(argv[k + 1]) < 16) ustrcpy(c_disk, argv[k + 1]);
        else if (!ustrcmp(argv[k], "-p") && uatoi(argv[k + 1]) > 0 && uatoi(argv[k + 1]) < 65536 && ustrlen(argv[k + 1]) < 16) ustrcpy(c_port, argv[k + 1]);
        else if (!ustrcmp(argv[k], "--roles") && roles_ok(argv[k + 1])) ustrcpy(c_roles, argv[k + 1]);
        else if (!ustrcmp(argv[k], "--cedb") && ustrlen(argv[k + 1]) < 64) ustrcpy(c_cedb, argv[k + 1]);
        else if (!ustrcmp(argv[k], "--backend") && (!ustrcmp(argv[k + 1], "ces1") || !ustrcmp(argv[k + 1], "pg"))) ustrcpy(c_backend, argv[k + 1]);
        else if (!ustrcmp(argv[k], "--pg") && ustrlen(argv[k + 1]) < 64) ustrcpy(c_pg, argv[k + 1]);
        else return usage();
        k = k + 2;
    }
    if (dir("/var/ce") < 0) return 1;
    took[0] = 0;
    if (!role("db") && !c_cedb[0]) { ufprintf(STDERR, "%s: a machine without the db role needs --cedb HOST:PORT\n", me); return 1; }
    if (rc_edit("ce start", 1 | (role("api") || role("web") ? 2 : 0), took) < 0) return 1;
    if (took[0] && !c_httpd[0]) ustrcpy(c_httpd, took);
    if (conf_write() < 0) return 1;
    // what ran from the lines taken out: the system's httpd (cedb's is ours)
    if (took[0]) kill_named("httpd");
    stop(0);
    if (start()) return 1;
    keep();
    uprintf("%s: on, and at every boot (/etc/rc: ce start)\n", me);
    return 0;
}
