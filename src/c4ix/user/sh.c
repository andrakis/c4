//
// c4ix-sh: the C4IX shell.
//
// An ordinary userland program -- protected mode and all -- built
// from the syscalls X2 and X3 provide. It reads commands from a
// script (argv[1]) or from fd 0, and supports what a shell needs to
// be a shell: pipelines, input and output redirection, background
// jobs, and a few builtins.
//
// There is no fork here. A stage is run by pointing the SHELL's own
// fd 0 and fd 1 wherever that stage needs them, spawning (the child
// inherits the descriptor table), and then putting the shell's own
// descriptors back. That is the whole trick, and it is why X3's
// dup2-shares-a-description semantics had to be right.
//
//   cd / pwd / ls   -- the RAM filesystem has directories, so these
//                      are real: cd and pwd are builtins (they change
//                      the shell's own state), ls is a program.
//   cmd < in > out  -- redirection
//   a | b | c       -- pipelines of any length
//   cmd &           -- background, reported by `jobs`, reaped by `wait`;
//                      its input has ended unless it says otherwise
//   *.c, a?.txt     -- wildcards in a word's last component (sh_glob)
//   builtins        -- exit, jobs, wait, cd, pwd, rm [-r] [-f], mv, help
//   PATH=/bin:...   -- where a bare name is looked for (sh_candidate)
//   a ; b, a & b    -- one command after another, the first in the
//                      background with &; a newline is a ; too (sh_line)
//   'x', "x", \x    -- quoting, as POSIX has it (sh_wordend, x_word):
//                      'single' keeps all, "double" expands $ and lets \
//                      escape only $ " \ ` and a newline; \ outside quotes
//                      keeps the next character, and \ at a line's end
//                      continues it. Quoted text is one word, joined with
//                      what touches it, and | < > & ; # * ? lose their
//                      meaning in it. A line with a quote still open reads
//                      the next one too ("> " at a prompt).
//   $NAME, ${NAME}  -- anywhere in a word: this shell's variable NAME
//                      (NAME=VALUE alone on a command sets one), else the
//                      environment's (execve's: an SSH login's TERM, HOME
//                      ...); $? the last status, $0..$9 and $# the script's
//                      or -c's arguments, $$ this shell. Outside quotes a
//                      value splits at blanks into words (sh_expand)
//   sh -c 'CMD'     -- CMD alone, its status the shell's: how an SSH
//                      server runs `ssh host CMD` (docs/c4ix-ssh.md, S2)
//

#include "c4ix_user.h"

// LINE_MAX is one command's text, continued lines and all: a pasted key
// line is a few hundred characters. WORD_MAX is its words and operators;
// ARG_MAX a command's words once expanded: rm /build/bin/* is a few dozen.
enum { LINE_MAX = 4096, WORD_MAX = 512, ARG_MAX = 512, JOB_MAX = 8, STAGE_MAX = 64 };
enum { RDBUF = 512, GLOB_POOL = 32768, NAME_MAX = 64, PATHW = 256 };
// characters written as numbers: c4lc without -conforming reads some
// escapes its own way (a tab is 9 everywhere here)
enum { C_TAB = 9, C_NL = 10, C_DQ = 34, C_SQ = 39, C_BS = 92 };

// ---- buffered line input ----
//
// One read syscall per bufferful, not per character: through the
// trap gateway a syscall is a kernel round trip.
static char rdbuf[RDBUF];
static int  rdlen;
static int  rdpos;
static int  script_fd;
static int  interactive;   // reading fd 0 with no script: prompt
static int  inline_prompt; // -p: the prompt stays on the input line
static int  sh_toolong;    // a line did not fit: the rest of it was dropped

// Returns the line length, or -1 at end of input.
static int sh_getline(char *line, int max) {
    int n, c, got;

    n = 0;
    got = 0;
    while (1) {
        if (rdpos >= rdlen) {
            rdlen = uread(script_fd, rdbuf, RDBUF);
            rdpos = 0;
            if (rdlen <= 0) { line[n] = 0; return got ? n : -1; }
        }
        c = rdbuf[rdpos]; ++rdpos;
        got = 1;
        if (c == '\n') { line[n] = 0; return n; }
        if (n < max - 1) { line[n] = c; ++n; }
        else sh_toolong = 1;
    }
}

// ---- tokenizing ----
//
// Words split on blanks; the operators | < > & ; are single-character
// words whether or not they are spaced, so "a|b" and "a | b" both
// work, and a newline is a ';'. '#' at a word's start begins a comment,
// to the line's end. Quotes and backslashes are found here only to know
// where a word ends -- the word keeps them, and sh_expand takes them out
// when its command runs, after the commands before it (`false; echo $?`).
// Operators are handed back as pointers to these constants so the line
// itself is only ever split, never rewritten around them.
static char *tok_pipe = "|";
static char *tok_in   = "<";
static char *tok_out  = ">";
static char *tok_amp  = "&";
static char *tok_semi = ";";

static int sh_special(int c) {
    if (c == '|') return 1;
    if (c == '<') return 1;
    if (c == '>') return 1;
    if (c == '&') return 1;
    if (c == ';') return 1;
    return 0;
}

static char *sh_optoken(int c) {
    if (c == '|') return tok_pipe;
    if (c == '<') return tok_in;
    if (c == '>') return tok_out;
    if (c == '&') return tok_amp;
    return tok_semi;   // ';' and a newline
}

static int sh_isop(char *w) {
    return w == tok_pipe || w == tok_in || w == tok_out || w == tok_amp || w == tok_semi;
}

static int sh_blank(int c) {
    return c == ' ' || c == C_TAB;
}

// Where the word at P ends: an unquoted blank, newline or operator, or
// the text's end. A quote or backslash still open at the end says so in
// sh_unclosed: 1 a quote, 2 a backslash, the line's last character.
static int sh_unclosed;

static char *sh_wordend(char *p) {
    int c;
    while ((c = *p) && !sh_blank(c) && c != C_NL && !sh_special(c)) {
        if (c == C_BS) {
            if (!p[1]) { sh_unclosed = 2; return p + 1; }
            p = p + 2;
        }
        else if (c == C_SQ || c == C_DQ) {
            ++p;
            while (*p && *p != c) {
                // inside "...", \" is no end
                if (c == C_DQ && *p == C_BS && p[1]) ++p;
                ++p;
            }
            if (!*p) { sh_unclosed = 1; return p; }
            ++p;
        }
        else ++p;
    }
    return p;
}

