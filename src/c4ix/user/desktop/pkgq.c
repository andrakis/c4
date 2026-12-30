// pkgq.c -- the Packages window's pkg half (plan-pkggui P3; pkggui.c draws).
// docs/c4ix-desktop.md, docs/c4ix-packages.md.
//
// The window knows the packages only from pkg, run in the background with
// its output on a pipe, read as it comes (never waited on):
//   pkg -C -P show       at once: the INDEX copies kept on this machine, and
//                        every installed package (pkg show's @system and
//                        @index lines, then a stanza a package)
//   pkg -P show          then: pkg fetches what is stale (a user's copy older
//                        than a day, root's always), or says it could not
//   pkg -P update        Refresh: fetched now, then -C show again
//   pkg -P files NAME    the Files tab: @files, @file PATH SIZE, @link NEW PATH
// pkg does every check (signatures, serials, what fits this system); this
// file only reads what it says. Nothing here needs root, and nothing here
// changes a package: that is P4's, through doas.

#include "desktop.h"

// ---- a job: pkg in the background ----

static int job_start(struct pq_job *j, char **av, int n) {
    long p[2];
    int s1, s2;
    j->len = 0; j->eof = 0; j->done = 0; j->st = 0 - 1;
    if (!j->buf) { j->cap = 65536; if (!(j->buf = wk_alloc(j->cap))) return 0 - 1; }
    if (upipe(p) < 0) return 0 - 1;
    ucloexec(p[0], 1);
    s1 = udup(1); s2 = udup(2);
    ucloexec(s1, 1); ucloexec(s2, 1);
    udup2(p[1], 1); udup2(p[1], 2); uclose(p[1]);
    j->pid = spawn("/bin/pkg", n, av);
    udup2(s1, 1); udup2(s2, 2); uclose(s1); uclose(s2);
    if (j->pid < 0) { uclose(p[0]); j->fd = 0 - 1; return 0 - 1; }
    j->fd = p[0];
    return 0;
}

// what is waiting read in; 1 once pkg has ended (its status in st), else 0
static int job_poll(struct pq_job *j) {
    int a, n, nc;
    char *nb;
    long st[2];
    if (j->pid <= 0) return j->done;
    while (!j->eof) {
        a = uavail(j->fd);
        if (a == 0) break;
        if (a < 0) { j->eof = 1; break; }
        if (j->len + 4096 >= j->cap) {
            nc = j->cap * 2;
            if (nc > 16777216 || !(nb = wk_alloc(nc))) { j->eof = 1; break; }   // more than any INDEX: the rest not read
            memcpy(nb, j->buf, j->len);
            wk_free(j->buf);
            j->buf = nb; j->cap = nc;
        }
        n = uread(j->fd, j->buf + j->len, j->cap - j->len - 1);
        if (n <= 0) { j->eof = 1; break; }
        j->len = j->len + n;
    }
    j->buf[j->len] = 0;
    if (!j->eof) return 0;
    st[0] = 0; st[1] = 0;
    if (uwaitpid(j->pid, st, UWNOHANG) != j->pid) return 0;
    uclose(j->fd); j->fd = 0 - 1;
    j->pid = 0;
    j->st = st[1] ? 0 - 1 : st[0];
    j->done = 1;
    return 1;
}

// a job given up: pkg told to stop, and reaped
static void job_stop(struct pq_job *j) {
    long st[2];
    if (j->pid > 0) {
        ukill(j->pid, SIGTERM);
        uwaitpid(j->pid, st, 0);
    }
    if (j->fd >= 0) uclose(j->fd);
    j->fd = 0 - 1; j->pid = 0; j->done = 0;
}

// ---- the tables ----

// what the window shows: pkg's last answers (desktop.h, struct pq_state)
struct pq_state *pq;

static char *text;                // the show's output the tables point into
static struct pq_job show_job, upd_job, files_job;
static int show_next;             // after this show: 1 the fetching one

static int jobs_init;
static void init() {
    if (jobs_init) return;
    jobs_init = 1;
    show_job.fd = 0 - 1; upd_job.fd = 0 - 1; files_job.fd = 0 - 1;
    pq = (struct pq_state *)wk_alloc(sizeof(struct pq_state));
    pq->pk = (struct pq_pkg *)wk_alloc(PQ_MAX * sizeof(struct pq_pkg));
    pq->uid = 0 - 1;
}

