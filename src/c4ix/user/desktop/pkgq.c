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
static struct pq_job show_job, upd_job, files_job, ap_job;   // ap_job: P4's changes (below)
static int show_next;             // after this show: 1 the fetching one
static int ap_dry;                // the changes' job is a plan (pkg -n)

static int jobs_init;
static void init() {
    if (jobs_init) return;
    jobs_init = 1;
    show_job.fd = 0 - 1; upd_job.fd = 0 - 1; files_job.fd = 0 - 1; ap_job.fd = 0 - 1;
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
        if (j < pq->nrepo) {
            k->repo = j;
            // its list is a kept one, the repository not answering (or none): to install it needs the network
            if (ui_eq(pq->repo[j].state, "old") || ui_eq(pq->repo[j].state, "none")) k->flags = k->flags | PF_OFFLINE;
        }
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

// A repository that did not answer stays so for a list read again from the
// kept copies (-C, after changes: state "kept"), until a fetch from it works
// (Refresh's pkg update, or a show that fetched): P5, its packages need the
// network
static struct pq_repo was[PQ_REPOS];
static int nwas;
static void unreached_keep() {
    int k, j;
    k = 0;
    while (k < pq->nrepo) {
        j = 0;
        while (j < nwas && !ui_eq(was[j].url, pq->repo[k].url)) ++j;
        if (j < nwas && ui_eq(pq->repo[k].state, "kept") && ui_eq(was[j].state, "old")) {
            ui_cpy(pq->repo[k].state, "old");
            ui_cpy(pq->repo[k].why, was[j].why);
        }
        ++k;
    }
}
static int forget_next;           // a fetch worked: the next list's repositories are as they say
static void unreached_forget() { nwas = 0; forget_next = 1; }

// pkg show's output, T, read into the tables (its stanzas cut apart in T,
// which the tables then point into)
static void parse(char *t) {
    char *p, *e, w[PQ_LINE], v[PQ_LINE];
    struct pq_repo *r;
    int k, inrepos;
    // the last list's repositories, for unreached_keep
    k = 0;
    if (forget_next) { forget_next = 0; nwas = 0; }
    else {
        while (k < pq->nrepo) { memcpy((char *)&was[k], (char *)&pq->repo[k], sizeof(struct pq_repo)); ++k; }
        if (pq->nrepo) nwas = pq->nrepo;
    }
    inrepos = 1;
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
        // the @index lines are over: the repositories as they are, before their packages are
        if (inrepos) { inrepos = 0; unreached_keep(); }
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
// as pkg show has it (a user's fresh copy now; another fetch where update failed)
void pq_refresh() {
    init();
    if (show_job.pid > 0 || upd_job.pid > 0) return;
    pq->refresh_err[0] = 0;
    pq->busy = job_start(&upd_job, upd_av, 3) < 0 ? PB_NONE : PB_REFRESH;
}

// the list read again (after changes): the kept copies, nothing fetched
static void start_reread() {
    if (show_job.pid > 0) return;
    show_next = 0;
    pq->fdone = 0; pq->fname[0] = 0;   // an installed package's files are the records' now
    pq->busy = job_start(&show_job, show_c_av, 4) < 0 ? PB_NONE : PB_READ;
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
        // the list then fetched as pkg show fetches it, so each repository is as it is now
        // (pkg update says 0 with one of several not answering): none kept as unreached
        unreached_forget();
        // what update said, where it failed: its first line that is pkg's
        if (upd_job.st != 0) {
            p = upd_job.buf;
            while (*p && memcmp(p, "pkg: ", 5) != 0) { while (*p && *p != 10) ++p; if (*p) ++p; }
            if (!*p) p = upd_job.buf;
            rest(p, pq->refresh_err, PQ_LINE);
            if (!pq->refresh_err[0]) ui_cpy(pq->refresh_err, "pkg update failed");
        }
        show_next = 0;
        pq->busy = job_start(&show_job, show_av, 3) < 0 ? PB_NONE : PB_FETCH;
        ch = 1;
    }
    if (pq_ap_tick()) ch = 1;
    if (files_job.pid > 0 && job_poll(&files_job)) {
        pq->fdone = 1;
        pq->ftext = files_job.buf;
        ch = 1;
    }
    return ch;
}

// a job running: the window polls (its timer) while one is
int pq_running() { return show_job.pid > 0 || upd_job.pid > 0 || files_job.pid > 0 || ap_job.pid > 0; }
// the marks being applied: the window may not close (pkg is not stopped half way)
int pq_changing() { return ap_job.pid > 0 && !ap_dry; }

// the window closed: every job given up
void pq_close() {
    if (!pq) return;
    job_stop(&show_job);
    job_stop(&upd_job);
    job_stop(&files_job);
    if (ap_dry) job_stop(&ap_job);       // a plan: given up; a run is never (the window waits for it)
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

// ---- marks and changes (plan-pkggui P4) ----
//
// The window marks packages, then asks pkg for the plan as its own user
// (pkg -n -P: install, remove, upgrade, -f install for a reinstall; a user
// may ask, P1), shows it, and on OK runs the same commands for real: root's
// desktop runs pkg itself; anyone else's runs `doas pkg ...` on a pty of the
// desktop's own (shell.c, desk_admin_spawn), where doas asks for the
// password and the window types it (decision 3). Each command's lines are
// read as they come: the plan's @need, @remove and @total; the run's @pkg,
// @progress, @done, @error and @restart.

// 1 if S has W in it, case aside
static int lower_has_(char *s, char *w) {
    int n, k;
    n = ui_len(w);
    while (*s) {
        k = 0;
        while (k < n && s[k] && utolower(s[k]) == utolower(w[k])) ++k;
        if (k == n) return 1;
        ++s;
    }
    return 0;
}
static char buf_st[64];

static char mk_name[PQ_MARKS * 48];
static int mk_op[PQ_MARKS];
static int nmk;

// NAME's mark, MK_*
int pq_mark(char *name) {
    int k;
    k = 0;
    while (k < nmk) { if (ui_eq(mk_name + k * 48, name)) return mk_op[k]; ++k; }
    return MK_NONE;
}
void pq_set_mark(char *name, int op) {
    int k;
    k = 0;
    while (k < nmk && !ui_eq(mk_name + k * 48, name)) ++k;
    if (op == MK_NONE) {
        if (k >= nmk) return;
        --nmk;
        while (k < nmk) { ui_cpy(mk_name + k * 48, mk_name + (k + 1) * 48); mk_op[k] = mk_op[k + 1]; ++k; }
        return;
    }
    if (k >= nmk) { if (nmk >= PQ_MARKS) return; ui_ncpy(mk_name + nmk * 48, name, 48); ++nmk; }
    mk_op[k] = op;
}
int pq_nmarks() { return nmk; }
void pq_unmark_all() { nmk = 0; }

// the steps: one pkg command for each kind of mark there is, removals first
static int st_op[4], nst, cur;
static char apw[130];             // the password, while the changes run; wiped after
static int apw_sent, ap_pty;
static char *ap_av[PQ_MARKS + 10];

static int ap_line_n;
// a line of the log the window shows: what pkg or doas said
static void ap_log(char *s, int n) {
    int k;
    if (!pq->aplog) return;
    if (pq->aplen + n + 2 >= PQ_LOG) return;
    k = 0;
    while (k < n) { pq->aplog[pq->aplen++] = s[k]; ++k; }
    pq->aplog[pq->aplen++] = 10;
    pq->aplog[pq->aplen] = 0;
    ++ap_line_n;
}

static char *cmd_of(int op) { return op == MK_REMOVE ? "remove" : op == MK_UPGRADE ? "upgrade" : op == MK_UNHOLD ? "revert" : "install"; }

// step K's command line into ap_av: [doas [-n]] pkg [-n] -P [-y] [-f] CMD NAMES
static int step_av(int k, int dry, int doas) {
    int n, j, op;
    op = st_op[k];
    n = 0;
    if (doas) { ap_av[n++] = "doas"; if (!apw[0]) ap_av[n++] = "-n"; ap_av[n++] = "/bin/pkg"; }
    else ap_av[n++] = "pkg";
    if (dry) ap_av[n++] = "-n";
    ap_av[n++] = "-P";
    if (!dry) ap_av[n++] = "-y";
    if (op == MK_REINSTALL) ap_av[n++] = "-f";
    ap_av[n++] = cmd_of(op);
    // pkg revert --undo: the hold lifted, then pkg upgrade of everything
    if (op == MK_UNHOLD) { ap_av[n++] = "--undo"; ap_av[n] = 0; return n; }
    j = 0;
    while (j < nmk) { if (mk_op[j] == op) ap_av[n++] = mk_name + j * 48; ++j; }
    ap_av[n] = 0;
    return n;
}

// a pty's job (doas's): what it wrote read in, its end found by waiting for it
static int pty_poll(struct pq_job *j) {
    int n, nc;
    char *nb;
    long st[2];
    if (j->pid <= 0) return j->done;
    while (1) {
        if (j->len + 4096 >= j->cap) {
            nc = j->cap * 2;
            if (nc > 16777216 || !(nb = wk_alloc(nc))) break;
            memcpy(nb, j->buf, j->len);
            wk_free(j->buf);
            j->buf = nb; j->cap = nc;
        }
        n = uread(j->fd, j->buf + j->len, j->cap - j->len - 1);
        if (n <= 0) break;
        j->len = j->len + n;
    }
    j->buf[j->len] = 0;
    st[0] = 0; st[1] = 0;
    if (uwaitpid(j->pid, st, UWNOHANG) != j->pid) return 0;
    // what it wrote before it ended
    while ((n = uread(j->fd, j->buf + j->len, j->cap - j->len - 1)) > 0) j->len = j->len + n;
    j->buf[j->len] = 0;
    uclose(j->fd); j->fd = 0 - 1;
    j->pid = 0;
    j->st = st[1] ? 0 - 1 : st[0];
    j->done = 1;
    return 1;
}

static int step_start(int k) {
    int n;
    ap_job.len = 0; ap_job.eof = 0; ap_job.done = 0; ap_job.st = 0 - 1;
    if (!ap_job.buf) { ap_job.cap = 65536; if (!(ap_job.buf = wk_alloc(ap_job.cap))) return 0 - 1; }
    apw_sent = 0;
    ap_pty = !ap_dry && pq->uid != 0 && ugeteuid() != 0;
    n = step_av(k, ap_dry, ap_pty);
    if (ap_pty) {
        ap_job.pid = desk_admin_spawn(ap_av, &ap_job.fd);
        return ap_job.pid > 0 ? 0 : 0 - 1;
    }
    return job_start(&ap_job, ap_av, n);
}

// a change of the plan: NAME VERSION ARCH KB, as OP
static void chg_add(char *p, int op) {
    struct pq_chg *c;
    char v[PQ_LINE];
    if (pq->nchg >= PQ_CHG) return;
    c = &pq->chg[pq->nchg++];
    word(&p, c->name, 48); word(&p, c->ver, 40); word(&p, c->arch, 8); word(&p, v, PQ_LINE);
    c->kb = num(v);
    c->op = op;
}

// one whole line of the step's: what it means
static void ap_line(char *p, int n) {
    char w[PQ_LINE], v[PQ_LINE], *e, l[PQ_LINE];
    int k;
    k = 0; while (k < n && k < PQ_LINE - 1) { l[k] = p[k]; ++k; }
    while (k > 0 && (l[k - 1] == 13 || l[k - 1] == ' ')) --k;
    l[k] = 0;
    if (!l[0]) return;
    e = l;
    word(&e, w, PQ_LINE);
    if (ui_eq(w, "@need")) chg_add(e, st_op[cur] == MK_REMOVE ? MK_INSTALL : st_op[cur] == MK_UNHOLD ? MK_UPGRADE : st_op[cur]);
    else if (ui_eq(w, "@remove")) chg_add(e, MK_REMOVE);
    else if (ui_eq(w, "@total")) { word(&e, v, PQ_LINE); pq->total_kb = pq->total_kb + num(v); }
    else if (ui_eq(w, "@progress")) {
        word(&e, v, PQ_LINE); pq->pdone = num(v);
        word(&e, v, PQ_LINE); pq->pall = num(v);
        rest(e, pq->ppath, 160);
    } else if (ui_eq(w, "@pkg")) { word(&e, pq->pcur, 48); ++pq->pn; pq->pdone = 0; pq->pall = 0; pq->ppath[0] = 0; }
    else if (ui_eq(w, "@fetch")) { word(&e, pq->pcur, 48); ui_ncpy(pq->ppath, "fetching", 160); }
    else if (ui_eq(w, "@done")) {
        word(&e, v, PQ_LINE);
        ui_cpy(l, st_op[cur] == MK_REMOVE ? "Removed " : "Installed "); ui_ncat(l, v, PQ_LINE);
        ap_log(l, ui_len(l));
        ++pq->ndone;
    } else if (ui_eq(w, "@restart")) pq->restart = 1;
    else if (ui_eq(w, "@error")) {
        word(&e, w, PQ_LINE); rest(e, v, PQ_LINE);
        ui_cpy(l, w); ui_ncat(l, ": ", PQ_LINE); ui_ncat(l, v, PQ_LINE);
        ap_log(l, ui_len(l));
        ++pq->nerr;
    } else if (l[0] != '@') {
        // doas's own words, and pkg's not as -P has them
        if (lower_has_(l, "authentication failed")) pq->ap_said = AP_BADPW;
        else if (lower_has_(l, "authentication required")) pq->ap_said = AP_NEEDPW;
        else if (lower_has_(l, "not permitted")) pq->ap_said = AP_DENIED;
        // (doas's record of the command, "alice ran command ... as root", is no news)
        if (!lower_has_(l, "password:") && !lower_has_(l, " ran command ")) ap_log(l, ui_len(l));
        if (ap_dry && memcmp(l, "pkg: ", 5) == 0) ++pq->nerr;
    }
}

// the lines that have come whole, read; the rest kept for when they are
static int ap_pos;
static void ap_lines() {
    char *b;
    int k, s;
    b = ap_job.buf;
    s = ap_pos;
    k = s;
    while (k < ap_job.len) {
        if (b[k] == 10) { ap_line(b + s, k - s); s = k + 1; }
        ++k;
    }
    ap_pos = s;
    // doas asks without a newline: the password typed once it has
    if (ap_pty && apw[0] && !apw_sent && lower_has_(b + ap_pos, "password:")) {
        write(ap_job.fd, apw, ui_len(apw));
        write(ap_job.fd, "\n", 1);
        apw_sent = 1;
        ap_pos = ap_job.len;
    }
}

static void ap_begin(int dry, int unhold) {
    int k, j;
    init();
    if (!pq->aplog) pq->aplog = wk_alloc(PQ_LOG);
    pq->aplen = 0; if (pq->aplog) pq->aplog[0] = 0;
    pq->pn = 0; pq->ndone = 0; pq->nerr = 0; pq->pdone = 0; pq->pall = 0; pq->pcur[0] = 0; pq->ppath[0] = 0;
    pq->ap_said = AP_NONE;
    if (dry) { pq->nchg = 0; pq->total_kb = 0; pq->restart = 0; }
    ap_dry = dry;
    // the steps: removals, installs, upgrades, reinstalls; or pkg revert --undo alone
    nst = 0;
    pq->unhold = unhold;
    if (unhold) { st_op[nst++] = MK_UNHOLD; pq->napstep = nst; return; }
    k = MK_REMOVE;
    while (1) {
        j = 0; while (j < nmk && mk_op[j] != k) ++j;
        if (j < nmk) st_op[nst++] = k;
        if (k == MK_REMOVE) k = MK_INSTALL; else if (k == MK_INSTALL) k = MK_UPGRADE; else if (k == MK_UPGRADE) k = MK_REINSTALL; else break;
    }
    pq->napstep = nst;
}

static void ap_next(int from) {
    cur = from;
    ap_pos = 0;
    pq->apstep = cur;
    pq->apop = cur < nst ? st_op[cur] : 0;
    if (cur >= nst) { pq->ap = ap_dry ? AP_PLANNED : AP_DONE; return; }
    if (step_start(cur) < 0) { ap_log("pkg could not be started", 24); pq->ap = AP_FAILED; }
}

// the plan of the marks, as the user (pkg -n -P)
void pq_plan() {
    if (pq_running()) return;
    ap_begin(1, 0);
    pq->ap = AP_PLANNING;
    ap_next(0);
}

// pkg revert --undo's plan: what lifting the hold brings (P5, decision 7)
void pq_plan_unhold() {
    if (pq_running()) return;
    ap_begin(1, 1);
    pq->ap = AP_PLANNING;
    ap_next(0);
}

// the marks applied: PW the user's password for doas ("" none: doas -n, or root)
void pq_apply(char *pw) {
    if (pq_running()) return;
    ui_ncpy(apw, pw, 130);
    ap_begin(0, pq->unhold);
    pq->ap = AP_RUNNING;
    ap_next(0);
}

// after a password the user gave (doas wanted one): the changes from the step that asked
void pq_apply_again(char *pw) {
    if (pq_running()) return;
    ui_ncpy(apw, pw, 130);
    pq->ap_said = AP_NONE;
    pq->ap = AP_RUNNING;
    ap_dry = 0;
    ap_next(cur);
}

void pq_ap_reset() { pq->ap = AP_NONE; memset(apw, 0, 130); }

// the changes' job, each pass while it runs: 1 if anything changed
int pq_ap_tick() {
    int done;
    if (ap_job.pid <= 0) return 0;
    done = ap_pty ? pty_poll(&ap_job) : job_poll(&ap_job);
    ap_lines();
    // a pipe's buffer: what was read gone, the rest from its start (a run's
    // @progress lines are many)
    if (!done && ap_pos > 32768) {
        memcpy(ap_job.buf, ap_job.buf + ap_pos, ap_job.len - ap_pos);
        ap_job.len = ap_job.len - ap_pos;
        ap_pos = 0;
    }
    if (!done) return 1;
    if (ap_pos < ap_job.len) { ap_line(ap_job.buf + ap_pos, ap_job.len - ap_pos); ap_pos = ap_job.len; }
    if (pq->ap_said == AP_BADPW || pq->ap_said == AP_NEEDPW || pq->ap_said == AP_DENIED) {
        pq->ap = pq->ap_said;
        memset(apw, 0, 130);
        return 1;
    }
    if (ap_job.st != 0 && !ap_dry) {
        if (!pq->nerr) { ui_cpy(buf_st, "pkg stopped, status "); ui_num(buf_st + ui_len(buf_st), ap_job.st); ap_log(buf_st, ui_len(buf_st)); }
        pq->ap = AP_FAILED;
        memset(apw, 0, 130);
        start_reread();
        return 1;
    }
    ap_next(cur + 1);
    if (pq->ap == AP_DONE) { memset(apw, 0, 130); if (!pq->unhold) nmk = 0; start_reread(); }
    return 1;
}