// TEXT as sh_split would see it: 1 if it ends inside a quote, 2 in a
// backslash -- it goes on in the next line -- or 0
static int sh_open(char *p) {
    sh_unclosed = 0;
    while (*p && !sh_unclosed) {
        if (sh_blank(*p) || *p == C_NL || sh_special(*p)) ++p;
        else if (*p == '#') { while (*p && *p != C_NL) ++p; }
        else p = sh_wordend(p);
    }
    return sh_unclosed;
}

// LINE's words and operators into WORDS; -1 for more than MAX
static int sh_split(char *line, char **words, int max) {
    char *p;
    int n, c;

    n = 0;
    p = line;
    while (*p) {
        c = *p;
        if (sh_blank(c)) { ++p; continue; }
        if (c == '#') { while (*p && *p != C_NL) ++p; continue; }
        if (n >= max) return 0 - 1;
        if (c == C_NL || sh_special(c)) {
            words[n] = sh_optoken(c); ++n;
            ++p;
            continue;
        }
        words[n] = p; ++n;
        p = sh_wordend(p);
        if (!*p) break;
        // Terminate the word in place. If an operator ended it, the
        // character is about to be overwritten -- so emit its token
        // now, from the constants above, and nothing is lost.
        c = *p;
        *p = 0;
        ++p;
        if (c == C_NL || sh_special(c)) {
            if (n >= max) return 0 - 1;
            words[n] = sh_optoken(c); ++n;
        }
    }
    return n;
}

// ---- wildcards ----
//
// A word with * (any run of characters) or ? (any one) in its last
// component becomes the names in that directory it matches, sorted, as
// sh does it: rm /build/bin/*, cat *.txt. A name starting with '.' is
// matched only by a pattern that does too. No match leaves the word as
// written, so a command can say what it could not find. The directory
// part is taken as it is: /usr/*/x is not expanded. The names live in a
// pool kept for the line; a background job copies its own (sh_dup_argv).
// Only a * or ? that was not quoted is one: MASK has a byte for each of
// the word's, nonzero for a quoted one (sh_expand), so "*".c is *.c
// literally, and so is what a variable gave.
static char *glob_pool;
static int glob_used;

static int sh_wild(char *w, char *m, int n) {
    int i;
    i = 0;
    while (i < n && w[i]) { if (!m[i] && (w[i] == '*' || w[i] == '?')) return 1; ++i; }
    return 0;
}

static int sh_match(char *p, char *m, char *s) {
    if (!*p) return !*s;
    if (*p == '*' && !*m) {
        while (1) {
            if (sh_match(p + 1, m + 1, s)) return 1;
            if (!*s) return 0;
            ++s;
        }
    }
    if (!*s) return 0;
    if ((*p == '?' && !*m) || *p == *s) return sh_match(p + 1, m + 1, s + 1);
    return 0;
}

// Expand WORD (its MASK) into argv from K, up to MAX. Returns how many it added.
static int sh_glob(char *word, char *mask, char **argv, int k, int max) {
    char dir[PATHW], name[NAME_MAX];
    char *pat, *pm, *s, *t;
    int i, slash, start, need, j;

    slash = 0 - 1;
    i = 0;
    while (word[i]) { if (word[i] == '/') slash = i; ++i; }
    if (slash >= PATHW - 1) return 0;
    pat = word + slash + 1;
    pm = mask + slash + 1;
    if (!sh_wild(pat, pm, GLOB_POOL)) return 0;
    if (slash < 0) { dir[0] = '.'; dir[1] = 0; }
    else if (slash == 0) { dir[0] = '/'; dir[1] = 0; }
    else { i = 0; while (i < slash) { dir[i] = word[i]; ++i; } dir[i] = 0; }
    if (slash > 0 && sh_wild(word, mask, slash)) return 0;
    if (!glob_pool && !(glob_pool = (char *)ualloc(GLOB_POOL))) return 0;
    start = k;
    i = 0;
    while (k < max && ureaddir(dir, i, name) >= 0) {
        ++i;
        if (name[0] == '.' && pat[0] != '.') continue;
        if (!sh_match(pat, pm, name)) continue;
        need = slash + 1 + ustrlen(name) + 1;
        if (glob_used + need > GLOB_POOL) { uprintf("sh: too many names for %s\n", word); break; }
        s = glob_pool + glob_used;
        j = 0;
        while (j <= slash) { s[j] = word[j]; ++j; }
        ustrcpy(s + j, name);
        glob_used = glob_used + need;
        argv[k] = s;
        ++k;
    }
    // sorted, as the names would be listed
    i = start + 1;
    while (i < k) {
        j = i;
        while (j > start && ustrcmp(argv[j], argv[j - 1]) < 0) {
            t = argv[j]; argv[j] = argv[j - 1]; argv[j - 1] = t;
            --j;
        }
        ++i;
    }
    return k - start;
}

// ---- rm ----
//
// rm [-r] [-f] PATH...: -r takes a directory and everything in it, files
// first and then the directories as they empty; -f says nothing of what
// it could not remove. Without -r an empty directory still goes, as the
// kernel's unlink allows.

// DIR's contents, then DIR. How many could not be removed.
static int sh_rmtree(char *dir, int quiet) {
    char name[NAME_MAX], sub[PATHW];
    int i, r, bad, n;
    bad = 0;
    i = 0;
    while ((r = ureaddir(dir, i, name)) >= 0) {
        n = ustrlen(dir);
        if (n + ustrlen(name) + 2 > PATHW) { ++bad; ++i; continue; }
        ustrcpy(sub, dir);
        if (!(n == 1 && dir[0] == '/')) { sub[n] = '/'; sub[n + 1] = 0; }
        ustrcpy(sub + ustrlen(sub), name);
        if (r == 1) n = sh_rmtree(sub, quiet);
        else {
            n = uunlink(sub) < 0;
            if (n && !quiet) uprintf("rm: cannot remove %s\n", sub);
        }
        // what went no longer takes index i; what stayed does
        if (n) { bad = bad + n; ++i; }
    }
    if (uunlink(dir) < 0) {
        if (!bad && !quiet) uprintf("rm: cannot remove %s\n", dir);
        ++bad;
    }
    return bad;
}

static void sh_rm(char **argv, int argc) {
    int k, j, rec, quiet, st[4];
    rec = 0; quiet = 0;
    k = 1;
    while (k < argc && argv[k][0] == '-' && argv[k][1]) {
        j = 1;
        while (argv[k][j]) {
            if (argv[k][j] == 'r' || argv[k][j] == 'R') rec = 1;
            else if (argv[k][j] == 'f') quiet = 1;
            else { uprintf("usage: rm [-r] [-f] PATH...\n"); return; }
            ++j;
        }
        ++k;
    }
    if (k == argc && !quiet) uprintf("usage: rm [-r] [-f] PATH...\n");
    while (k < argc) {
        if (rec && ustat(argv[k], st) == 0 && st[0] == 1) sh_rmtree(argv[k], quiet);
        else if (uunlink(argv[k]) < 0 && !quiet) {
            if (ustat(argv[k], st) == 0 && st[0] == 1) uprintf("rm: %s is a directory with things in it: rm -r\n", argv[k]);
            else uprintf("rm: cannot remove %s\n", argv[k]);
        }
        ++k;
    }
}