// ---- reading stanzas ----

// KEY's value in stanza ST into V (VN bytes), continuation lines joined
// with a space; 0 if it has none
int pq_field(char *st, char *key, char *v, int vn) {
    char *p;
    int kn, n;
    v[0] = 0;
    if (!st) return 0;
    kn = ui_len(key);
    p = st;
    while (*p && *p != 10) {
        if (!memcmp(p, key, kn) && p[kn] == ':') {
            p = p + kn + 1;
            if (*p == ' ') ++p;
            n = 0;
            while (1) {
                while (*p && *p != 10) { if (n < vn - 1) v[n++] = *p; ++p; }
                if (*p == 10 && p[1] == ' ') {
                    if (n < vn - 1) v[n++] = ' ';
                    p = p + 2;
                    // " ." alone: a paragraph's end, as Debian's control files have it
                    if (p[0] == '.' && (p[1] == 10 || !p[1])) { ++p; if (n < vn - 1) v[n++] = 10; }
                    continue;
                }
                break;
            }
            v[n] = 0;
            return 1;
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
        // a continuation line is not a key's
        while (*p == ' ') { while (*p && *p != 10) ++p; if (*p) ++p; }
    }
    return 0;
}

static int num(char *s) { int v; v = 0; while (*s >= '0' && *s <= '9') { v = v * 10 + *s - '0'; ++s; } return v; }

// versions, part by part, numbers as numbers, as pkg compares them: <0, 0, >0
int pq_vercmp(char *a, char *b) {
    int x, y;
    while (*a || *b) {
        if (*a >= '0' && *a <= '9' && *b >= '0' && *b <= '9') {
            x = 0; while (*a >= '0' && *a <= '9') { x = x * 10 + *a - '0'; ++a; }
            y = 0; while (*b >= '0' && *b <= '9') { y = y * 10 + *b - '0'; ++b; }
            if (x != y) return x - y;
        } else {
            if (*a != *b) return (*a & 255) - (*b & 255);
            ++a; ++b;
        }
    }
    return 0;
}

// is W one of LIST's space-separated words
int pq_inlist(char *list, char *w) {
    int n;
    n = ui_len(w);
    if (!n) return 0;
    while (*list) {
        while (*list == ' ' || *list == ',') ++list;
        if (!memcmp(list, w, n) && (list[n] == 0 || list[n] == ' ' || list[n] == ',')) return 1;
        while (*list && *list != ' ' && *list != ',') ++list;
    }
    return 0;
}

// the next word of a line at *P into OUT; 0 at its end
static int word(char **pp, char *out, int max) {
    char *p;
    int k;
    p = *pp;
    while (*p == ' ') ++p;
    k = 0;
    while (*p && *p != ' ' && *p != 10) { if (k < max - 1) out[k++] = *p; ++p; }
    out[k] = 0;
    *pp = p;
    return k > 0;
}
// the rest of the line at P into OUT
static void rest(char *p, char *out, int max) {
    int k;
    while (*p == ' ') ++p;
    k = 0;
    while (*p && *p != 10 && k < max - 1) out[k++] = *p++;
    out[k] = 0;
}

static void say(char *line) {
    if (pq->msg[0]) return;                      // the first is the one that matters
    rest(line, pq->msg, PQ_LINE);
}

// one stanza, ST (cut where it ends), into K
static void fill(struct pq_pkg *k, char *st) {
    char v[PQ_LINE];
    int j;
    memset((char *)k, 0, sizeof(struct pq_pkg));
    k->st = st;
    pq_field(st, "name", k->name, 48);
    pq_field(st, "version", k->ver, 40);
    pq_field(st, "arch", k->arch, 8);
    pq_field(st, "group", k->group, 32);
    pq_field(st, "summary", k->summary, 100);
    pq_field(st, "size", v, PQ_LINE); k->size = num(v);
    pq_field(st, "kb", v, PQ_LINE); k->kb = num(v);
    k->repo = 0 - 1;
    if (pq_field(st, "repo", v, PQ_LINE) && !ui_eq(v, "-")) {
        j = 0;
        while (j < pq->nrepo && !ui_eq(pq->repo[j].url, v)) ++j;
        if (j < pq->nrepo) k->repo = j;
    } else k->flags = k->flags | PF_LOCAL;
    if (pq_field(st, "fits", v, PQ_LINE)) {
        if (ui_eq(v, "compat32")) k->flags = k->flags | PF_COMPAT;
        else if (ui_eq(v, "no")) k->flags = k->flags | PF_NOFIT;
    }
    if (pq_field(st, "installed", v, PQ_LINE)) {
        k->flags = k->flags | PF_INST;
        if (ui_eq(v, "disk")) k->flags = k->flags | PF_DISK;
        else {
            ui_ncpy(k->inst, v, 40);
            // a newer one in a repository: an update (only one that fits)
            if (!(k->flags & PF_LOCAL) && !(k->flags & PF_NOFIT) && pq_vercmp(k->ver, k->inst) > 0) k->flags = k->flags | PF_UPD;
        }
    }
    if (pq_field(st, "held", v, PQ_LINE)) k->flags = k->flags | PF_HELD;
    // the system's own, which pkg will not take away
    if (pq_inlist("base kernel lib32 pkg-new pkg-new-second", k->name) || pq_inlist("base-32 base-64 kernel-32 kernel-64 lib32-32", k->name))
        k->flags = k->flags | PF_SYS;
}

// pkg show's output, T, read into the tables (its stanzas cut apart in T,
// which the tables then point into)
static void parse(char *t) {
    char *p, *e, w[PQ_LINE], v[PQ_LINE];
    struct pq_repo *r;
    pq->n = 0; pq->nrepo = 0; pq->msg[0] = 0;
    p = t;
    while (*p) {
        if (*p == 10) { ++p; continue; }
        if (*p == '@') {
            e = p;
            word(&e, w, PQ_LINE);
            if (ui_eq(w, "@system")) {
                word(&e, pq->arch, 16); word(&e, v, PQ_LINE); word(&e, v, PQ_LINE); pq->compat32 = num(v);
                word(&e, v, PQ_LINE); word(&e, v, PQ_LINE); pq->uid = v[0] == '-' ? 0 - 1 : num(v);
            } else if (ui_eq(w, "@index") && pq->nrepo < PQ_REPOS) {
                r = &pq->repo[pq->nrepo++];
                word(&e, r->url, 160); word(&e, r->state, 12); word(&e, r->serial, 40);
                word(&e, v, PQ_LINE); r->age = v[0] == '-' ? 0 - 1 : num(v);
                rest(e, r->why, 160);
            } else if (ui_eq(w, "@error") && !pq->msg[0]) {
                // -P's @error NAME WHY, said as "NAME: WHY"
                word(&e, w, PQ_LINE);
                rest(e, v, PQ_LINE);
                ui_ncpy(pq->msg, w, PQ_LINE); ui_ncat(pq->msg, ": ", PQ_LINE); ui_ncat(pq->msg, v, PQ_LINE);
            }
            while (*p && *p != 10) ++p;
            continue;
        }
        // not a stanza: something pkg said (pkg: URL: why ...)
        if (memcmp(p, "name:", 5) != 0) { say(p); while (*p && *p != 10) ++p; continue; }
        // a stanza: from its "name:" line to the blank line after it
        e = p;
        while (*e && !(*e == 10 && (e[1] == 10 || !e[1]))) ++e;
        if (*e) { e[1] = 0; e = e + 2; }
        if (pq->n < PQ_MAX) { fill(&pq->pk[pq->n], p); ++pq->n; }
        p = e;
    }
}

// ---- what the window asks ----

static char *show_c_av[5] = { "pkg", "-C", "-P", "show", 0 };
static char *show_av[4] = { "pkg", "-P", "show", 0 };
static char *upd_av[4] = { "pkg", "-P", "update", 0 };

// the window opened: the kept list at once, then a fetch of what is stale
void pq_open() {
    init();
    pq->refresh_err[0] = 0;
    if (show_job.pid > 0 || upd_job.pid > 0) return;
    show_next = 1;
    pq->busy = job_start(&show_job, show_c_av, 4) < 0 ? PB_NONE : PB_READ;
    if (!pq->busy) ui_cpy(pq->msg, "pkg could not be started (/bin/pkg)");
}

// Refresh: pkg update (each repository's INDEX fetched now), then the list again
void pq_refresh() {
    init();
    if (show_job.pid > 0 || upd_job.pid > 0) return;
    pq->refresh_err[0] = 0;
    pq->busy = job_start(&upd_job, upd_av, 3) < 0 ? PB_NONE : PB_REFRESH;
}

// NAME's files, for the Files tab (another list asked for first is given up)
void pq_files(char *name) {
    char *av[5];
    init();
    if (ui_eq(pq->fname, name) && (files_job.pid > 0 || pq->fdone)) return;
    job_stop(&files_job);
    ui_ncpy(pq->fname, name, 64);
    pq->fdone = 0;
    pq->ftext = 0;
    av[0] = "pkg"; av[1] = "-P"; av[2] = "files"; av[3] = pq->fname; av[4] = 0;
    if (job_start(&files_job, av, 4) < 0) { pq->fdone = 1; pq->ftext = "pkg: could not be started"; }
}

// each pass while the window is open: 1 if something it shows changed
int pq_tick() {
    int ch, n, j;
    char *t, *p;
    ch = 0;
    if (show_job.pid > 0 && job_poll(&show_job)) {
        // a copy the tables can keep: the job's buffer is the next show's
        n = show_job.len;
        if ((t = wk_alloc(n + 2))) {
            memcpy(t, show_job.buf, n);
            t[n] = 0; t[n + 1] = 0;
            parse(t);
            if (text) wk_free(text);
            text = t;
            pq->have = 1;
        }
        pq->busy = PB_NONE;
        ch = 1;
        // the kept copies shown: now a fetch of whatever is stale, unless
        // every repository is a folder, which has nothing kept to be stale
        if (show_next) {
            show_next = 0;
            j = 0;
            while (j < pq->nrepo && ui_eq(pq->repo[j].state, "dir")) ++j;
            if (j < pq->nrepo && job_start(&show_job, show_av, 3) == 0) pq->busy = PB_FETCH;
        }
    }
    if (upd_job.pid > 0 && job_poll(&upd_job)) {
        // what update said, where it failed: its first line that is pkg's
        if (upd_job.st != 0) {
            p = upd_job.buf;
            while (*p && memcmp(p, "pkg: ", 5) != 0) { while (*p && *p != 10) ++p; if (*p) ++p; }
            if (!*p) p = upd_job.buf;
            rest(p, pq->refresh_err, PQ_LINE);
            if (!pq->refresh_err[0]) ui_cpy(pq->refresh_err, "pkg update failed");
        }
        show_next = 0;
        pq->busy = job_start(&show_job, show_c_av, 4) < 0 ? PB_NONE : PB_READ;
        ch = 1;
    }
    if (files_job.pid > 0 && job_poll(&files_job)) {
        pq->fdone = 1;
        pq->ftext = files_job.buf;
        ch = 1;
    }
    return ch;
}

// a job running: the window polls (its timer) while one is
int pq_running() { return show_job.pid > 0 || upd_job.pid > 0 || files_job.pid > 0; }

// the window closed: every job given up
void pq_close() {
    if (!pq) return;
    job_stop(&show_job);
    job_stop(&upd_job);
    job_stop(&files_job);
    pq->fname[0] = 0; pq->fdone = 0; pq->ftext = 0;
    pq->busy = PB_NONE;
}

// the package named NAME, or providing it: its index, or -1
int pq_find(char *name) {
    int k;
    char v[PQ_LINE];
    k = 0;
    while (k < pq->n) { if (ui_eq(pq->pk[k].name, name)) return k; ++k; }
    k = 0;
    while (k < pq->n) {
        if (pq_field(pq->pk[k].st, "provides", v, PQ_LINE) && pq_inlist(v, name) && (pq->pk[k].flags & PF_INST)) return k;
        ++k;
    }
    k = 0;
    while (k < pq->n) {
        if (!(pq->pk[k].flags & PF_NOFIT) && pq_field(pq->pk[k].st, "provides", v, PQ_LINE) && pq_inlist(v, name)) return k;
        ++k;
    }
    return 0 - 1;
}