// ---- command resolution ----
//
// A bare name is looked for in each directory PATH names, in order --
// /bin, /usr/bin and /usr/games/bin, where each game has a link to the
// program in its own directory -- then tried as c4ix-NAME.c4r, then as
// written, then with .c4r appended. The order matters in both
// directions: C4IX's own programs win, because this tree also contains
// C4KE binaries with the same names (ps.c4r, cat.c4r, echo.c4r) which
// are built against a different kernel's ABI and die on an illegal
// opcode here; and anything else -- innerbench.c4r, c4m.c4r, whatever
// c4cc produced -- still runs by name. A name containing '/' or '.' is
// a path and is used exactly as written. Programs live on the host
// filesystem, but the kernel checks its RAM files first, so a
// generated program is found the same way. PATH=DIR:DIR... on a line of
// its own changes the list, for this shell.
static char *sh_path = "/bin:/usr/bin:/usr/games/bin";
static char resolved[PATHW];

// append src at dst, returning the position of the new terminator
static char *sh_cat(char *dst, char *src) {
    while (*src) { *dst = *src; ++dst; ++src; }
    *dst = 0;
    return dst;
}

// Build candidate FORM for NAME: 0 DIR/NAME for the first DIR in PATH
// that has it, 1 with the c4ix- prefix and .c4r, 2 as written, 3 with
// .c4r. Returns 0 when there are no more. PATH comes first so that a
// program rebuilt inside the machine and installed in /bin (b4ke -f
// INSTALL.B4K) is the one that runs; until then /bin holds the same
// images the host names do.
static char *sh_candidate(char *name, int form) {
    char *p, *d;
    int i, n, hasdot, st[4];

    hasdot = 0;
    i = 0;
    while (name[i]) {
        if (name[i] == '.') hasdot = 1;
        if (name[i] == '/') hasdot = 1;
        ++i;
    }
    if (hasdot) return (form == 0) ? name : 0;   // a path stands for itself
    if (form == 0) {
        // only a file C4IX has: on a native host, an absent /bin/NAME
        // would fall through to the HOST's /bin (/bin/echo is an ELF)
        d = sh_path;
        while (*d) {
            n = 0;
            while (d[n] && d[n] != ':') ++n;
            if (n && n + ustrlen(name) + 2 <= PATHW) {
                i = 0;
                while (i < n) { resolved[i] = d[i]; ++i; }
                resolved[n] = '/';
                sh_cat(resolved + n + 1, name);
                if (ustat(resolved, st) == 0 && st[0] == 2) return resolved;
            }
            d = d + n;
            if (*d == ':') ++d;
        }
        return 0;
    }
    if (form == 1) {
        p = sh_cat(resolved, "c4ix-");
        p = sh_cat(p, name);
        sh_cat(p, ".c4r");
        return resolved;
    }
    if (form == 2) return name;
    if (form == 3) {
        p = sh_cat(resolved, name);
        sh_cat(p, ".c4r");
        return resolved;
    }
    return 0;
}

static int sh_atoi(char *s) {
    int n, neg;
    n = 0;
    neg = 0;
    if (*s == '-') { neg = 1; ++s; }
    while (*s >= '0' && *s <= '9') { n = n * 10 + (*s - '0'); ++s; }
    return neg ? -n : n;
}

// A copy of one command's argv, out of the line buffer the next line
// reuses. The child gets the kernel's own copy at spawn (sys.c), so only
// a background job keeps this one, as its name in the job list; the rest
// are freed once spawned, or the shell would keep every line it ran.
static char **sh_dup_argv(char **argv, int argc) {
    char **out;
    char *blob;
    int i, bytes;

    bytes = 0;
    i = 0;
    while (i < argc) { bytes = bytes + ustrlen(argv[i]) + 1; ++i; }
    if (!(out = (char **)ualloc(sizeof(char *) * (argc + 1) + bytes))) return 0;
    blob = (char *)(out + argc + 1);
    i = 0;
    while (i < argc) {
        out[i] = blob;
        blob = ustrcpy(blob, argv[i]);
        ++i;
    }
    out[argc] = 0;
    return out;
}

// ---- jobs ----

static int  job_pid[JOB_MAX];
static char *job_name[JOB_MAX];
static char **job_argv[JOB_MAX];   // sh_dup_argv's block, freed with the job
static int  njobs;

static void sh_addjob(int pid, char **av) {
    if (njobs >= JOB_MAX) { uprintf("sh: too many jobs\n"); free(av); return; }
    job_pid[njobs] = pid;
    job_name[njobs] = av[0];
    job_argv[njobs] = av;
    ++njobs;
    uprintf("[%d] started %d %s\n", njobs, pid, av[0]);
}

static void sh_jobs() {
    int i;
    if (!njobs) { uprintf("sh: no background jobs\n"); return; }
    i = 0;
    while (i < njobs) {
        uprintf("[%d] running %d %s\n", i + 1, job_pid[i], job_name[i]);
        ++i;
    }
}

// kill [-SIG] %JOB|PID ...
//
// A job number is what the person has in front of them, since `jobs`
// printed it, so "%1" is the natural handle; a bare number is a pid,
// for anything this shell did not start. The default is 15 (TERM),
// which for a program with no handler simply cancels it.
// Why a program would not load is the kernel's to say, and it says so on the machine's
// console, which from a Terminal in the desktop is somewhere else: the last thing the
// loader logged about NAME, from /proc/kmsg, here as well.
enum { WHY_BUF = 2048, WHY_LINE = 200 };
static int sh_has(char *s, char *what) {
    int i, k;
    i = 0;
    while (s[i]) {
        k = 0;
        while (what[k] && s[i + k] == what[k]) ++k;
        if (!what[k]) return i + 1;
        ++i;
    }
    return 0;
}
static void sh_why(char *name) {
    char *buf, *line, *keep;
    int fd, n, i, len, at;
    if ((fd = uopen("/proc/kmsg", O_RD)) < 0) return;
    if (!(buf = (char *)malloc(WHY_BUF + 2 * WHY_LINE))) { uclose(fd); return; }
    line = buf + WHY_BUF;
    keep = line + WHY_LINE;
    keep[0] = 0;
    len = 0;
    while ((n = uread(fd, buf, WHY_BUF)) > 0) {
        i = 0;
        while (i < n) {
            if (buf[i] != 10) { if (len < WHY_LINE - 1) { line[len] = buf[i]; ++len; } }
            else {
                line[len] = 0;
                if ((at = sh_has(line, "loader: ")) && sh_has(line, name)) ustrcpy(keep, line + at + 7);
                len = 0;
            }
            ++i;
        }
    }
    uclose(fd);
    if (keep[0]) uprintf("sh: the kernel says: %s\n", keep);
    free(buf);
}

static void sh_kill(char **argv, int argc) {
    int i, sig, pid, n;

    sig = 15;
    i = 1;
    if (i < argc && argv[i][0] == '-') { sig = sh_atoi(argv[i] + 1); ++i; }
    if (i >= argc) { uprintf("kill: usage: kill [-SIG] %%JOB | PID\n"); return; }
    while (i < argc) {
        if (argv[i][0] == '%') {
            n = sh_atoi(argv[i] + 1);
            if (n < 1 || n > njobs) { uprintf("kill: no such job: %s\n", argv[i]); ++i; continue; }
            pid = job_pid[n - 1];
        } else pid = sh_atoi(argv[i]);
        if (ukill(pid, sig) < 0) uprintf("kill: no such task: %s\n", argv[i]);
        ++i;
    }
}

static void sh_waitall() {
    int i, st;
    i = 0;
    while (i < njobs) {
        st = uwait(job_pid[i]);
        uprintf("[%d] %s done (%d)\n", i + 1, job_name[i], st);
        free(job_argv[i]);
        ++i;
    }
    njobs = 0;
}

// ---- builtins ----
//
// Returns 1 if the word was a builtin and has been handled.
// ---- mv ----
//
//   mv SRC DST      SRC renamed DST, or moved there: anywhere on its own
//                   filesystem (urename), a file DST names replaced
//   mv SRC DIR      into DIR under its own name, when DIR is a directory
//                   or is written with a '/' at its end
//   mv SRC... DIR   each into DIR
//
// To another filesystem -- a disk and the RAM, two disks -- the kernel
// says EXDEV, and SRC is copied instead, a directory with all in it, and
// removed once the copy is whole.
enum { MV_XDEV = 18, MV_BUF = 8192 };   // EXDEV (libc.h)

static char *mv_buf;

static int sh_isdir(char *p) {
    int st[4];
    return ustat(p, st) == 0 && st[0] == 1;
}

// P's last component into OUT (NAME_MAX), past any '/' at its end
static void mv_base(char *p, char *out) {
    int n, k;
    n = ustrlen(p);
    while (n > 1 && p[n - 1] == '/') --n;
    k = n;
    while (k > 0 && p[k - 1] != '/') --k;
    if (n - k >= NAME_MAX) n = k + NAME_MAX - 1;
    n = n - k;
    out[n] = 0;
    while (n > 0) { --n; out[n] = p[k + n]; }
}

static char *mv_why(int r) {
    if (r == 0 - 2) return "no such file or directory";
    if (r == 0 - 22) return "a directory cannot go into itself";
    if (r == 0 - 39) return "a directory with things in it is in the way";
    if (r == 0 - 21) return "a directory is in the way";
    if (r == 0 - 20) return "not a directory";
    if (r == 0 - 16) return "in use, or a mount point";
    if (r == 0 - 30) return "the disk is read-only";
    if (r == 0 - 28) return "no room on the disk";
    if (r == 0 - 36) return "the name is too long";
    return "not allowed";
}

static int mv_copyfile(char *src, char *dst) {
    int in, out, n, bad;
    if ((in = uopen(src, O_RD)) < 0) { uprintf("mv: cannot read %s\n", src); return 1; }
    if ((out = uopen(dst, O_WR + O_CREATE + O_TRUNCATE)) < 0) {
        uclose(in);
        uprintf("mv: cannot write %s\n", dst);
        return 1;
    }
    bad = 0;
    while ((n = uread(in, mv_buf, MV_BUF)) > 0) {
        if (write(out, mv_buf, n) != n) { uprintf("mv: %s: no room (the disk is full, or memory)\n", dst); bad = 1; break; }
    }
    if (n < 0) { uprintf("mv: %s: a read failed\n", src); bad = 1; }
    uclose(in);
    // a disk's file is written back at the close: that can find it full
    if (uclose(out) < 0 && !bad) { uprintf("mv: %s: could not be written to its disk\n", dst); bad = 1; }
    if (bad) uunlink(dst);
    return bad;
}
static int mv_copy(char *src, char *dst);
static int mv_copydir(char *src, char *dst) {
    char name[NAME_MAX], s[PATHW], d[PATHW];
    int i, bad;
    if (umkdir(dst) < 0 && !sh_isdir(dst)) { uprintf("mv: cannot make %s\n", dst); return 1; }
    bad = 0;
    i = 0;
    while (ureaddir(src, i, name) >= 0) {
        if (upathjoin(s, PATHW, src, name) < 0 || upathjoin(d, PATHW, dst, name) < 0) { uprintf("mv: %s/%s: too long\n", src, name); ++bad; }
        else bad = bad + mv_copy(s, d);
        ++i;
    }
    return bad;
}
static int mv_copy(char *src, char *dst) {
    if (sh_isdir(src)) return mv_copydir(src, dst);
    return mv_copyfile(src, dst);
}

// SRC to DST, which is where it goes (not a directory to go into)
static void mv_one(char *src, char *dst) {
    char rel[PATHW];
    char *to;
    int r;
    // to urename a name with no '/' is one in SRC's directory: here, the
    // working directory's
    to = dst;
    if (!sh_has(dst, "/")) {
        if (ustrlen(dst) + 3 > PATHW) { uprintf("mv: %s: too long\n", dst); return; }
        rel[0] = '.'; rel[1] = '/';
        ustrcpy(rel + 2, dst);
        to = rel;
    }
    if (!(r = urename(src, to))) return;
    if (r != 0 - MV_XDEV) { uprintf("mv: cannot move %s to %s: %s\n", src, dst, mv_why(r)); return; }
    // another filesystem: a copy, then the original goes
    if (!(mv_buf = (char *)ualloc(MV_BUF))) { uprintf("mv: no memory to copy %s\n", src); return; }
    if (mv_copy(src, dst)) uprintf("mv: %s is on another disk and could not all be copied: left where it is\n", src);
    else if (sh_isdir(src)) { if (sh_rmtree(src, 1)) uprintf("mv: copied to %s, but %s could not all be removed\n", dst, src); }
    else if (uunlink(src) < 0) uprintf("mv: copied to %s, but %s could not be removed\n", dst, src);
    free(mv_buf);
    mv_buf = 0;
}

static void sh_mv(char **argv, int argc) {
    char d[PATHW], b[NAME_MAX];
    char *dst;
    int k, n, todir;
    if (argc < 3) { uprintf("usage: mv SRC DST, or mv SRC... DIR\n"); return; }
    dst = argv[argc - 1];
    n = ustrlen(dst);
    todir = sh_isdir(dst);
    if (!todir && n && dst[n - 1] == '/') { uprintf("mv: no directory %s\n", dst); return; }
    if (argc > 3 && !todir) { uprintf("mv: %s is not a directory\n", dst); return; }
    k = 1;
    while (k < argc - 1) {
        if (!todir) mv_one(argv[k], dst);
        else {
            mv_base(argv[k], b);
            if (upathjoin(d, PATHW, dst, b) < 0) uprintf("mv: %s/%s: too long\n", dst, b);
            else mv_one(argv[k], d);
        }
        ++k;
    }
}

static int sh_exiting;
static int sh_status;
static int sh_path_owned;   // sh_path is a PATH= line's copy, to free

static int sh_builtin(char **argv, int argc) {
    if (!ustrcmp(argv[0], "exit")) {
        sh_exiting = 1;
        if (argc > 1) sh_status = sh_atoi(argv[1]);
        return 1;
    }
    if (!ustrcmp(argv[0], "jobs")) { sh_jobs(); return 1; }
    // "wait PID" waits for any task, not only this shell's jobs: the
    // root archive unpacks in the background at boot, and vfsload
    // names its task so a script can wait for the files.
    if (!ustrcmp(argv[0], "wait")) {
        if (argc > 1) uprintf("[%s] done (%d)\n", argv[1], uwait(sh_atoi(argv[1])));
        else sh_waitall();
        return 1;
    }
    // `jobs` could show you a background task and nothing could stop
    // it. A job number is the useful handle -- "%1" the way a real
    // shell spells it -- with a raw pid accepted for anything the
    // shell did not start.
    if (!ustrcmp(argv[0], "kill")) { sh_kill(argv, argc); return 1; }
    if (!ustrcmp(argv[0], "help")) {
        uprintf("c4ix-sh: cmd [args] [< in] [> out] [| cmd ...] [&]\n");
        uprintf("builtins: exit jobs wait kill cd pwd rm mv help\n");
        uprintf("  kill [-SIG] %%JOB | PID   default signal 15 (TERM)\n");
        uprintf("  wait [PID]                every job, or task PID\n");
        uprintf("  rm [-r] [-f] PATH...      -r: a directory and all in it\n");
        uprintf("  mv SRC DST | SRC... DIR   a new name, or moved (into DIR)\n");
        uprintf("  PATH=DIR:DIR...           where a command is looked for\n");
        uprintf("  NAME=VALUE                this shell's variable NAME: $NAME, ${NAME}\n");
        uprintf("wildcards: * and ? in a word's last part, as in rm /build/bin/*\n");
        uprintf("quotes: 'all as written'  \"$NAME expands\"  \\x  (docs/c4ix-design.md, 6.1)\n");
        uprintf("a ; b   a & b   # a comment   $? $0..$9 $# $$\n");
        uprintf("PATH=%s\n", sh_path);
        return 1;
    }
    if (!ustrcmp(argv[0], "cd")) {
        char *dir;
        dir = (argc > 1) ? argv[1] : "/";
        if (uchdir(dir) < 0) uprintf("cd: no such directory: %s\n", dir);
        return 1;
    }
    // the syscalls Files and the IDE use, for the console too
    if (!ustrcmp(argv[0], "rm")) { sh_rm(argv, argc); return 1; }
    if (!ustrcmp(argv[0], "mv")) { sh_mv(argv, argc); return 1; }
    if (!ustrcmp(argv[0], "pwd")) {
        char cwd[128];
        if (ugetcwd(cwd, 128) > 0) uprintf("%s\n", cwd);
        else uprintf("pwd: failed\n");
        return 1;
    }
    return 0;
}

// ---- variables ----
//
// NAME=VALUE alone on a command (as many as wanted, nothing else) sets
// this shell's variable NAME; PATH= sets where commands are looked for.
// They are the shell's own: a program it starts does not see them (spawn
// passes no environment). $NAME is the shell's NAME, else the
// environment's -- the one execve gave this shell (Dropbear's TERM, HOME,
// SSH_TTY ...) -- and nothing when neither has it.
enum { VAR_MAX = 32 };
static char *sh_vars[VAR_MAX];   // "NAME=VALUE", each its own block
static char **sh_pos;            // $1 ...: the script's arguments, or -c's
static int sh_npos;
static char *sh_zero;            // $0
static int sh_last;              // the last command's status: $?
static char sh_numbuf[12];

static int sh_namechar(int c, int first) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || (!first && c >= '0' && c <= '9');
}

// V's digits, in sh_numbuf
static char *sh_num(int v) {
    int k, neg;
    neg = v < 0;
    if (neg) v = -v;
    k = 11;
    sh_numbuf[k] = 0;
    do { --k; sh_numbuf[k] = '0' + v % 10; v = v / 10; } while (v);
    if (neg) { --k; sh_numbuf[k] = '-'; }
    return sh_numbuf + k;
}

// "NAME=VALUE" S's VALUE when its NAME is the N characters at NAME, else 0
static char *sh_isvar(char *s, char *name, int n) {
    int k;
    k = 0;
    while (k < n && s[k] == name[k]) ++k;
    if (k == n && s[k] == '=') return s + k + 1;
    return 0;
}

// A parameter's value: the N characters at NAME are ?, #, $, digits or
// a name. 0 when it has none; sh_bad when NAME is none of those.
static int sh_bad;
static char *sh_param(char *name, int n) {
    char **e;
    char *v;
    int i, num;
    if (n == 1 && name[0] == '?') return sh_num(sh_last);
    if (n == 1 && name[0] == '#') return sh_num(sh_npos);
    if (n == 1 && name[0] == '$') return sh_num(getpid());
    if (n > 0 && name[0] >= '0' && name[0] <= '9') {
        i = 0;
        num = 0;
        while (i < n) {
            if (name[i] < '0' || name[i] > '9' || num > 100000) { sh_bad = 1; return 0; }
            num = num * 10 + (name[i] - '0');
            ++i;
        }
        if (num == 0) return sh_zero;
        return num <= sh_npos ? sh_pos[num - 1] : 0;
    }
    if (n < 1 || !sh_namechar(name[0], 1)) { sh_bad = 1; return 0; }
    i = 1;
    while (i < n) { if (!sh_namechar(name[i], 0)) { sh_bad = 1; return 0; } ++i; }
    if (n == 4 && sh_isvar("PATH=", name, 4)) return sh_path;
    i = 0;
    while (i < VAR_MAX) {
        if (sh_vars[i] && (v = sh_isvar(sh_vars[i], name, n))) return v;
        ++i;
    }
    e = uenviron();
    while (e && *e) {
        if ((v = sh_isvar(*e, name, n))) return v;
        ++e;
    }
    return 0;
}

// NAME= at the word's start, unquoted (a quote is not a name's): NAME's length, or 0
static int sh_assign(char *w) {
    int k;
    if (!sh_namechar(w[0], 1)) return 0;
    k = 1;
    while (sh_namechar(w[k], 0)) ++k;
    return w[k] == '=' ? k : 0;
}

// NAME (N characters) set to VALUE. 1 if it could not be.
static int sh_setvar(char *name, int n, char *value) {
    char *s;
    int i, free_at;
    if (n == 4 && sh_isvar("PATH=", name, 4)) {
        if (!(s = (char *)ualloc(ustrlen(value) + 1))) { uprintf("sh: no memory for a variable\n"); return 1; }
        ustrcpy(s, value);
        if (sh_path_owned) free(sh_path);
        sh_path = s;
        sh_path_owned = 1;
        return 0;
    }
    if (!(s = (char *)ualloc(n + ustrlen(value) + 2))) { uprintf("sh: no memory for a variable\n"); return 1; }
    i = 0;
    while (i < n) { s[i] = name[i]; ++i; }
    s[n] = '=';
    ustrcpy(s + n + 1, value);
    free_at = 0 - 1;
    i = 0;
    while (i < VAR_MAX) {
        if (sh_vars[i] && sh_isvar(sh_vars[i], name, n)) { free(sh_vars[i]); sh_vars[i] = s; return 0; }
        if (!sh_vars[i] && free_at < 0) free_at = i;
        ++i;
    }
    if (free_at < 0) { uprintf("sh: no room for more than %d variables\n", VAR_MAX); free(s); return 1; }
    sh_vars[free_at] = s;
    return 0;
}

// ---- expanding a word ----
//
// A word as written becomes the words its command is given: quotes
// taken out, $ expanded, a value unquoted split at blanks, wildcards
// matched (sh_glob). Into a pool reset for each command, with a mask
// beside it saying which characters were quoted -- or came from a
// variable -- so that only a * or ? typed bare is a wildcard.
enum { XPOOL = 16384, XF_ONE = 1 };   // XF_ONE: one word, even empty; no splitting, no wildcards
static char *xbuf;
static char *xmask;
static int xused;     // the pool's use, for this command
static int xstart;    // where the word being made starts
static int xhave;     // it is a word, even an empty one ("")
static int xwild;     // it has a bare * or ?
static int xerr;      // something was said: the command does not run
static char **xargv;
static int xargc;
static int xmax;
static int xflags;

static void x_put(int c, int quoted) {
    if (xused >= XPOOL - 1) {
        if (!xerr) uprintf("sh: a command's words are longer than %d characters\n", XPOOL);
        xerr = 1;
        return;
    }
    xbuf[xused] = c;
    xmask[xused] = quoted;
    ++xused;
    xhave = 1;
    if (!quoted && (c == '*' || c == '?')) xwild = 1;
}

// the word made so far, if it is one, onto xargv
static void x_field() {
    char *w;
    int n;
    if (!xhave || xerr) return;
    xbuf[xused] = 0;
    xmask[xused] = 1;
    ++xused;
    w = xbuf + xstart;
    n = 0;
    if (xwild && !(xflags & XF_ONE)) n = sh_glob(w, xmask + xstart, xargv, xargc, xmax);
    if (n) xargc = xargc + n;
    else if (xargc < xmax) { xargv[xargc] = w; ++xargc; }
    else { uprintf("sh: more than %d words in a command\n", xmax); xerr = 1; }
    xstart = xused;
    xhave = 0;
    xwild = 0;
}

// a parameter's value V: in "..." (Q) as it is, else split at blanks
static void x_value(char *v, int q) {
    if (!v) return;
    while (*v && !xerr) {
        if (!q && !(xflags & XF_ONE) && (sh_blank(*v) || *v == C_NL)) x_field();
        else x_put(*v, 1);
        ++v;
    }
}

// the $ at W, in "..." or not (Q): its value, and where the word goes on
static char *x_dollar(char *w, int q) {
    char *e;
    int c, k;
    c = w[1];
    if (c == '{') {
        e = w + 2;
        while (*e && *e != '}') ++e;
        sh_bad = 0;
        if (*e) x_value(sh_param(w + 2, e - (w + 2)), q);
        if (!*e || sh_bad) {
            if (!xerr) uprintf("sh: bad substitution: %s\n", w);
            xerr = 1;
            return e;
        }
        return e + 1;
    }
    if (c == '?' || c == '#' || c == '$' || (c >= '0' && c <= '9')) {
        x_value(sh_param(w + 1, 1), q);
        return w + 2;
    }
    if (sh_namechar(c, 1)) {
        k = 2;
        while (sh_namechar(w[k], 0)) ++k;
        x_value(sh_param(w + 1, k - 1), q);
        return w + k;
    }
    // no name after it: a $ as it is
    x_put('$', 1);
    return w + 1;
}

static void x_word(char *w) {
    int c, q;
    q = 0;      // inside "..."
    while ((c = *w) && !xerr) {
        if (c == C_SQ && !q) {
            xhave = 1;
            ++w;
            while (*w && *w != C_SQ) { x_put(*w, 1); ++w; }
            if (*w) ++w;
        }
        else if (c == C_DQ) { xhave = 1; q = !q; ++w; }
        else if (c == C_BS) {
            c = w[1];
            if (!c) ++w;
            else if (c == C_NL) w = w + 2;     // a line continued: nothing
            // in "...", a \ before anything else is a \ (and that is kept)
            else if (q && c != '$' && c != C_DQ && c != C_BS && c != '`') { x_put(C_BS, 1); ++w; }
            else { x_put(c, 1); w = w + 2; }
        }
        else if (c == '$') w = x_dollar(w, q);
        else { x_put(c, q); ++w; }
    }
}

// W as written, its words onto ARGV from ARGC (up to MAX): the new count,
// or -1 when the command cannot run (said why)
static int sh_expand(char *w, char **argv, int argc, int max, int flags) {
    xargv = argv;
    xargc = argc;
    xmax = max;
    xflags = flags;
    xstart = xused;
    xhave = flags & XF_ONE;
    xwild = 0;
    x_word(w);
    x_field();
    return xerr ? 0 - 1 : xargc;
}

// ---- running a command ----

// A command's stages, each its words (expanded, each list ending in a 0
// in sh_args) and files: all of it made before any stage starts, so a
// mistake anywhere in it runs nothing.
static char *sh_args[ARG_MAX];
static int st_at[STAGE_MAX];
static int st_n[STAGE_MAX];
static char *st_in[STAGE_MAX];
static char *st_out[STAGE_MAX];
static int sh_pids[STAGE_MAX];

static int sh_runline(char **w, int nw, int background) {
    char **argv, **spawned;
    char *one[2];
    char *infile, *outfile, *cand;
    int i, k, n, argc, nst, words, hasnext, pid, fd, st, form, err;
    int prev_read, saved0, saved1;
    int p[2], q[2];
    int npids;

    if (!nw) return 0;
    glob_used = 0;          // the last line's names are copied where they were kept
    xused = 0;
    xerr = 0;
    if (!xbuf) {
        xbuf = (char *)ualloc(XPOOL);
        xmask = (char *)ualloc(XPOOL);
        if (!xbuf || !xmask) { uprintf("sh: out of memory\n"); return 1; }
    }

    // assignments alone: this shell's variables, set in turn
    i = 0;
    while (i < nw && !sh_isop(w[i]) && sh_assign(w[i])) ++i;
    if (i == nw) {
        i = 0;
        while (i < nw) {
            n = sh_assign(w[i]);
            if (sh_expand(w[i] + n + 1, one, 0, 1, XF_ONE) < 0) return 1;
            if (sh_setvar(w[i], n, one[0])) return 1;
            ++i;
        }
        return 0;
    }

    nst = 0;
    argc = 0;
    i = 0;
    while (1) {
        if (nst >= STAGE_MAX) { uprintf("sh: a pipeline of more than %d commands\n", STAGE_MAX); return 1; }
        st_at[nst] = argc;
        st_in[nst] = 0;
        st_out[nst] = 0;
        words = 0;
        while (i < nw && w[i] != tok_pipe) {
            if (w[i] == tok_in || w[i] == tok_out) {
                if (i + 1 >= nw || sh_isop(w[i + 1])) { uprintf("sh: no file after %s\n", w[i]); return 1; }
                if (sh_expand(w[i + 1], one, 0, 1, XF_ONE) < 0) return 1;
                if (w[i] == tok_in) st_in[nst] = one[0];
                else st_out[nst] = one[0];
                i = i + 2;
            }
            else {
                if ((argc = sh_expand(w[i], sh_args, argc, ARG_MAX - 1, 0)) < 0) return 1;
                ++words;
                ++i;
            }
        }
        st_n[nst] = argc - st_at[nst];
        // words that all came to nothing ($UNSET): nothing to run, as sh has it
        if (!st_n[nst] && words && !nst && i >= nw) return 0;
        if (!st_n[nst]) { uprintf("sh: empty command\n"); return 1; }
        sh_args[argc] = 0;
        ++argc;
        ++nst;
        if (i >= nw) break;
        ++i;    // the |
    }

    // A builtin only makes sense unpiped and unredirected: it
    // runs in the shell itself, which has nowhere to put a pipe.
    if (nst == 1 && !st_in[0] && !st_out[0]) {
        if (sh_builtin(sh_args, st_n[0])) return 0;
    }

    prev_read = -1;
    npids = 0;
    st = 0;
    k = 0;
    while (k < nst) {
        argv = sh_args + st_at[k];
        argc = st_n[k];
        infile = st_in[k];
        outfile = st_out[k];
        hasnext = k + 1 < nst;
        ++k;

        if (hasnext) {
            if (upipe(p) < 0) { uprintf("sh: pipe failed\n"); return 1; }
        }

        // Point our own descriptors at this stage's ends, spawn, and
        // put them back. The child inherits the table as it stands.
        saved0 = udup(STDIN);
        saved1 = udup(STDOUT);
        if (prev_read >= 0) udup2(prev_read, STDIN);
        else if (infile) {
            if ((fd = uopen(infile, O_RD)) < 0) uprintf("sh: cannot open %s\n", infile);
            else { udup2(fd, STDIN); uclose(fd); }
        }
        // A background job does not read this shell's input, as POSIX's
        // shell has it (an asynchronous list's is /dev/null): that is the
        // shell's, and its foreground jobs'. Its input is a pipe with no
        // writer, at its end at once. In the desktop's Terminal that is
        // also what tells a program wanting a canvas that the Terminal's
        // is not its own (window.c, win_open).
        else if (background && upipe(q) == 0) {
            uclose(q[1]);
            udup2(q[0], STDIN);
            uclose(q[0]);
        }
        if (hasnext) udup2(p[1], STDOUT);
        else if (outfile) {
            if ((fd = uopen(outfile, O_WR + O_CREATE + O_TRUNCATE)) < 0)
                uprintf("sh: cannot create %s\n", outfile);
            else { udup2(fd, STDOUT); uclose(fd); }
        }

        spawned = sh_dup_argv(argv, argc);
        // the first candidate that is there is the program: a later one
        // is not tried when it would not load or there was no memory
        pid = SPAWN_NOENT;
        err = SPAWN_NOENT;
        form = 0;
        while (form < 4 && pid < 0 && err == SPAWN_NOENT) {
            cand = sh_candidate(argv[0], form);
            if (cand) { pid = spawn(cand, argc, spawned); if (pid < 0) err = pid; }
            ++form;
        }

        udup2(saved0, STDIN);  uclose(saved0);
        udup2(saved1, STDOUT); uclose(saved1);
        if (prev_read >= 0) uclose(prev_read);
        if (hasnext) { uclose(p[1]); prev_read = p[0]; }
        else prev_read = -1;

        if (pid < 0) {
            if (err == SPAWN_NOMEM) uprintf("sh: out of memory starting %s\n", argv[0]);
            else if (err == SPAWN_NOENT) uprintf("sh: cannot find %s\n", argv[0]);
            else { uprintf("sh: cannot load %s\n", argv[0]); sh_why(argv[0]); }
            free(spawned);
            return 1;
        }
        if (background) sh_addjob(pid, spawned);
        else { sh_pids[npids] = pid; ++npids; free(spawned); }
    }

    // Foreground: wait for every stage; the last one gives the status.
    i = 0;
    while (i < npids) { st = uwait(sh_pids[i]); ++i; }
    return st;
}

// With no script the shell reads fd 0, which is a person, so it
// prints a prompt carrying the working directory.
//
// The prompt ends with a NEWLINE rather than sitting on the input
// line. There is no flush in this system -- the only thing that
// reliably pushes output out is the newline itself -- so a trailing
// "$ " would still be sitting in a buffer while the shell waited for
// a key, and the session would look hung. c4sh does the same.
//
// The desktop's Terminal reads the shell through a pipe, where
// every write arrives at once, so it passes -p and the prompt sits on
// the input line: "c4ix@NAME:/$ ls", NAME the machine's (hostname), asked
// for each time, so a new one shows at once.
static void sh_prompt() {
    char cwd[128], host[68];
    if (!interactive) return;
    if (ugethostname(host, 68) < 0) ustrcpy(host, "c4ix");
    if (ugetcwd(cwd, 128) > 0) uprintf(inline_prompt ? "c4ix@%s:%s$ " : "c4ix@%s:%s$\n", host, cwd);
    else uprintf(inline_prompt ? "c4ix@%s$ " : "c4ix@%s$\n", host);
}

// Ctrl-C at an interactive shell does nothing to it, as a shell ignores
// SIGINT: the console's goes to the job in front (sched.c), and only a
// shell run from a shell, waiting at its own prompt, is in front itself.
// Entered through a trap frame: the arguments are the trap's.
static void sh_on_int(int type, int sig, int mode, int a, int *bp, int *sp, int *returnpc) {}

// A text's commands, one after another: split at each ';', '&' and
// newline (a comment's are the comment's), each run once those before it
// have, so its $? is theirs. Stops at exit.
static char *sh_words[WORD_MAX];

static void sh_line(char *line) {
    int nw, i, j, bg;
    if ((nw = sh_split(line, sh_words, WORD_MAX)) < 0) {
        uprintf("sh: more than %d words and operators: not run\n", WORD_MAX);
        sh_last = 2;
        return;
    }
    i = 0;
    while (i < nw && !sh_exiting) {
        j = i;
        while (j < nw && sh_words[j] != tok_semi && sh_words[j] != tok_amp) ++j;
        bg = j < nw && sh_words[j] == tok_amp;
        if (j > i) sh_last = sh_runline(sh_words + i, j - i, bg);
        i = j + 1;
    }
}

// TEXT (a -c or -e argument) into LINE and run, unless a quote in it is
// left open, or it is too long. WHAT names it in what is said.
static void sh_text(char *line, char *text, char *what) {
    int k;
    k = 0;
    while (text[k] && k < LINE_MAX - 1) { line[k] = text[k]; ++k; }
    line[k] = 0;
    if (text[k]) { uprintf("sh: %s: longer than %d characters: not run\n", what, LINE_MAX - 1); sh_last = 2; return; }
    if (sh_open(line) == 1) { uprintf("sh: %s: a quote is not closed: not run\n", what); sh_last = 2; return; }
    sh_line(line);
}

// One command's text into LINE: a line, and the lines after it while a
// quote is open or a line ends in a backslash, joined by their newlines
// (sh_expand takes a backslash-newline out). Its length; -1 at the end of
// the input; -2 for a text not to run (said why).
static int sh_read(char *line) {
    int n, k, open;
    sh_toolong = 0;
    if ((n = sh_getline(line, LINE_MAX)) < 0) return 0 - 1;
    // ESC E: an event the desktop's Terminal sent a program drawing in
    // it (window.h) that ended before reading it. Not a command, and
    // whatever it carries is no quote.
    if (n >= 2 && line[0] == 27 && line[1] == 'E') return 0;
    while (!sh_toolong && (open = sh_open(line))) {
        if (n + 2 >= LINE_MAX) { sh_toolong = 1; break; }
        if (interactive) uprintf(inline_prompt ? "> " : ">\n");
        line[n] = C_NL;
        if ((k = sh_getline(line + n + 1, LINE_MAX - n - 1)) < 0) {
            line[n] = 0;
            // the end of the input after a backslash: the backslash is nothing
            if (open == 2) return n;
            uprintf("sh: the input ended inside a quote: not run\n");
            sh_last = 2;
            if (!interactive) sh_status = 2;    // a script's, as sh's syntax error
            return 0 - 2;
        }
        n = n + 1 + k;
    }
    if (sh_toolong) {
        uprintf("sh: a command longer than %d characters: not run\n", LINE_MAX - 1);
        sh_last = 2;
        return 0 - 2;
    }
    return n;
}

int main(int argc, char **argv) {
    char *line;
    int len, i, first;

    script_fd = STDIN;
    interactive = 1;
    sh_zero = argv[0];
    if (!(line = (char *)ualloc(LINE_MAX))) { uprintf("sh: out of memory\n"); return 1; }
    // -c CMD [NAME [ARG...]]: CMD's commands and nothing more, as sh -c
    // does, NAME its $0 and the ARGs $1...; the status is the last one's,
    // or exit's. An SSH server runs `ssh host CMD` so, with argv[0] the
    // shell's name (Dropbear's execchild).
    if (argc > 2 && !ustrcmp(argv[1], "-c")) {
        interactive = 0;
        if (argc > 3) sh_zero = argv[3];
        if (argc > 4) { sh_pos = argv + 4; sh_npos = argc - 4; }
        sh_text(line, argv[2], "-c");
        if (njobs) sh_waitall();
        return sh_exiting ? sh_status : sh_last;
    }
    // -p first, for a prompt on the input line (above); then -e CMD, as
    // often as wanted: lines run first, as if typed at the prompt
    // (init --desktop: "desktop &", then "top"); then a script, and the
    // ARGs after it its $1...
    first = 1;
    if (first < argc && !ustrcmp(argv[first], "-p")) { inline_prompt = 1; ++first; }
    i = first;
    while (i + 1 < argc && !ustrcmp(argv[i], "-e")) i = i + 2;
    if (i < argc) {
        interactive = 0;
        if ((script_fd = uopen(argv[i], O_RD)) < 0) {
            ufprintf(STDERR, "sh: cannot open %s\n", argv[i]);
            return 1;
        }
        // the script is the shell's to read, not what it starts: a server
        // the script started held it open, and an open file cannot be
        // removed (vfs.c), so `sshd off` could not take /etc/rc's line out
        ucloexec(script_fd, 1);
        sh_zero = argv[i];
        sh_pos = argv + i + 1;
        sh_npos = argc - i - 1;
    }
    if (interactive) {
        __c4_signal(2, (int *)&sh_on_int);
        uprintf("c4ix-sh -- 'help' for builtins, 'exit' or end-of-file to leave\n");
    }
    i = first;
    while (i + 1 < argc && !ustrcmp(argv[i], "-e") && !sh_exiting) {
        sh_prompt();
        if (interactive) uprintf("%s\n", argv[i + 1]);
        sh_text(line, argv[i + 1], "-e");
        i = i + 2;
    }

    while (!sh_exiting) {
        sh_prompt();
        if ((len = sh_read(line)) == 0 - 1) {
            if (interactive) uprintf("\n");
            break;
        }
        if (len <= 0) continue;
        sh_line(line);
    }

    if (njobs) sh_waitall();
    if (script_fd != STDIN) uclose(script_fd);
    return sh_status;
}
