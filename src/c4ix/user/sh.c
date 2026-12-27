//
// c4ix-sh: the C4IX shell.
//
// An ordinary userland program -- protected mode and all -- built
// from the syscalls X2 and X3 provide. It reads commands from a
// script (argv[1]) or from fd 0, and is a POSIX shell's language,
// less what is listed at the end of docs/c4ix-design.md's 6.1:
//
//   words           'x' keeps all; "x" expands $ ` and lets \ escape only
//                   $ " \ ` and a newline; \ outside quotes keeps the next
//                   character, \ at a line's end continues it
//   $NAME ${NAME}   and $? $# $$ $! $0..$9 $@ $* "$@", ${#NAME},
//                   ${NAME:-W} := :? :+ (and without the colon), ${NAME%P}
//                   %% # ##; $(...) `...` $((...)); ~ and ~USER
//   NAME=V          a variable; NAME=V cmd, cmd's environment alone;
//                   export, unset, local, set, shift, read; IFS splits
//   a | b, a && b, a || b, a ; b, a & b, ! a, ( list ), { list; }
//   if/elif/else/fi, while, until, for NAME in ...; do ...; done, case,
//   NAME() { ...; } -- functions, with return
//   < > >> >| <> [N]>&M [N]<&M N>&- <<WORD <<-WORD -- any descriptor N
//   *.c a?.txt [a-z]* [[:alpha:]] -- wildcards in any component (sh_glob),
//                   an unquoted expansion's too; $'...'; ${N/P/R} ${N:O:L};
//                   $((...)) in 64 bits with ++ -- ** , BASE#N; <<< WORD
//   builtins        : true false echo test [ cd pwd exit jobs wait kill rm
//                   mv break continue return shift set unset export read
//                   local . source eval exec umask help trap printf command type
//                   hash getopts readonly alias unalias ulimit times
//   sh [-aCefinuvx] [-o NAME] [-c CMD [NAME ARG...] | -s [ARG...] | SCRIPT ARG...]
//                   POSIX's (sh_args_parse); -p and --run LINE are C4IX's
//   messages        on stderr; a script says nothing of its jobs; a
//                   program's status 0-255, or 128+SIG (sh_wstatus)
//   exec [CMD]      CMD in the shell's place (execve); with none, its
//                   redirections the shell's own from then on (sh_exec)
//   $PROMPT_COMMAND run before each prompt, as bash does
//   sh -c 'CMD'     CMD alone, its status the shell's: how an SSH server
//                   runs `ssh host CMD` (docs/c4ix-ssh.md, S2)
//   at an ssh login, and at the console where its host gives raw keys,
//                   the line is edited here: arrows, Home/End, Ctrl-keys,
//                   Up/Down through the lines entered, Tab (ed_*)
//
// There is no fork here. A program is run by pointing the SHELL's own
// descriptors wherever it needs them, spawning (the child inherits the
// descriptor table), and then putting the shell's own back. That is the
// whole trick, and it is why X3's dup2-shares-a-description semantics had
// to be right. What has no program of its own -- a builtin, a function, a
// compound command, $(...) -- runs in the shell itself, its output a file
// in /tmp where a pipe would have no reader yet; ( ... ) and $(...) put
// the shell's variables, functions and directory back afterwards, as a
// subshell would have left them.
//
// The text is read whole first -- lines go on being read while a quote,
// an if, a here-document ... is open -- and split into tokens (tk_scan).
// The parser (p_*) then walks the tokens twice: once only to check them
// and find where each command ends, once more running them. A loop runs
// by walking its body again; a function is its text, walked anew each call.
//

#include "c4ix_user.h"
#include "c4ix_pw.h"
#include "cpustat.h"

enum { RDBUF = 512, GLOB_POOL = 32768, NAME_MAX = UNAME_BUF, PATHW = C4IX_PATH_MAX, JOB_MAX = 256 };
// SRC_MAX: one command's text, continued lines and here-documents and all.
// ARG_MAX: the words of the commands being expanded at once (a command
// substitution's commands stack above the outer command's). STAGE_MAX:
// pipeline stages, likewise. XPOOL: the characters they expand to, at
// first: the pool grows as they need (x_grow), as does what $(...) prints
// and the functions' table. (Until plan-shell M4, 2026-12-26: 64 KB,
// 1,023 words, 16 KB, 64 functions 50 deep, 8 jobs.) The tables of
// ARG_MAX, STAGE_MAX and SV_MAX are in sh's own data (sh_tables): as one
// heap block, M4's, they left a boot's free memory in two pieces
// (test-c4ix-free, 2026-12-27), and STAGE_MAX and SV_MAX, 8,192 and
// 2,048 then, are 1,024 each: more than any script nests
enum { SRC_MAX = 4194304, ARG_MAX = 16384, STAGE_MAX = 1024, XPOOL = 16384 };
enum { RD_MAX = 256, HD_MAX = 128, FN_MIN = 64, SV_MAX = 1024, TMP_MAX = 256, FN_DEEP = 1000 };
// characters written as numbers: c4lc without -conforming reads some
// escapes its own way (a tab is 9 everywhere here)
enum { C_TAB = 9, C_NL = 10, C_DQ = 34, C_SQ = 39, C_BS = 92, C_BQ = 96 };
// C4IX's O_APPEND (c4ix.h), which c4ix_user.h does not name
enum { O_APPEND_ = 4096 };

// tokens: a word, an operator, or a word of digits just before < or >
enum { TK_WORD = 1, TK_OP = 2, TK_IONUM = 3 };
enum { OP_NL = 1, OP_SEMI, OP_AMP, OP_PIPE, OP_AND, OP_OR, OP_DSEMI,
       OP_LESS, OP_GREAT, OP_DLESS, OP_DLESSDASH, OP_DGREAT, OP_LESSAND, OP_GREATAND,
       OP_LESSGREAT, OP_TLESS, OP_CLOBBER, OP_LP, OP_RP };
// tk_scan's answers besides 0: more text is wanted; a quote is open at the end
enum { TK_MORE = 1, TK_OPEN = 2 };
// sh_unit's answer for a text that is not whole yet
enum { SH_MORE = 0 - 1000 };
enum { U_PROG = 0, U_CMD = 1 };
// sh_expand's flags. XF_ONE: one word, even empty; no splitting, no
// wildcards. XF_STR: kept in the pool, not made a word (x_str). XF_PAT: a
// pattern, where what an unquoted $ gives is pattern too. XF_TILDE: ~ at
// the start. XF_INQ: as if in "...". XF_HD: a here-document's body.
// XF_LOCKQ: the word of a ${...} in "...", where a " neither opens nor
// closes quotes (x_lockq). XF_ASG: an assignment's value, where a ~ after
// an unquoted : is expanded too (PATH=~/bin:~x/bin), as POSIX has it.
enum { XF_ONE = 1, XF_STR = 2, XF_PAT = 4, XF_TILDE = 8, XF_INQ = 16, XF_HD = 32, XF_LOCKQ = 64, XF_ASG = 128 };

// ---- what calls what before it is defined ----
static int p_list(int ex);
static int p_andor(int ex);
static int p_pipeline(int ex);
static int p_command(int ex);
static int p_compound(int ex);
static int sh_unit(char *text, int n, int kind, int final);
static void x_word(char *w, char *e, int q, int hd);
static int x_wsplit;
static char *x_dollar(char *w, char *e, int q);
static char *x_substr(char *nm, int n, char *p, char *wend, char *end, int q, char *w);
static int pf_digit(int c, int base);
static char *x_replace(char *nm, int n, char *p, char *wend, char *end, int q, char *w);
static char *sh_param(char *name, int n);
static int sh_setvar(char *name, int n, char *value);
static char *v_get(char *name, int n);
typedef long long AR;
static AR ar_assign(int ev);
static int mv_copy(char *src, char *dst);
static int sh_bracket(char *p, char *m, int c);
static int ustrcmp_n(char *a, char *b, int n);
static void sh_ep();
static void sh_bep(char *bi);
static int *opt_ref(int c);
static int opt_byname(char *name, int on);
static void sh_reap();
static void hs_clear();
static void x_rebase(char *o, int n, char *nb);
static char *x_tildeto(char *w, char *e);
static int sh_write(int fd, char *b, int n);
static int um_sym(char *s, int m);
static void um_show(int m);
static int sig_num(char *s);
static char *sig_name(int n);
static void sh_runtraps();
static void tr_run(int k);
static int sh_exittrap(int st);
static char **tr_enter();
static int tr_leave(char **o, int st);
static int sh_is_console(int fd);

static int sh_exiting;     // exit ran: the shell ends
static int sh_status;      // ... with this status
static int sh_last;        // the last command's status: $?
static int interactive;    // reading fd 0 with no script: prompt
static int inline_prompt;  // the prompt stays on the input line (-p, or sh_prompt_inline)
static int script_fd;
static int fd0_moved;      // fd 0 is not the shell's input now (a redirection, a pipe)
static int sh_sub;         // in a ( ... ) or $(...): run in this shell, not a copy of it
// $LINENO: the unit's text begins at the script's line u_line, and the
// command running at cur_o in it. A function's body begins where it was
// defined; eval's, $(...)'s and a trap's text where the command was.
static int u_line = 1;
static int u_nextline;     // the line the next sh_unit's text begins at, 0: the command's
static int cur_o;
static int sh_synerr;      // a syntax error was said
// PS1 PS2 set by the person (or the environment): the prompts are theirs
// from then on (sh_prompt); ps_def while the shell sets its own defaults
static int ps1_user, ps2_user, ps_def;
static int sa_c;           // sh -c (sh_args_parse)

// ---- small things ----

// What the shell says begins as ash's does (plan-shell M6): at a prompt
// "sh: ", in a script "NAME: line N: ", NAME its $0 as it was run, N the
// line of the command (so a message says where); a builtin's own, after
// the NAME, "BUILTIN: line N: " (sh_bep).
static int sh_curline();
static char *sh_zero;            // $0
static void sh_ep() {
    if (interactive) ufprintf(STDERR, "sh: ");
    else ufprintf(STDERR, "%s: line %d: ", sh_zero ? sh_zero : "sh", sh_curline());
}
static void sh_bep(char *bi) {
    if (interactive) ufprintf(STDERR, "sh: %s: ", bi);
    else ufprintf(STDERR, "%s: %s: line %d: ", sh_zero ? sh_zero : "sh", bi, sh_curline());
}

// append src at dst, returning the position of the new terminator
static char *sh_cat(char *dst, char *src) {
    while (*src) { *dst = *src; ++dst; ++src; }
    *dst = 0;
    return dst;
}

static int sh_atoi(char *s) {
    int n, neg;
    n = 0;
    neg = 0;
    if (*s == '-') { neg = 1; ++s; }
    while (*s >= '0' && *s <= '9') { n = n * 10 + (*s - '0'); ++s; }
    return neg ? -n : n;
}

static int sh_digits(char *s) {
    if (!*s) return 0;
    while (*s) { if (*s < '0' || *s > '9') return 0; ++s; }
    return 1;
}

static int sh_blank(int c) {
    return c == ' ' || c == C_TAB;
}

static int sh_namechar(int c, int first) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || (!first && c >= '0' && c <= '9');
}

static int sh_isname(char *s) {
    if (!sh_namechar(*s, 1)) return 0;
    ++s;
    while (*s) { if (!sh_namechar(*s, 0)) return 0; ++s; }
    return 1;
}

// N bytes at S, and a 0, in a block of their own; 0 for no memory
static char *sh_dup(char *s, int n) {
    char *d;
    int i;
    if (!(d = (char *)ualloc(n + 1))) return 0;
    i = 0;
    while (i < n) { d[i] = s[i]; ++i; }
    d[n] = 0;
    return d;
}

// V's digits, in sh_numbuf
static char sh_numbuf[24];
// V's digits: a 64-bit number, at either word size
static char *sh_numll(long long v) {
    int k, d;
    int neg;
    neg = v < 0;
    k = 23;
    sh_numbuf[k] = 0;
    do { --k; d = (int)(v % 10); if (d < 0) d = -d; sh_numbuf[k] = '0' + d; v = v / 10; } while (v);
    if (neg) { --k; sh_numbuf[k] = '-'; }
    return sh_numbuf + k;
}

static char *sh_num(int v) {
    int k, neg, d;
    neg = v < 0;
    k = 23;
    sh_numbuf[k] = 0;
    // the digits taken from V as it is: -V would overflow for the most
    // negative word (2147483647+1 at 32 bits)
    do { --k; d = v % 10; if (d < 0) d = -d; sh_numbuf[k] = '0' + d; v = v / 10; } while (v);
    if (neg) { --k; sh_numbuf[k] = '-'; }
    return sh_numbuf + k;
}

// a copy of fd, kept out of what the shell spawns, to put back later; -1 if fd is not open
static int sh_savefd(int fd) {
    int s;
    s = udup(fd);
    if (s >= 0) ucloexec(s, 1);
    return s;
}

static void sh_restorefd(int s, int fd) {
    if (s >= 0) { udup2(s, fd); uclose(s); }
    else uclose(fd);
}

// FD moved to the highest descriptor that is free, from 63 down to 10 (and
// close-on-exec): the new one, or FD where none is
static int sh_highfd(int fd) {
    int st[4];
    int k;
    k = 63;
    while (k >= 10 && ufstat(k, st, 1) >= 0) --k;
    if (k < 10 || fd >= k || udup2(fd, k) < 0) return fd;
    uclose(fd);
    ucloexec(k, 1);
    return k;
}

// ---- files in /tmp: a here-document, what $(...) prints, a stage's output ----
//
// Removed once nothing has them open (an open file cannot be removed,
// vfs.c): tmp_reap tries again after each command.
static char *tmp_list[TMP_MAX];
static int ntmp;
static int tmp_count;

static void sh_tmpname(char *nm) {
    char *p;
    p = sh_cat(nm, "/tmp/.sh");
    p = sh_cat(p, sh_num(getpid()));
    p = sh_cat(p, "-");
    ++tmp_count;
    sh_cat(p, sh_num(tmp_count));
}

static void tmp_add(char *nm) {
    if (ntmp < TMP_MAX && (tmp_list[ntmp] = sh_dup(nm, ustrlen(nm)))) ++ntmp;
}

static void tmp_reap() {
    int i, st[4];
    i = 0;
    while (i < ntmp) {
        if (uunlink(tmp_list[i]) >= 0 || ustat(tmp_list[i], st) < 0) {
            free(tmp_list[i]);
            --ntmp;
            tmp_list[i] = tmp_list[ntmp];
        }
        else ++i;
    }
}

// ---- buffered line input ----
//
// One read syscall per bufferful, not per character: through the
// trap gateway a syscall is a kernel round trip.
static char rdbuf[RDBUF];
static int  rdlen;
static int  rdpos;
static int  sh_toolong;    // the text did not fit: the rest of its line was dropped
static char *rb;           // the text being read
static int  rbcap;

// room for NEED characters and a 0 in rb: 0, or -1
static int rb_room(int need) {
    char *n;
    int c, i;
    if (need + 1 <= rbcap) return 0;
    if (need + 1 > SRC_MAX) return 0 - 1;
    c = rbcap ? rbcap : 1024;
    while (c < need + 1) c = c * 2;
    if (c > SRC_MAX) c = SRC_MAX;
    if (!(n = (char *)ualloc(c))) return 0 - 1;
    i = 0;
    while (i < rbcap) { n[i] = rb[i]; ++i; }
    if (rb) free(rb);
    rb = n;
    rbcap = c;
    return 0;
}

// The next line onto rb at LEN, without its newline: the new length, or
// -1 at the end of input with nothing read.
static int sh_getline(int len) {
    int c, got;
    got = 0;
    while (1) {
        if (rdpos >= rdlen) {
            rdlen = uread(script_fd, rdbuf, RDBUF);
            rdpos = 0;
            if (rdlen <= 0) { rdlen = 0; rb[len] = 0; return got ? len : 0 - 1; }
        }
        c = rdbuf[rdpos]; ++rdpos;
        got = 1;
        if (c == '\n') { rb[len] = 0; return len; }
        if (!sh_toolong && rb_room(len + 2) == 0) { rb[len] = c; ++len; }
        else sh_toolong = 1;
    }
}

// one character of fd 0 for read: from the shell's own buffer when fd 0 is
// what the shell reads its commands from, so that neither loses any
static int rd_getc() {
    char b[2];
    if (script_fd == STDIN && !fd0_moved) {
        if (rdpos >= rdlen) {
            rdlen = uread(STDIN, rdbuf, RDBUF);
            rdpos = 0;
            if (rdlen <= 0) { rdlen = 0; return 0 - 1; }
        }
        ++rdpos;
        return rdbuf[rdpos - 1] & 255;
    }
    if (uread(STDIN, b, 1) != 1) return 0 - 1;
    return b[0] & 255;
}

// ---- tokens ----
//
// A unit of text -- the lines read for a command, a -c argument, a
// function's body, what $(...) runs, a file . reads -- is split into
// tokens once: words (copied into wpool, quotes and all: sh_expand takes
// them out when the command runs, after the commands before it, so that
// `false; echo $?` is right), operators, and IO numbers (the 2 of 2>).
// Each knows where it was in the text, so a function or a background
// command's text can be taken whole. Here-documents' bodies are found
// here too, at the newline after their <<: their place in the text.
static char *usrc;         // the unit's text
static int ulen;
static int *tk_blk;
static int *tk_t;          // TK_*
static int *tk_v;          // OP_*, an IO number's value, a << its here-document
static int *tk_o;          // where it starts in usrc
static int *tk_e;          // ... and ends
static char **tk_w;        // a word's text
static int tn, tcap, tp;
static char *wpool;
static int wused;
static int *hd_blk;        // here-documents: where each body is in usrc, its length,
static int *hd_o, *hd_n, *hd_q, *hd_dash, *hd_pend;   // quoted (no expansion), <<-
static char **hd_d;        // ... and the word that ends it, unquoted
static int hdn, npend;

static int tk_grow() {
    int *b;
    int c, i;
    c = tcap ? tcap * 2 : 64;
    if (!(b = ualloc(5 * c * sizeof(int)))) return 0 - 1;
    i = 0;
    while (i < tn) {
        b[i] = tk_t[i]; b[c + i] = tk_v[i]; b[2 * c + i] = tk_o[i]; b[3 * c + i] = tk_e[i];
        b[4 * c + i] = (int)tk_w[i];
        ++i;
    }
    if (tk_blk) free(tk_blk);
    tk_blk = b;
    tcap = c;
    tk_t = b; tk_v = b + c; tk_o = b + 2 * c; tk_e = b + 3 * c; tk_w = (char **)(b + 4 * c);
    return 0;
}

static int tk_add(int t, int v, int o, int e, char *w) {
    if (tn >= tcap && tk_grow() < 0) return 0 - 1;
    tk_t[tn] = t; tk_v[tn] = v; tk_o[tn] = o; tk_e[tn] = e; tk_w[tn] = w;
    ++tn;
    return 0;
}

static int sh_opchar(int c) {
    return c == '|' || c == '&' || c == ';' || c == '<' || c == '>' || c == '(' || c == ')';
}

// Where what P opens ends. These walk quotes, $(...), ${...} and `...`
// so that a word's end is found where sh would find it; at the text's
// end sc_more says so: 1 a quote (or a $( or ${) is open, 2 a backslash.
static int sc_more;
static char *sc_dollar(char *p);

static char *sc_sq(char *p) {
    while (*p && *p != C_SQ) ++p;
    if (!*p) { sc_more = 1; return p; }
    return p + 1;
}

static char *sc_bq(char *p) {
    while (*p && *p != C_BQ) { if (*p == C_BS && p[1]) ++p; ++p; }
    if (!*p) { sc_more = 1; return p; }
    return p + 1;
}

static char *sc_dq(char *p) {
    while (*p && *p != C_DQ) {
        if (*p == C_BS) { if (!p[1]) { sc_more = 1; return p + 1; } p = p + 2; }
        else if (*p == '$' && p[1] != C_SQ) p = sc_dollar(p);
        else if (*p == C_BQ) p = sc_bq(p + 1);
        else ++p;
        if (sc_more) return p;
    }
    if (!*p) { sc_more = 1; return p; }
    return p + 1;
}

// after an opening OPEN: past the CLOSE that ends it. A ${ ends at a
// line's end, closed or not -- its word is a bad substitution then, not
// the rest of the text.
static int sc_kw(char *p, char *k, int n, int before) {
    int c;
    if (!before) return 0;
    if (ustrcmp_n(p, k, n)) return 0;
    c = p[n];
    return !c || sh_blank(c) || c == C_NL || c == ';' || c == ')';
}

static char *sc_nest(char *p, int open, int close) {
    int d, cs, wb, c;
    d = 1;
    // inside $(...): the cases open, whose P) are no closing ) of it
    cs = 0;
    wb = 1;
    while (*p) {
        c = *p;
        if (open == '(' && c == 'c' && sc_kw(p, "case", 4, wb)) { ++cs; p = p + 4; wb = 0; continue; }
        if (open == '(' && c == 'e' && cs && sc_kw(p, "esac", 4, wb)) { --cs; p = p + 4; wb = 0; continue; }
        wb = sh_blank(c) || c == C_NL || c == ';' || c == '(' || c == '|' || c == '&';
        if (open == '(' && cs && c == ')' && d == 1) { ++p; wb = 1; continue; }
        if (*p == C_NL && open == '{') return p;
        if (*p == C_BS) { if (!p[1]) { sc_more = 1; return p + 1; } p = p + 2; }
        else if (*p == C_SQ) p = sc_sq(p + 1);
        else if (*p == C_DQ) p = sc_dq(p + 1);
        else if (*p == C_BQ) p = sc_bq(p + 1);
        else if (*p == '$') p = sc_dollar(p);
        else {
            if (*p == open) ++d;
            else if (*p == close) { --d; if (!d) return p + 1; }
            ++p;
        }
        if (sc_more) return p;
    }
    if (open != '{') sc_more = 1;
    return p;
}

// past $'...': to its closing ', a \ escaping the next character
static char *sc_esq(char *p) {
    while (*p && *p != C_SQ) { if (*p == C_BS && p[1]) ++p; ++p; }
    if (!*p) { sc_more = 1; return p; }
    return p + 1;
}

static char *sc_dollar(char *p) {
    if (p[1] == C_SQ) return sc_esq(p + 2);
    if (p[1] == '(') return sc_nest(p + 2, '(', ')');
    if (p[1] == '{') return sc_nest(p + 2, '{', '}');
    return p + 1;
}

// the end of the word at P
static char *sc_word(char *p) {
    int c;
    while ((c = *p) && !sh_blank(c) && c != C_NL && !sh_opchar(c)) {
        if (c == C_BS) {
            if (!p[1]) { sc_more = 2; return p + 1; }
            if (p[1] == C_NL && !p[2]) { sc_more = 2; return p + 2; }
            p = p + 2;
        }
        else if (c == C_SQ) p = sc_sq(p + 1);
        else if (c == C_DQ) p = sc_dq(p + 1);
        else if (c == C_BQ) p = sc_bq(p + 1);
        else if (c == '$') p = sc_dollar(p);
        else ++p;
        if (sc_more) return p;
    }
    return p;
}

// W, a here-document's word, without its quotes into D: 1 if it had any
static int hd_unquote(char *w, char *d) {
    int q, c;
    q = 0;
    while ((c = *w)) {
        if (c == C_SQ || c == C_DQ) {
            q = 1;
            ++w;
            while (*w && *w != c) { *d = *w; ++d; ++w; }
            if (*w) ++w;
        }
        else if (c == C_BS && w[1]) { q = 1; *d = w[1]; ++d; w = w + 2; }
        else { *d = c; ++d; ++w; }
    }
    *d = 0;
    return q;
}

// Just past a newline at P: each here-document waiting for its body takes
// the lines up to its word. Where the next token is; 0 if the text ends
// first and more may come. FINAL: none will, and a body runs to the end.
static char *tk_bodies(char *p, int final) {
    char *ls, *lt, *q, *d;
    int k, h, n;
    k = 0;
    while (k < npend) {
        h = hd_pend[k];
        hd_o[h] = p - usrc;
        d = hd_d[h];
        n = ustrlen(d);
        while (1) {
            ls = p;
            lt = p;
            if (hd_dash[h]) while (*lt == C_TAB) ++lt;
            q = lt;
            while (*q && *q != C_NL) ++q;
            if (q - lt == n && !ustrncmp(lt, d, n)) { hd_n[h] = ls - usrc - hd_o[h]; p = *q ? q + 1 : q; break; }
            if (!*q) {
                if (!final) return 0;
                // ended by the end of the text: as ash and bash take it
                hd_n[h] = q - usrc - hd_o[h];
                p = q;
                break;
            }
            p = q + 1;
        }
        ++k;
    }
    npend = 0;
    return p;
}

// A command read a line at a time (sh_loop: an if ... fi of 4,000 lines
// in a configure script) is the last text with one line more, so tk_scan
// goes on from the last line it started with nothing open (no quote, no
// here-document waiting for its body), the tokens and words before it kept,
// rather than from the start: before 2026-12-26 pcre2's configure had
// 414 MB scanned for its 678 KB. rs_go: go on from rs_* (sh_unit says).
static int rs_go;
static int rs_off, rs_tn, rs_wused, rs_hdn;

// usrc into tokens: 0, TK_MORE, TK_OPEN, or -1 (no memory). FINAL: there
// is no more text to come, so what is open at the end is said to be.
static int tk_scan(int final) {
    char *p, *e, *w;
    int c, op, l, n, h, wj, wsq, wdq;
    npend = 0; sc_more = 0;
    if (rs_go) { p = usrc + rs_off; tn = rs_tn; wused = rs_wused; hdn = rs_hdn; }
    else { p = usrc; tn = 0; wused = 0; hdn = 0; rs_off = 0; rs_tn = 0; rs_wused = 0; rs_hdn = 0; }
    while (*p) {
        c = *p;
        if (sh_blank(c)) { ++p; continue; }
        if (c == C_BS && p[1] == C_NL) { p = p + 2; if (!*p) sc_more = 2; continue; }
        if (c == '#') { while (*p && *p != C_NL) ++p; continue; }
        if (c == C_NL) {
            if (tk_add(TK_OP, OP_NL, p - usrc, p + 1 - usrc, 0) < 0) return 0 - 1;
            ++p;
            if (npend && !(p = tk_bodies(p, final))) return TK_MORE;
            // a line's start with nothing open: where the next scan of
            // this text with more after it may go on from
            if (!npend) { rs_off = p - usrc; rs_tn = tn; rs_wused = wused; rs_hdn = hdn; }
            continue;
        }
        if (sh_opchar(c)) {
            l = 1;
            if (c == '|') { op = OP_PIPE; if (p[1] == '|') { op = OP_OR; l = 2; } }
            else if (c == '&') { op = OP_AMP; if (p[1] == '&') { op = OP_AND; l = 2; } }
            else if (c == ';') { op = OP_SEMI; if (p[1] == ';') { op = OP_DSEMI; l = 2; } }
            else if (c == '(') op = OP_LP;
            else if (c == ')') op = OP_RP;
            else if (c == '<') {
                op = OP_LESS;
                if (p[1] == '<' && p[2] == '<') { op = OP_TLESS; l = 3; }
                else if (p[1] == '<') { op = OP_DLESS; l = 2; if (p[2] == '-') { op = OP_DLESSDASH; l = 3; } }
                else if (p[1] == '&') { op = OP_LESSAND; l = 2; }
                else if (p[1] == '>') { op = OP_LESSGREAT; l = 2; }
            }
            else {
                op = OP_GREAT;
                if (p[1] == '>') { op = OP_DGREAT; l = 2; }
                else if (p[1] == '&') { op = OP_GREATAND; l = 2; }
                else if (p[1] == '|') { op = OP_CLOBBER; l = 2; }
            }
            if (tk_add(TK_OP, op, p - usrc, p + l - usrc, 0) < 0) return 0 - 1;
            p = p + l;
            continue;
        }
        sc_more = 0;
        e = sc_word(p);
        if (sc_more == 1) return final ? TK_OPEN : TK_MORE;
        if (sc_more == 2 && !final) return TK_MORE;
        sc_more = 0;
        n = e - p;
        w = wpool + wused;
        // the word, less the \ NEWLINEs that continue it (not in '...')
        l = 0; wj = 0; wsq = 0; wdq = 0;
        while (l < n) {
            if (!wsq && p[l] == C_BS && l + 1 < n) {
                if (p[l + 1] != C_NL) { w[wj] = p[l]; w[wj + 1] = p[l + 1]; wj = wj + 2; }
                l = l + 2;
                continue;
            }
            if (p[l] == C_SQ && !wdq) wsq = !wsq;
            else if (p[l] == C_DQ && !wsq) wdq = !wdq;
            w[wj] = p[l];
            ++wj;
            ++l;
        }
        w[wj] = 0;
        wused = wused + wj + 1;
        if (sh_digits(w) && (*e == '<' || *e == '>')) {
            if (tk_add(TK_IONUM, sh_atoi(w), p - usrc, e - usrc, w) < 0) return 0 - 1;
        }
        else {
            if (tk_add(TK_WORD, 0, p - usrc, e - usrc, w) < 0) return 0 - 1;
            // the word after << : a here-document, its body after the next newline
            if (tn >= 2 && tk_t[tn - 2] == TK_OP && (tk_v[tn - 2] == OP_DLESS || tk_v[tn - 2] == OP_DLESSDASH)) {
                if (hdn >= HD_MAX) { ufprintf(STDERR, "sh: more than %d here-documents in one command\n", HD_MAX); return 0 - 1; }
                h = hdn; ++hdn;
                hd_d[h] = wpool + wused;
                hd_q[h] = hd_unquote(w, hd_d[h]);
                wused = wused + ustrlen(hd_d[h]) + 1;
                hd_dash[h] = tk_v[tn - 2] == OP_DLESSDASH;
                hd_o[h] = 0; hd_n[h] = 0;
                tk_v[tn - 1] = h;      // the word names its document
                hd_pend[npend] = h; ++npend;
            }
        }
        p = e;
    }
    if (npend) {
        if (!final) return TK_MORE;
        p = tk_bodies(p, 1);
    }
    if (sc_more == 2 && !final) return TK_MORE;
    return 0;
}

// ---- variables ----
//
// "NAME=VALUE", each its own block, with flags: V_EXPORT puts it in the
// environment of what the shell starts. The environment the shell was
// given (execve's: an SSH login's TERM, HOME ...) is its exported
// variables to begin with. PATH is where a command is looked for.
enum { V_EXPORT = 1, V_RO = 2 };
static int v_force;        // sv_back putting a value back: readonly does not stop it
static char **sh_vars;
static int *sh_vfl;
static int nvars, vcap;
static int env_dirty;            // what spawn hands on is not the exported variables now
static char *sh_pathdef = "/bin:/usr/bin:/usr/games/bin";
static char ifs_def[4];          // space, tab, newline

static char **sh_pos;            // $1 ...: the script's arguments, -c's, a function's
static int sh_npos;
static char **pos_blk;           // sh_pos's block when the shell made it (set, a function), to free
static int last_bg;              // $!
static int opt_e, opt_x, opt_u, opt_f;   // set -e -x -u -f
static int opt_n, opt_v, opt_C, opt_a, opt_pf;   // set -n -v -C -a, -o pipefail

// "NAME=VALUE" S's VALUE when its NAME is the N characters at NAME, else 0
static char *sh_isvar(char *s, char *name, int n) {
    int k;
    k = 0;
    while (k < n && s[k] == name[k]) ++k;
    if (k == n && s[k] == '=') return s + k + 1;
    return 0;
}

static int v_find(char *name, int n) {
    int i;
    i = 0;
    while (i < nvars) { if (sh_isvar(sh_vars[i], name, n)) return i; ++i; }
    return 0 - 1;
}

static char *v_get(char *name, int n) {
    int i;
    if ((i = v_find(name, n)) < 0) return 0;
    return sh_vars[i] + n + 1;
}

// ---- what ( ... ) and $(...) change, and put back ----
//
// A subshell that runs in this shell changes the shell's own variables
// and functions; at its end they must be as they were. Until 2026-12-26
// sv_snapshot copied all of them on the way in (some 340 ms at 20 MHz with
// a configure script's 800 variables: ash's fork is 70), and copied them
// back. Now it only notes where the journal is: the first change in it to
// each variable or function (sj_var, sj_fn) puts how it was there, and
// sv_restore undoes the journal back to its mark. Each open snapshot has a
// serial (sj_ser); a variable's stamp (sh_vjs) says the serial it was last
// noted for, so a loop that sets one a thousand times notes it once.
static int sj_ser, sj_next;
static int *sh_vjs;
static char **sj_name;
static char **sj_old;      // "NAME=VALUE" (a function: its text), 0 if there was none
static int *sj_flg;        // its flags (a function: its line)
static int *sj_kind;       // 0 a variable, 1 a function
static int sj_n, sj_cap;

static int sj_room() {
    char **a, **b;
    int *f, *k, c, i;
    if (sj_n < sj_cap) return 0;
    c = sj_cap ? sj_cap * 2 : 64;
    a = (char **)ualloc(c * sizeof(char *));
    b = (char **)ualloc(c * sizeof(char *));
    f = (int *)ualloc(c * sizeof(int));
    k = (int *)ualloc(c * sizeof(int));
    if (!a || !b || !f || !k) { if (a) free(a); if (b) free(b); if (f) free(f); if (k) free(k); return 0 - 1; }
    i = 0;
    while (i < sj_n) { a[i] = sj_name[i]; b[i] = sj_old[i]; f[i] = sj_flg[i]; k[i] = sj_kind[i]; ++i; }
    if (sj_cap) { free(sj_name); free(sj_old); free(sj_flg); free(sj_kind); }
    sj_name = a; sj_old = b; sj_flg = f; sj_kind = k; sj_cap = c;
    return 0;
}

// variable NAME (N), at I (-1: there is none), about to change in an open snapshot
static void sj_var(char *name, int n, int i) {
    if (!sj_ser || (i >= 0 && sh_vjs[i] == sj_ser) || sj_room() < 0) return;
    sj_kind[sj_n] = 0;
    sj_name[sj_n] = sh_dup(name, n);
    sj_old[sj_n] = i >= 0 ? sh_dup(sh_vars[i], ustrlen(sh_vars[i])) : 0;
    sj_flg[sj_n] = i >= 0 ? sh_vfl[i] : 0;
    ++sj_n;
    if (i >= 0) sh_vjs[i] = sj_ser;
}

static int v_room() {
    char **a;
    int *f, *j;
    int c, i;
    if (nvars < vcap) return 0;
    c = vcap ? vcap * 2 : 64;
    a = (char **)ualloc(c * sizeof(char *));
    f = ualloc(c * sizeof(int));
    j = ualloc(c * sizeof(int));
    if (!a || !f || !j) { if (a) free(a); if (f) free(f); if (j) free(j); return 0 - 1; }
    i = 0;
    while (i < nvars) { a[i] = sh_vars[i]; f[i] = sh_vfl[i]; j[i] = sh_vjs[i]; ++i; }
    if (sh_vars) { free(sh_vars); free(sh_vfl); free(sh_vjs); }
    sh_vars = a; sh_vfl = f; sh_vjs = j; vcap = c;
    return 0;
}

// >0 while command runs a builtin (command eval ...): a special builtin's
// errors do not end the shell then, as POSIX has it (its specialness is
// gone). sh_rofail: an assignment was refused (read only) since it was 0.
static int cmd_soft;
static int sh_rofail;

// NAME (N characters) set to VALUE, its flags kept. 1 if it could not be.
static int sh_setvar(char *name, int n, char *value) {
    char *s;
    int i, vl;
    // readonly: refused, and a script ends (2), as POSIX's shell does
    if (!v_force && (i = v_find(name, n)) >= 0 && (sh_vfl[i] & V_RO)) {
        sh_ep(); ufprintf(STDERR, "%.*s: is read only\n", n, name);
        sh_rofail = 1;
        if (!interactive && !cmd_soft) { sh_exiting = 1; sh_status = 2; }
        return 1;
    }
    if (n == 4 && name[0] == 'P' && name[1] == 'A' && name[2] == 'T' && name[3] == 'H') hs_clear();
    if (n == 3 && name[0] == 'P' && name[1] == 'S' && !ps_def) { if (name[2] == '1') ps1_user = 1; if (name[2] == '2') ps2_user = 1; }
    vl = ustrlen(value);
    if (!(s = (char *)ualloc(n + vl + 2))) { ufprintf(STDERR, "sh: no memory for a variable\n"); return 1; }
    memcpy(s, name, n);
    s[n] = '=';
    memcpy(s + n + 1, value, vl + 1);
    if ((i = v_find(name, n)) >= 0) {
        sj_var(name, n, i);
        free(sh_vars[i]);
        sh_vars[i] = s;
        if (opt_a) sh_vfl[i] = sh_vfl[i] | V_EXPORT;
        if (sh_vfl[i] & V_EXPORT) env_dirty = 1;
        return 0;
    }
    if (v_room() < 0) { ufprintf(STDERR, "sh: no memory for a variable\n"); free(s); return 1; }
    sj_var(name, n, 0 - 1);
    sh_vars[nvars] = s;
    sh_vfl[nvars] = opt_a ? V_EXPORT : 0;
    sh_vjs[nvars] = sj_ser;
    if (opt_a) env_dirty = 1;
    ++nvars;
    return 0;
}

static void v_unset(int i) {
    int n;
    n = 0;
    while (sh_vars[i][n] != '=') ++n;
    sj_var(sh_vars[i], n, i);
    if (sh_vfl[i] & V_EXPORT) env_dirty = 1;
    free(sh_vars[i]);
    --nvars;
    sh_vars[i] = sh_vars[nvars];
    sh_vfl[i] = sh_vfl[nvars];
    sh_vjs[i] = sh_vjs[nvars];
}

// variable I's flags F, noted first
static void v_flags(int i, int f) {
    int n;
    n = 0;
    while (sh_vars[i][n] != '=') ++n;
    sj_var(sh_vars[i], n, i);
    sh_vfl[i] = f;
    env_dirty = 1;
}

// what execve gave: this shell's exported variables. PATH: a script's
// and sh -c's is the one given (KEEP), as POSIX's shell keeps it, so a
// ./configure run with Busybox's tools first on PATH has them in the shell
// it runs itself again in (exec); the prompt's and a login's start at the
// shell's own, as they always did, and so does one given none
static void v_import(int keep) {
    char **e;
    char *p;
    char *s;
    int n;
    e = uenviron();
    while (e && *e) {
        s = *e;
        n = 0;
        while (s[n] && s[n] != '=') ++n;
        if (s[n] == '=' && n && sh_namechar(s[0], 1)) {
            if (!sh_setvar(s, n, s + n + 1)) sh_vfl[v_find(s, n)] = V_EXPORT;
        }
        ++e;
    }
    if (!keep || !(p = v_get("PATH", 4)) || !*p) {
        sh_setvar("PATH", 4, sh_pathdef);
        sh_vfl[v_find("PATH", 4)] = V_EXPORT;
    }
    env_dirty = 1;
}

// The shell's arguments, POSIX's:
//   sh [-aCefinuvx] [-o NAME]... [+aCefnuvx] [+o NAME]... [-p] [--run LINE]...
//      [-c CMD [NAME [ARG...]] | -s [ARG...] | [--] SCRIPT [ARG...]]
// -c: CMD's commands and nothing more, NAME its $0 and the ARGs $1...;
// -s: commands from fd 0, the ARGs $1...; -i: interactive whatever fd 0 is;
// the letters and -o names are set's. -p (C4IX's): the prompt on the input
// line (the desktop's Terminal). --run LINE, as often as wanted: lines run
// first, as if typed at the prompt (init --desktop: "desktop &", then
// "top"). Until 2026-12-26 that was -e LINE, which POSIX's -e (errexit)
// now is; `-e LINE` from an older init is still taken so when LINE is not a
// file and no -c follows. sa_* say what was found.
enum { SA_RUNS = 16 };
static int sa_s, sa_i, sa_p, sa_k, sa_nrun, sa_bad;
static char *sa_run[SA_RUNS];

static void sh_args_parse(int argc, char **argv) {
    char *a;
    int k, j, c, on, *o, st[4];
    k = 1;
    while (k < argc) {
        a = argv[k];
        if (!ustrcmp(a, "--")) { ++k; break; }
        if (!ustrcmp(a, "--run") && k + 1 < argc) { if (sa_nrun < SA_RUNS) { sa_run[sa_nrun] = argv[k + 1]; ++sa_nrun; } k = k + 2; continue; }
        if (!ustrcmp(a, "-p")) { sa_p = 1; ++k; continue; }
        if ((a[0] != '-' && a[0] != '+') || !a[1]) break;
        on = a[0] == '-';
        if (a[1] == 'o' && !a[2]) {
            if (k + 1 >= argc || opt_byname(argv[k + 1], on) < 0) { ufprintf(STDERR, "sh: %s %s: no such option\n", a, k + 1 < argc ? argv[k + 1] : ""); sa_bad = 1; return; }
            k = k + 2;
            continue;
        }
        // an older init's -e LINE (above)
        if (!ustrcmp(a, "-e") && k + 1 < argc && argv[k + 1][0] != '-' && ustat(argv[k + 1], st) < 0) {
            j = k + 2;
            while (j < argc && ustrcmp(argv[j], "-c")) ++j;
            if (j >= argc) { if (sa_nrun < SA_RUNS) { sa_run[sa_nrun] = argv[k + 1]; ++sa_nrun; } k = k + 2; continue; }
        }
        j = 1;
        while ((c = a[j])) {
            if (c == 'c' && on) sa_c = 1;
            else if (c == 's' && on) sa_s = 1;
            else if (c == 'i' && on) sa_i = 1;
            else if ((o = opt_ref(c))) *o = on;
            else { ufprintf(STDERR, "sh: %c%c: no such option\n", a[0], c); sa_bad = 1; return; }
            ++j;
        }
        ++k;
    }
    sa_k = k;
}

// The files a shell reads first (plan-shell M7, D7): a login shell (its
// name begins with -) /etc/profile and then $HOME/.profile; an interactive
// one the file $ENV names (its parameters expanded), as POSIX's. A script
// and sh -c read nothing, so they start as fast as before.
static int bi_dot(char **argv, int argc);
static void sh_source(char *path) {
    char *av[3];
    int st[4];
    if (!path || !*path || ustat(path, st) < 0 || st[0] != 2) return;
    av[0] = "."; av[1] = path; av[2] = 0;
    bi_dot(av, 2);
}
static void sh_startfiles(int argc, char **argv) {
    char p[PATHW], *h, *e, *r;
    if (argv[0][0] == '-') {
        sh_source("/etc/profile");
        if ((h = v_get("HOME", 4)) && upathjoin(p, PATHW, h, ".profile") >= 0) sh_source(p);
    }
    if (interactive && (e = v_get("ENV", 3)) && *e && x_init() == 0 && (r = x_str(e, e + ustrlen(e), XF_INQ))) {
        sh_source(r);
        free(r);
    }
}

// The variables a POSIX shell sets itself: IFS, and the prompts' PS1 PS2
// PS4 where not given (the prompt shown is still the shell's own,
// c4ix@NAME:DIR$, whatever PS1 says); PPID when first asked for (sh_ppid),
// which saves every shell's start a walk of the task list.
static void sh_ppid() {
    int t[24], i, me;
    me = getpid();
    i = 0;
    while (utaskinfo(i, t) == 1) {
        if (t[0] == me) { sh_setvar("PPID", 4, sh_num(t[1])); return; }
        ++i;
    }
    sh_setvar("PPID", 4, "0");
}
static void sh_defaults() {
    if (v_find("IFS", 3) < 0) sh_setvar("IFS", 3, ifs_def);
    ps_def = 1;
    if (v_find("PS1", 3) < 0) sh_setvar("PS1", 3, "$ ");
    if (v_find("PS2", 3) < 0) sh_setvar("PS2", 3, "> ");
    ps_def = 0;
    if (v_find("PS4", 3) < 0) sh_setvar("PS4", 3, "+ ");
}

// a script or sh -c, and not a login shell (argv[0] '-'): v_import's KEEP
static int sh_keeps_path(int argc, char **argv) {
    if (argv[0][0] == '-') return 0;
    if (sa_c) return 1;
    return !sa_s && sa_k < argc;
}

// a login shell (its name starts with '-': su -, login, an SSH server):
// USER, LOGNAME and HOME are its user's, from /etc/passwd, where whoever
// started it did not say
static void v_login() {
    char *u, *f, *t;
    int k;
    u = pw_nameof(ugeteuid(), 0);
    if (v_find("USER", 4) < 0) { sh_setvar("USER", 4, u); sh_vfl[v_find("USER", 4)] = V_EXPORT; }
    if (v_find("LOGNAME", 7) < 0) { sh_setvar("LOGNAME", 7, u); sh_vfl[v_find("LOGNAME", 7)] = V_EXPORT; }
    if (v_find("HOME", 4) < 0) {
        // NAME:PASSWORD:UID:GID:GECOS:HOME:SHELL, the text c4ix_pw.h read
        k = ustrlen(u);
        f = pw_text;
        while (*f && (ustrncmp(f, u, k) || f[k] != ':')) { while (*f && *f != 10) ++f; if (*f) ++f; }
        k = 0;
        while (*f && *f != 10 && k < 5) { if (*f == ':') ++k; ++f; }
        t = f;
        while (*t && *t != ':' && *t != 10) ++t;
        if (t > f) { k = *t; *t = 0; sh_setvar("HOME", 4, f); *t = k; sh_vfl[v_find("HOME", 4)] = V_EXPORT; }
    }
    env_dirty = 1;
}

// NAME= at the word's start, unquoted (a quote is not a name's): NAME's length, or 0
static int sh_assign(char *w) {
    int k;
    if (!sh_namechar(w[0], 1)) return 0;
    k = 1;
    while (sh_namechar(w[k], 0)) ++k;
    return w[k] == '=' ? k : 0;
}

// ---- saved values: NAME=V before a builtin or a function, local ----
//
// The value a variable had, put back when what changed it for a while ends.
static char **sv_name;    // SV_MAX each, from the heap (sh_tables): NAME
static char **sv_old;     // "NAME=VALUE" as it was, or 0: it was not set
static int *sv_flg;
static int sv_top;

static int sv_push(char *name, int n) {
    int i;
    if (sv_top >= SV_MAX) { ufprintf(STDERR, "sh: more than %d variables set for a while\n", SV_MAX); return 1; }
    if (!(sv_name[sv_top] = sh_dup(name, n))) return 1;
    sv_old[sv_top] = 0;
    sv_flg[sv_top] = 0;
    if ((i = v_find(name, n)) >= 0) {
        sv_old[sv_top] = sh_dup(sh_vars[i], ustrlen(sh_vars[i]));
        sv_flg[sv_top] = sh_vfl[i];
    }
    ++sv_top;
    return 0;
}

static void sv_back(int k) {
    char *nm;
    int i, n;
    nm = sv_name[k];
    n = ustrlen(nm);
    if (sv_old[k]) {
        v_force = 1;
        sh_setvar(nm, n, sv_old[k] + n + 1);
        v_force = 0;
        if ((i = v_find(nm, n)) >= 0) v_flags(i, sv_flg[k]);
        free(sv_old[k]);
    }
    else if ((i = v_find(nm, n)) >= 0) v_unset(i);
    free(nm);
}

// back to how it was at MARK
static void sv_pop(int mark) {
    while (sv_top > mark) { --sv_top; sv_back(sv_top); }
}

// those from FROM to TO put back, the ones above them kept (a local a builtin made)
static void sv_drop(int from, int to) {
    int k, j;
    k = to;
    while (k > from) { --k; sv_back(k); }
    j = from;
    k = to;
    while (k < sv_top) { sv_name[j] = sv_name[k]; sv_old[j] = sv_old[k]; sv_flg[j] = sv_flg[k]; ++j; ++k; }
    sv_top = j;
}

// ---- functions ----
//
// A function is its text, from its compound command to its redirections,
// split and run anew at each call (fn_call).
static char **fn_name;
static char **fn_text;
static int *fn_line;       // the line of the script its text begins at ($LINENO)
static int fn_cap;
static int nfns;
static int sh_curline();
static int fn_depth;
static int dot_depth;

static void sj_fn(int i, char *name) {
    if (!sj_ser || sj_room() < 0) return;
    sj_kind[sj_n] = 1;
    sj_name[sj_n] = sh_dup(name, ustrlen(name));
    sj_old[sj_n] = i >= 0 ? sh_dup(fn_text[i], ustrlen(fn_text[i])) : 0;
    sj_flg[sj_n] = i >= 0 ? fn_line[i] : 0;
    ++sj_n;
}

static int fn_find(char *name) {
    int i;
    i = 0;
    while (i < nfns) { if (!ustrcmp(fn_name[i], name)) return i; ++i; }
    return 0 - 1;
}

// the table twice as big: 0, or -1
static int fn_grow() {
    char **nn, **nt;
    int *nl, c, i;
    c = fn_cap ? fn_cap * 2 : FN_MIN;
    nn = (char **)ualloc(c * sizeof(char *));
    nt = (char **)ualloc(c * sizeof(char *));
    nl = (int *)ualloc(c * sizeof(int));
    if (!nn || !nt || !nl) { if (nn) free(nn); if (nt) free(nt); if (nl) free(nl); return 0 - 1; }
    i = 0;
    while (i < nfns) { nn[i] = fn_name[i]; nt[i] = fn_text[i]; nl[i] = fn_line[i]; ++i; }
    if (fn_cap) { free(fn_name); free(fn_text); free(fn_line); }
    fn_name = nn; fn_text = nt; fn_line = nl;
    fn_cap = c;
    return 0;
}

static int sh_lineat(int o);

static int fn_define(char *name, int o1, int o2) {
    char *t, *nm;
    int i;
    if (!(t = sh_dup(usrc + o1, o2 - o1))) { ufprintf(STDERR, "sh: no memory for function %s\n", name); return 1; }
    if ((i = fn_find(name)) >= 0) { sj_fn(i, name); free(fn_text[i]); fn_text[i] = t; fn_line[i] = sh_lineat(o1); return 0; }
    if (nfns >= fn_cap && fn_grow() < 0) { ufprintf(STDERR, "sh: no memory for function %s\n", name); free(t); return 1; }
    if (!(nm = sh_dup(name, ustrlen(name)))) { free(t); return 1; }
    sj_fn(0 - 1, name);
    fn_name[nfns] = nm;
    fn_text[nfns] = t;
    fn_line[nfns] = sh_lineat(o1);
    ++nfns;
    return 0;
}

static void fn_unset(int i) {
    sj_fn(i, fn_name[i]);
    free(fn_name[i]);
    free(fn_text[i]);
    --nfns;
    fn_name[i] = fn_name[nfns];
    fn_text[i] = fn_text[nfns];
    fn_line[i] = fn_line[nfns];
}

// A copy of one command's argv, out of the pool the next command reuses.
// The child gets the kernel's own copy at spawn (sys.c), so only a
// background job keeps this one, as its name in the job list.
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

// $1 ... from now ARGV's N, in a block of the shell's: 1 for no memory
static int pos_set(char **argv, int n) {
    char **a;
    if (!(a = sh_dup_argv(argv, n))) { ufprintf(STDERR, "sh: out of memory\n"); return 1; }
    if (pos_blk) free(pos_blk);
    pos_blk = a;
    sh_pos = a;
    sh_npos = n;
    return 0;
}

// ---- a subshell's leaving things as they were ----
//
// ( list ) and $(...) run in the shell itself: what they change of its
// variables, functions, $1 ..., options and directory is put back after,
// as a forked subshell would have left them alone.
enum { SN_N = 16 };
// the journal undone back to MARK: each variable and function as it was
static void sj_undo(int mark) {
    char *v;
    int i, n, k;
    while (sj_n > mark) {
        --sj_n;
        v = sj_old[sj_n];
        n = ustrlen(sj_name[sj_n]);
        if (sj_kind[sj_n] == 0) {
            i = v_find(sj_name[sj_n], n);
            if (!v) { if (i >= 0) { k = sj_ser; sj_ser = 0; v_unset(i); sj_ser = k; } }
            else {
                if (i < 0) {
                    if (v_room() == 0) { sh_vars[nvars] = v; sh_vfl[nvars] = sj_flg[sj_n]; sh_vjs[nvars] = 0; ++nvars; v = 0; }
                }
                else { free(sh_vars[i]); sh_vars[i] = v; sh_vfl[i] = sj_flg[sj_n]; sh_vjs[i] = 0; v = 0; }
                if (v) free(v);
            }
            if (n == 4 && !ustrcmp(sj_name[sj_n], "PATH")) hs_clear();
        }
        else {
            i = fn_find(sj_name[sj_n]);
            if (!v) {
                if (i >= 0) { free(fn_name[i]); free(fn_text[i]); --nfns; fn_name[i] = fn_name[nfns]; fn_text[i] = fn_text[nfns]; fn_line[i] = fn_line[nfns]; }
            }
            else if (i >= 0) { free(fn_text[i]); fn_text[i] = v; fn_line[i] = sj_flg[sj_n]; }
            else if (nfns < fn_cap || fn_grow() == 0) { fn_name[nfns] = sj_name[sj_n]; sj_name[sj_n] = 0; fn_text[nfns] = v; fn_line[nfns] = sj_flg[sj_n]; ++nfns; }
            else free(v);
        }
        if (sj_name[sj_n]) free(sj_name[sj_n]);
    }
    env_dirty = 1;
}

// What a subshell run in this shell (( ... ), $(...)) will put back: the
// journal's mark, $1..., the directory, the options, exit's state, the
// locals' stack. 0 if there was not the memory.
static int *sv_snapshot() {
    int *b;
    char *cwd;
    if (!(b = ualloc(SN_N * sizeof(int)))) return 0;
    if (!(cwd = (char *)ualloc(PATHW))) { free(b); return 0; }
    if (ugetcwd(cwd, PATHW) <= 0) cwd[0] = 0;
    b[0] = sj_n; b[3] = sj_ser;
    ++sj_next;
    sj_ser = sj_next;
    b[1] = 0; b[2] = 0; b[4] = 0; b[5] = 0;
    b[6] = (int)sh_pos; b[7] = sh_npos; b[8] = (int)pos_blk;
    b[9] = (int)cwd;
    b[10] = opt_e + 2 * opt_x + 4 * opt_u + 8 * opt_f + 16 * opt_n + 32 * opt_v + 64 * opt_C + 128 * opt_a + 256 * opt_pf;
    b[11] = sh_exiting; b[12] = sh_status;
    b[13] = sv_top; b[14] = 0; b[15] = 0;
    // $1 ... the subshell's own, to change as it likes
    pos_blk = 0;
    if (sh_npos) pos_set(sh_pos, sh_npos);
    return b;
}

static void sv_restore(int *b) {
    if (!b) return;
    sv_pop(b[13]);
    sj_undo(b[0]);
    sj_ser = b[3];
    if (pos_blk) free(pos_blk);
    sh_pos = (char **)b[6]; sh_npos = b[7]; pos_blk = (char **)b[8];
    if (((char *)b[9])[0]) uchdir((char *)b[9]);
    free((char *)b[9]);
    opt_e = b[10] & 1; opt_x = (b[10] >> 1) & 1; opt_u = (b[10] >> 2) & 1; opt_f = (b[10] >> 3) & 1;
    opt_n = (b[10] >> 4) & 1; opt_v = (b[10] >> 5) & 1; opt_C = (b[10] >> 6) & 1; opt_a = (b[10] >> 7) & 1; opt_pf = (b[10] >> 8) & 1;
    sh_exiting = b[11]; sh_status = b[12];
    free(b);
}

// ---- patterns ----
//
// * any run of characters, ? any one, [abc] [a-z] [!a-z] one of a set. M
// beside the pattern P has a byte for each of its characters, nonzero for
// a quoted one, which is itself only: "*".c is *.c literally.
static int br_len;

// the [ at P against C: 1 it is in the set, 0 not, -1 no ] ends it (a [ is a [)
// C is in the class NAME (N characters) of a [[:NAME:]]: POSIX's twelve, in ASCII
static int br_class(char *nm, int n, int c) {
    int up, lo, dg, sp;
    up = c >= 'A' && c <= 'Z';
    lo = c >= 'a' && c <= 'z';
    dg = c >= '0' && c <= '9';
    sp = c == ' ' || (c >= 9 && c <= 13);
    if (n == 5 && !ustrcmp_n(nm, "alpha", 5)) return up || lo;
    if (n == 5 && !ustrcmp_n(nm, "digit", 5)) return dg;
    if (n == 5 && !ustrcmp_n(nm, "alnum", 5)) return up || lo || dg;
    if (n == 5 && !ustrcmp_n(nm, "upper", 5)) return up;
    if (n == 5 && !ustrcmp_n(nm, "lower", 5)) return lo;
    if (n == 5 && !ustrcmp_n(nm, "space", 5)) return sp;
    if (n == 5 && !ustrcmp_n(nm, "blank", 5)) return c == ' ' || c == C_TAB;
    if (n == 5 && !ustrcmp_n(nm, "punct", 5)) return c > 32 && c < 127 && !up && !lo && !dg;
    if (n == 5 && !ustrcmp_n(nm, "print", 5)) return c >= 32 && c < 127;
    if (n == 5 && !ustrcmp_n(nm, "graph", 5)) return c > 32 && c < 127;
    if (n == 5 && !ustrcmp_n(nm, "cntrl", 5)) return c < 32 || c == 127;
    if (n == 6 && !ustrcmp_n(nm, "xdigit", 6)) return dg || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    return 0;
}

static int sh_bracket(char *p, char *m, int c) {
    int i, neg, ok, start, k;
    i = 1;
    neg = 0;
    if ((p[i] == '!' || p[i] == '^') && !m[i]) { neg = 1; ++i; }
    start = i;
    ok = 0;
    while (p[i] && !(p[i] == ']' && !m[i] && i > start)) {
        // [:NAME:]
        if (p[i] == '[' && p[i + 1] == ':' && !m[i] && !m[i + 1]) {
            k = i + 2;
            while (p[k] && !(p[k] == ':' && p[k + 1] == ']')) ++k;
            if (p[k]) {
                if (br_class(p + i + 2, k - i - 2, c)) ok = 1;
                i = k + 2;
                continue;
            }
        }
        if (p[i + 1] == '-' && !m[i + 1] && p[i + 2] && !(p[i + 2] == ']' && !m[i + 2])) {
            if (c >= (p[i] & 255) && c <= (p[i + 2] & 255)) ok = 1;
            i = i + 3;
        }
        else {
            if (c == (p[i] & 255)) ok = 1;
            ++i;
        }
    }
    if (!p[i]) return 0 - 1;
    br_len = i + 1;
    return neg ? !ok : ok;
}

// P (its mask M) against S. An unquoted \ in P (one an expansion gave:
// a='\*'; case x in $a) makes the next character itself, as ash and bash
// take it (since 2026-12-27)
static int sh_match(char *p, char *m, char *s) {
    int r;
    while (*p) {
        if (*p == C_BS && !*m && p[1]) {
            if (p[1] != *s) return 0;
            p = p + 2; m = m + 2; ++s;
            continue;
        }
        if (*p == '*' && !*m) {
            while (*p == '*' && !*m) { ++p; ++m; }
            if (!*p) return 1;
            while (*s) { if (sh_match(p, m, s)) return 1; ++s; }
            return sh_match(p, m, s);
        }
        if (!*s) return 0;
        if (*p == '?' && !*m) { ++p; ++m; ++s; continue; }
        if (*p == '[' && !*m) {
            r = sh_bracket(p, m, *s & 255);
            if (r >= 0) {
                if (!r) return 0;
                p = p + br_len; m = m + br_len; ++s;
                continue;
            }
        }
        if (*p != *s) return 0;
        ++p; ++m; ++s;
    }
    return !*s;
}

// a wildcard in W's first N characters: an unquoted * or ?, or a [ that a ] closes
static int sh_wild(char *w, char *m, int n) {
    int i;
    i = 0;
    while (i < n && w[i]) {
        if (!m[i] && (w[i] == '*' || w[i] == '?')) return 1;
        if (!m[i] && w[i] == '[' && sh_bracket(w + i, m + i, 0) >= 0) return 1;
        ++i;
    }
    return 0;
}

// ---- wildcards ----
//
// A word with a wildcard becomes the names it matches, sorted, as sh does
// it: rm /build/bin/*, cat *.txt, ls /usr/*/x (since plan-shell M5, in any
// component). A name starting with '.' is matched only by a pattern that
// does too. No match leaves the word as written, so a command can say
// what it could not find. The names live in a pool kept while the command
// runs; a background job copies its own (sh_dup_argv).
static char *glob_pool;
static int glob_used;

// Expand WORD (its MASK) into argv from K, up to MAX. Returns how many it added.
static int glob_cap;
static int g_grow(int need) {
    char *nb;
    int c, i;
    c = glob_cap * 2;
    while (glob_used + need > c) c = c * 2;
    if (!(nb = (char *)ualloc(c))) return 0 - 1;
    i = 0;
    while (i < glob_used) { nb[i] = glob_pool[i]; ++i; }
    x_rebase(glob_pool, glob_cap, nb);
    free(glob_pool);
    glob_pool = nb;
    glob_cap = c;
    return 0;
}

// The names for WORD's components from W (its MASK M) on, the directory so
// far in gl_path (L characters): matched, a component at a time, onto ARGV
// from *K. A component with no wildcard is taken as it is; one with a
// wildcard is matched against its directory's names, a name with a '.'
// first only by a component with one too.
static char gl_path[PATHW * 2];
static void gl_walk(char *w, char *mw, int l, char **argv, int *k, int max, char *word) {
    char comp[PATHW], cm[PATHW], name[NAME_MAX];
    char *t;
    int n, i, st[4], wild, need, j;
    while (*w == '/') { if (l < PATHW * 2 - 1) { gl_path[l] = '/'; ++l; } ++w; ++mw; }
    if (!*w) {
        // the path whole: it must be there
        gl_path[l] = 0;
        if (ulstat2(gl_path, st, 1) < 0) return;
        need = l + 1;
        if (glob_used + need > glob_cap && g_grow(need) < 0) { ufprintf(STDERR, "sh: no memory for the names %s matches\n", word); return; }
        if (*k >= max) return;
        t = glob_pool + glob_used;
        ustrcpy(t, gl_path);
        glob_used = glob_used + need;
        argv[*k] = t;
        ++*k;
        return;
    }
    n = 0;
    while (w[n] && w[n] != '/') ++n;
    if (n >= PATHW) return;
    i = 0;
    while (i < n) { comp[i] = w[i]; cm[i] = mw[i]; ++i; }
    comp[n] = 0;
    cm[n] = 1;
    wild = sh_wild(comp, cm, n);
    if (!wild) {
        // as it is, an unquoted \ (an expansion's) making the next itself
        if (l + n >= PATHW * 2 - 1) return;
        i = 0;
        j = 0;
        while (i < n) {
            if (comp[i] == C_BS && !cm[i] && i + 1 < n) ++i;
            gl_path[l + j] = comp[i];
            ++i; ++j;
        }
        gl_walk(w + n, mw + n, l + j, argv, k, max, word);
        return;
    }
    gl_path[l] = 0;
    i = 0;
    while (*k < max && udirent(l ? gl_path : ".", i, name) >= 0) {
        ++i;
        if (name[0] == '.' && comp[0] != '.') continue;
        if (!sh_match(comp, cm, name)) continue;
        j = ustrlen(name);
        if (l + j >= PATHW * 2 - 1) continue;
        ustrcpy(gl_path + l, name);
        // more components: only through a directory
        if (w[n] && (ustat(gl_path, st) < 0 || st[0] != 1)) continue;
        gl_walk(w + n, mw + n, l + j, argv, k, max, word);
        gl_path[l] = 0;
    }
}

// WORD (its MASK) as the names its wildcards match, in any of its
// components (/tmp/d*/f, */*.c), sorted, onto ARGV from K (up to MAX):
// how many it added, 0 for none (the word is then kept as written)
static int sh_glob(char *word, char *mask, char **argv, int k, int max) {
    char *t;
    int i, j, start, kk;
    i = 0;
    while (word[i]) ++i;
    if (!sh_wild(word, mask, i)) return 0;
    if (!glob_pool) { if (!(glob_pool = (char *)ualloc(GLOB_POOL))) return 0; glob_cap = GLOB_POOL; }
    start = k;
    kk = k;
    gl_walk(word, mask, 0, argv, &kk, max, word);
    k = kk;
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
// kernel's unlink allows. A symbolic link goes itself, never what it
// names: rm -r of a link to a directory leaves the directory.

// DIR's contents, then DIR. How many could not be removed.
static int sh_rmtree(char *dir, int quiet) {
    char name[NAME_MAX], sub[PATHW];
    int i, r, bad, n;
    bad = 0;
    i = 0;
    while ((r = udirent(dir, i, name)) >= 0) {
        n = ustrlen(dir);
        if (n + ustrlen(name) + 2 > PATHW) { ++bad; ++i; continue; }
        ustrcpy(sub, dir);
        if (!(n == 1 && dir[0] == '/')) { sub[n] = '/'; sub[n + 1] = 0; }
        ustrcpy(sub + ustrlen(sub), name);
        if (r == 1) n = sh_rmtree(sub, quiet);
        else {
            n = uunlink(sub) < 0;
            if (n && !quiet) ufprintf(STDERR, "rm: cannot remove %s\n", sub);
        }
        // what went no longer takes index i; what stayed does
        if (n) { bad = bad + n; ++i; }
    }
    if (uunlink(dir) < 0) {
        if (!bad && !quiet) ufprintf(STDERR, "rm: cannot remove %s\n", dir);
        ++bad;
    }
    return bad;
}

static int sh_rm(char **argv, int argc) {
    int k, j, rec, quiet, bad, st[4];
    rec = 0; quiet = 0; bad = 0;
    k = 1;
    while (k < argc && argv[k][0] == '-' && argv[k][1]) {
        if (!ustrcmp(argv[k], "--")) { ++k; break; }
        j = 1;
        while (argv[k][j]) {
            if (argv[k][j] == 'r' || argv[k][j] == 'R') rec = 1;
            else if (argv[k][j] == 'f') quiet = 1;
            else if (argv[k][j] == 'i' || argv[k][j] == 'v') ;
            else { ufprintf(STDERR, "usage: rm [-r] [-f] PATH...\n"); return 1; }
            ++j;
        }
        ++k;
    }
    if (k == argc && !quiet) { ufprintf(STDERR, "usage: rm [-r] [-f] PATH...\n"); return 1; }
    while (k < argc) {
        if (rec && ulstat2(argv[k], st, 1) == 0 && st[0] == 1) { if (sh_rmtree(argv[k], quiet)) bad = 1; }
        else if (uunlink(argv[k]) < 0) {
            if (!quiet) {
                if (ustat(argv[k], st) == 0 && st[0] == 1) ufprintf(STDERR, "rm: %s is a directory with things in it: rm -r\n", argv[k]);
                else ufprintf(STDERR, "rm: cannot remove %s\n", argv[k]);
            }
            bad = 1;
        }
        ++k;
    }
    return quiet ? 0 : bad;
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
// generated program is found the same way.
static char resolved[PATHW];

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
        if (!(d = v_get("PATH", 4))) d = sh_pathdef;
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

// ---- jobs ----

//
// A program's status is POSIX's: its exit code's low 8 bits, or 128 and the
// signal that ended it (waitpid's st[1]). waitpid makes this shell a parent
// that reaps its own children (task.c, task_parent_is_user), so the jobs
// are reaped here: sh_reap, between commands, records each one that has
// ended, and `wait` gives its status after. Only an interactive shell says
// that a job started or ended, on stderr, as bash does; a script says
// nothing.
static int  job_pid[JOB_MAX];
static char *job_name[JOB_MAX];
static char **job_argv[JOB_MAX];   // sh_dup_argv's block, freed with the job
static int  job_done[JOB_MAX];     // it has ended, with job_st[] its status
static int  job_new[JOB_MAX];      // ... reaped at the prompt (sh_on_chld), not said yet
static int  job_st[JOB_MAX];
static int  njobs;

static int sh_wstatus(int *st) {
    if (st[1]) return 128 + (st[1] & 127);
    return st[0] & 255;
}

// PID waited for, its status; a task that is not this shell's child (the
// root archive's unpacker, which vfsload started) by uwait
static int sh_waitpid(int pid) {
    int st[2], r;
    st[0] = 0; st[1] = 0;
    if ((r = uwaitpid(pid, st, 0)) == pid) return sh_wstatus(st);
    r = uwait(pid);
    return r < 0 ? 127 : r & 255;
}

static int sh_jobof(int pid) {
    int i;
    i = 0;
    while (i < njobs) { if (job_pid[i] == pid) return i; ++i; }
    return 0 - 1;
}

static void sh_dropjob(int i) {
    free(job_argv[i]);
    while (i + 1 < njobs) {
        job_pid[i] = job_pid[i + 1]; job_name[i] = job_name[i + 1]; job_argv[i] = job_argv[i + 1];
        job_done[i] = job_done[i + 1]; job_st[i] = job_st[i + 1]; job_new[i] = job_new[i + 1];
        ++i;
    }
    --njobs;
}

// the jobs that have ended, recorded (and said, at a prompt)
static void sh_reap() {
    int st[2], r, i;
    if (!njobs) return;
    st[0] = 0; st[1] = 0;
    while ((r = uwaitpid(0 - 1, st, UWNOHANG)) > 0) {
        if ((i = sh_jobof(r)) >= 0 && !job_done[i]) {
            job_done[i] = 1;
            job_st[i] = sh_wstatus(st);
            if (interactive) ufprintf(STDERR, "[%d] done (%d) %s\n", i + 1, job_st[i], job_name[i]);
        }
        st[0] = 0; st[1] = 0;
    }
    i = 0;
    while (i < njobs) {
        if (job_new[i]) { job_new[i] = 0; if (interactive) ufprintf(STDERR, "[%d] done (%d) %s\n", i + 1, job_st[i], job_name[i]); }
        ++i;
    }
}

// SIGCHLD while an interactive shell waits at its prompt with jobs running
// (sh_loop): each job that has ended reaped now, its status kept and said
// before the next prompt. The kernel leaves a waitpid caller's children to
// it, and a zombie keeps all its memory until it is reaped: six 16 MB jobs
// that ended at a prompt held a 32 MB machine (test-c4ix-loadctl). Only
// there, where nothing else touches the jobs; between commands sh_reap does it.
static void sh_on_chld(int type, int sig, int mode, int a, int *bp, int *sp, int *returnpc) {
    int st[2], i;
    i = 0;
    while (i < njobs) {
        if (!job_done[i]) {
            st[0] = 0; st[1] = 0;
            if (uwaitpid(job_pid[i], st, UWNOHANG) == job_pid[i]) { job_done[i] = 1; job_st[i] = sh_wstatus(st); job_new[i] = 1; }
        }
        ++i;
    }
}

static void sh_addjob(int pid, char **av) {
    int i;
    last_bg = pid;
    sh_reap();
    // a full table forgets the jobs that have ended first
    i = 0;
    while (njobs >= JOB_MAX && i < njobs) { if (job_done[i]) sh_dropjob(i); else ++i; }
    if (njobs >= JOB_MAX) { ufprintf(STDERR, "sh: too many jobs\n"); free(av); return; }
    job_pid[njobs] = pid;
    job_name[njobs] = av[0];
    job_argv[njobs] = av;
    job_done[njobs] = 0;
    job_new[njobs] = 0;
    job_st[njobs] = 0;
    ++njobs;
    if (interactive) ufprintf(STDERR, "[%d] started %d %s\n", njobs, pid, av[0]);
}

static void sh_jobs() {
    int i;
    sh_reap();
    if (!njobs) { if (interactive) ufprintf(STDERR, "sh: no background jobs\n"); return; }
    i = 0;
    while (i < njobs) {
        uprintf(job_done[i] ? "[%d] done (%d) %s\n" : "[%d] running %d %s\n", i + 1, job_done[i] ? job_st[i] : job_pid[i], job_name[i]);
        ++i;
    }
}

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
    if (keep[0]) ufprintf(STDERR, "sh: the kernel says: %s\n", keep);
    free(buf);
}

// kill [-SIG] %JOB|PID ...
//
// A job number is what the person has in front of them, since `jobs`
// printed it, so "%1" is the natural handle; a bare number is a pid,
// for anything this shell did not start. The default is 15 (TERM),
// which for a program with no handler simply cancels it.
static int sh_kill(char **argv, int argc) {
    int i, sig, pid, n, bad;

    sig = 15;
    bad = 0;
    i = 1;
    // kill -l [STATUS]: the names, or the one a status (128+N) or number is
    if (i < argc && !ustrcmp(argv[i], "-l")) {
        if (i + 1 < argc) { n = sh_atoi(argv[i + 1]); if (n > 128) n = n - 128; uprintf("%s\n", sig_name(n)); return 0; }
        n = 1;
        while (n < 32) { uprintf(n < 31 ? "%s " : "%s\n", sig_name(n)); ++n; }
        return 0;
    }
    if (i + 1 < argc && !ustrcmp(argv[i], "-s")) { sig = sig_num(argv[i + 1]); i = i + 2; }
    else if (i < argc && argv[i][0] == '-' && argv[i][1] && ustrcmp(argv[i], "--")) { sig = sig_num(argv[i] + 1); ++i; }
    else if (i < argc && !ustrcmp(argv[i], "--")) ++i;
    if (sig < 0 || sig >= 32) { ufprintf(STDERR, "kill: no such signal\n"); return 1; }
    if (i >= argc) { ufprintf(STDERR, "kill: usage: kill [-SIG | -s SIG] %%JOB | PID, or kill -l\n"); return 1; }
    while (i < argc) {
        if (argv[i][0] == '%') {
            n = sh_atoi(argv[i] + 1);
            if (n < 1 || n > njobs) { ufprintf(STDERR, "kill: no such job: %s\n", argv[i]); bad = 1; ++i; continue; }
            pid = job_pid[n - 1];
        } else pid = sh_atoi(argv[i]);
        if ((n = ukill(pid, sig)) < 0) { ufprintf(STDERR, n == 0 - 1 ? "kill: not yours to signal: %s\n" : "kill: no such task: %s\n", argv[i]); bad = 1; }
        ++i;
    }
    return bad;
}

// wait: every job, silently; its status 0, as POSIX's
static void sh_waitall() {
    int i;
    i = 0;
    while (i < njobs) {
        if (!job_done[i]) job_st[i] = sh_waitpid(job_pid[i]);
        free(job_argv[i]);
        ++i;
    }
    njobs = 0;
    tmp_reap();
}

// wait PID: a job's status, recorded when it ended or waited for now; any
// other task waited for as before
static int sh_waitone(int pid) {
    int i, st, w[2];
    // not a job: a child waited for as any is, else a task that is not
    // this shell's child (init's root-archive unpacker, which a boot's
    // scripts and the tests wait for: wait 4) waited for by C4IX's own
    // task wait, and said as C4IX's sh always said it, "[ID] done (STATUS)"
    // (ash refuses one that is not its child)
    if ((i = sh_jobof(pid)) < 0) {
        w[0] = 0; w[1] = 0;
        if (uwaitpid(pid, w, 0) == pid) return sh_wstatus(w);
        st = uwait(pid);
        uprintf("[%d] done (%d)\n", pid, st);
        return st < 0 ? 127 : st & 255;
    }
    st = job_done[i] ? job_st[i] : sh_waitpid(pid);
    sh_dropjob(i);
    tmp_reap();
    return st;
}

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
enum { MV_XDEV = 18, MV_BUF = 1048576, MV_MID = 131072, MV_SMALL = 8192 };   // EXDEV (libc.h)

static char *mv_buf;
static int mv_bufn;
static int mv_bad;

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
    if ((in = uopen(src, O_RD)) < 0) { ufprintf(STDERR, "mv: cannot read %s\n", src); return 1; }
    if ((out = uopen(dst, O_WR + O_CREATE + O_TRUNCATE)) < 0) {
        uclose(in);
        ufprintf(STDERR, "mv: cannot write %s\n", dst);
        return 1;
    }
    bad = 0;
    while ((n = uread(in, mv_buf, mv_bufn)) > 0) {
        if (write(out, mv_buf, n) != n) { ufprintf(STDERR, "mv: %s: no room (the disk is full, or memory)\n", dst); bad = 1; break; }
    }
    if (n < 0) { ufprintf(STDERR, "mv: %s: a read failed\n", src); bad = 1; }
    uclose(in);
    // a disk's file is written back at the close: that can find it full
    if (uclose(out) < 0 && !bad) { ufprintf(STDERR, "mv: %s: could not be written to its disk\n", dst); bad = 1; }
    if (bad) uunlink(dst);
    return bad;
}
static int mv_copydir(char *src, char *dst) {
    char name[NAME_MAX], s[PATHW], d[PATHW];
    int i, bad;
    if (umkdir(dst) < 0 && !sh_isdir(dst)) { ufprintf(STDERR, "mv: cannot make %s\n", dst); return 1; }
    bad = 0;
    i = 0;
    while (udirent(src, i, name) >= 0) {
        if (upathjoin(s, PATHW, src, name) < 0 || upathjoin(d, PATHW, dst, name) < 0) { ufprintf(STDERR, "mv: %s/%s: too long\n", src, name); ++bad; }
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
        if (ustrlen(dst) + 3 > PATHW) { ufprintf(STDERR, "mv: %s: too long\n", dst); mv_bad = 1; return; }
        rel[0] = '.'; rel[1] = '/';
        ustrcpy(rel + 2, dst);
        to = rel;
    }
    if (!(r = urename(src, to))) return;
    mv_bad = 1;
    if (r != 0 - MV_XDEV) { ufprintf(STDERR, "mv: cannot move %s to %s: %s\n", src, dst, mv_why(r)); return; }
    // another filesystem: a copy, then the original goes
    mv_bufn = MV_BUF;
    // 1 MB a call, as cp: each write is a commit of its own (about five disk commands)
    if (!(mv_buf = (char *)ualloc(mv_bufn))) { mv_bufn = MV_MID; mv_buf = (char *)ualloc(mv_bufn); }
    if (!mv_buf) { mv_bufn = MV_SMALL; mv_buf = (char *)ualloc(mv_bufn); }
    if (!mv_buf) { ufprintf(STDERR, "mv: no memory to copy %s\n", src); return; }
    if (mv_copy(src, dst)) ufprintf(STDERR, "mv: %s is on another disk and could not all be copied: left where it is\n", src);
    else if (sh_isdir(src)) { if (sh_rmtree(src, 1)) ufprintf(STDERR, "mv: copied to %s, but %s could not all be removed\n", dst, src); else mv_bad = 0; }
    else if (uunlink(src) < 0) ufprintf(STDERR, "mv: copied to %s, but %s could not be removed\n", dst, src);
    else mv_bad = 0;
    free(mv_buf);
    mv_buf = 0;
}

static int sh_mv(char **argv, int argc) {
    char d[PATHW], b[NAME_MAX];
    char *dst;
    int k, n, todir, j;
    // -f -i -n -v (taken: mv here never asks) and --, as configure's mv -f
    while (argc > 1 && argv[1][0] == '-' && argv[1][1]) {
        if (!ustrcmp(argv[1], "--")) { ++argv; --argc; break; }
        j = 1;
        while (argv[1][j] == 'f' || argv[1][j] == 'i' || argv[1][j] == 'n' || argv[1][j] == 'v') ++j;
        if (argv[1][j]) { ufprintf(STDERR, "mv: %s: no such option\n", argv[1]); return 1; }
        ++argv;
        --argc;
    }
    if (argc < 3) { ufprintf(STDERR, "usage: mv SRC DST, or mv SRC... DIR\n"); return 1; }
    dst = argv[argc - 1];
    n = ustrlen(dst);
    todir = sh_isdir(dst);
    if (!todir && n && dst[n - 1] == '/') { ufprintf(STDERR, "mv: no directory %s\n", dst); return 1; }
    if (argc > 3 && !todir) { ufprintf(STDERR, "mv: %s is not a directory\n", dst); return 1; }
    mv_bad = 0;
    k = 1;
    while (k < argc - 1) {
        if (!todir) mv_one(argv[k], dst);
        else {
            mv_base(argv[k], b);
            if (upathjoin(d, PATHW, dst, b) < 0) { ufprintf(STDERR, "mv: %s/%s: too long\n", dst, b); mv_bad = 1; }
            else mv_one(argv[k], d);
        }
        ++k;
    }
    return mv_bad;
}

// ---- parameters ----
//
// A parameter's value: the N characters at NAME are ?, #, $, !, -,
// digits or a name. 0 when it has none; sh_bad when NAME is none of those.
static int sh_bad;
static char sh_optbuf[8];
static int ustrcmp_n(char *a, char *b, int n) {
    int i;
    i = 0;
    while (i < n) { if (a[i] != b[i]) return 1; ++i; }
    return 0;
}

static char *sh_param(char *name, int n) {
    int i, num;
    if (n == 1 && name[0] == '?') return sh_num(sh_last);
    if (n == 1 && name[0] == '#') return sh_num(sh_npos);
    if (n == 1 && name[0] == '$') return sh_num(getpid());
    if (n == 1 && name[0] == '!') return last_bg ? sh_num(last_bg) : 0;
    if (n == 6 && name[0] == 'L' && !ustrcmp_n(name, "LINENO", 6) && v_find("LINENO", 6) < 0) return sh_num(sh_curline());
    if (n == 4 && name[0] == 'P' && !ustrcmp_n(name, "PPID", 4) && v_find("PPID", 4) < 0) sh_ppid();
    if (n == 1 && name[0] == '-') {
        i = 0;
        if (opt_e) { sh_optbuf[i] = 'e'; ++i; }
        if (opt_f) { sh_optbuf[i] = 'f'; ++i; }
        if (opt_u) { sh_optbuf[i] = 'u'; ++i; }
        if (opt_x) { sh_optbuf[i] = 'x'; ++i; }
        if (opt_a) { sh_optbuf[i] = 'a'; ++i; }
        if (opt_C) { sh_optbuf[i] = 'C'; ++i; }
        if (opt_n) { sh_optbuf[i] = 'n'; ++i; }
        if (opt_v) { sh_optbuf[i] = 'v'; ++i; }
        if (interactive) { sh_optbuf[i] = 'i'; ++i; }
        sh_optbuf[i] = 0;
        return sh_optbuf;
    }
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
    return v_get(name, n);
}

// the length of the parameter name at P (to E): a name, digits, or one of ? # $ ! - @ *
static int sh_pname(char *p, char *e) {
    int k;
    if (p >= e) return 0;
    if (sh_namechar(*p, 1)) { k = 1; while (p + k < e && sh_namechar(p[k], 0)) ++k; return k; }
    if (*p >= '0' && *p <= '9') { k = 1; while (p + k < e && p[k] >= '0' && p[k] <= '9') ++k; return k; }
    if (*p == '?' || *p == '#' || *p == '$' || *p == '!' || *p == '-' || *p == '@' || *p == '*') return 1;
    return 0;
}

// ---- expanding a word ----
//
// A word as written becomes the words its command is given: quotes
// taken out, $ ` and ~ expanded, a value unquoted split at IFS, wildcards
// matched (sh_glob). Into a pool kept while the command runs, with a mask
// beside it saying which characters were quoted -- or came from a
// variable -- so that only a * ? or [ typed bare is a wildcard. What a
// $(...) runs expands above the word being made, and gives the pool back.
static char *xbuf;
static char *xmask;
static int xused;     // the pool's use
static int xstart;    // where the word being made starts
static int xhave;     // it is a word, even an empty one ("")
static int xwild;     // it has a bare wildcard character
static int xerr;      // something was said: the command does not run
static int x_atnone;  // "$@" with no parameters: no word, if nothing else made one
static int x_cmdst;   // the status of the last $(...), -1 none
static char **xargv;
static int xargc;
static int xmax;
static int xflags;
static char **sh_args;     // ARG_MAX of them, from the heap (sh_tables), not in the image
static int args_top;  // sh_args' first free slot: a command expanded inside another's words goes above

// 1 while the word of a ${...} that is in "..." is expanded: all of it is
// quoted, and a " in it is a quote's mark that changes nothing ("${x:+"$y"}"
// is one field, and "${x:+"a*"}" no pattern), as POSIX, ash and bash have
// it. Until 2026-12-27 such a " ended the quoting.
static int x_lockq;

enum { XS_N = 11 };
static void x_save(int *s) {
    s[0] = xused; s[1] = xstart; s[2] = xhave; s[3] = xwild; s[4] = xerr;
    s[5] = (int)xargv; s[6] = xargc; s[7] = xmax; s[8] = xflags; s[9] = x_atnone;
    s[10] = x_lockq;
}
static void x_restore(int *s) {
    xused = s[0]; xstart = s[1]; xhave = s[2]; xwild = s[3]; xerr = s[4];
    xargv = (char **)s[5]; xargc = s[6]; xmax = s[7]; xflags = s[8]; x_atnone = s[9];
    x_lockq = s[10];
}

// pointers into the block at O (N bytes) moved to the one at NB: the words
// in sh_args that a pool held
static void x_rebase(char *o, int n, char *nb) {
    int i;
    i = 0;
    while (i < ARG_MAX) {
        if (sh_args[i] >= o && sh_args[i] < o + n) sh_args[i] = nb + (sh_args[i] - o);
        ++i;
    }
}

// the pool twice as big (or more, for NEED): 0, or -1 (said)
static int xcap;
static int x_grow(int need) {
    char *nb, *nm;
    int c;
    c = xcap * 2;
    while (xused + need >= c) c = c * 2;
    nb = (char *)ualloc(c);
    nm = (char *)ualloc(c);
    if (!nb || !nm) {
        if (nb) free(nb);
        if (nm) free(nm);
        if (!xerr) ufprintf(STDERR, "sh: no memory for a command's words (%d characters)\n", c);
        xerr = 1;
        return 0 - 1;
    }
    memcpy(nb, xbuf, xused);
    memcpy(nm, xmask, xused);
    x_rebase(xbuf, xcap, nb);
    free(xbuf);
    free(xmask);
    xbuf = nb;
    xmask = nm;
    xcap = c;
    return 0;
}

static void x_put(int c, int quoted) {
    if (xused >= xcap - 1 && x_grow(1) < 0) return;
    xbuf[xused] = c;
    xmask[xused] = quoted;
    ++xused;
    xhave = 1;
    if (!quoted && (c == '*' || c == '?' || c == '[')) xwild = 1;
}

// N characters at V, as x_put each, in one copy: the pool grown once, not
// a character at a time (a $(...) of a megabyte, plan-shell 2026-12-27)
static void x_puts(char *v, int n, int quoted) {
    int i;
    if (n <= 0 || xerr) return;
    if (xused + n > xcap - 1 && x_grow(n + 1) < 0) return;
    memcpy(xbuf + xused, v, n);
    memset(xmask + xused, quoted, n);
    if (!quoted && !xwild && !(xflags & XF_ONE)) {
        i = 0;
        while (i < n && v[i] != '*' && v[i] != '?' && v[i] != '[') ++i;
        if (i < n) xwild = 1;
    }
    xused = xused + n;
    xhave = 1;
}

// the word made so far, if it is one, onto xargv
static void x_field() {
    char *w;
    int n;
    if (xflags & XF_STR) return;
    if (x_atnone && xused == xstart) { x_atnone = 0; if (!(xflags & XF_ONE)) { xhave = 0; return; } }
    if (!xhave || xerr) return;
    xbuf[xused] = 0;
    xmask[xused] = 1;
    ++xused;
    w = xbuf + xstart;
    n = 0;
    if (xwild && !opt_f && !(xflags & XF_ONE)) n = sh_glob(w, xmask + xstart, xargv, xargc, xmax);
    if (n) xargc = xargc + n;
    else if (xargc < xmax) { xargv[xargc] = w; ++xargc; }
    else { ufprintf(STDERR, "sh: more than %d words in a command\n", xmax); xerr = 1; }
    xstart = xused;
    xhave = 0;
    xwild = 0;
}

// a word ends here, even an empty one ("$@" between two parameters)
static void x_cut() {
    if (xflags & XF_ONE) { x_put(' ', 1); return; }
    xhave = 1;
    x_field();
}

// a word ends here if one was begun (unquoted $@ between two parameters)
static void x_brk() {
    if (xflags & XF_ONE) { x_put(' ', 1); return; }
    if (xhave) x_field();
}

static char *x_ifs() {
    char *v;
    if (!(v = v_get("IFS", 3))) return ifs_def;
    return v;
}

static int x_in(char *s, int c) {
    while (*s) { if (*s == c) return 1; ++s; }
    return 0;
}

static int x_ws(int c) {
    return c == ' ' || c == C_TAB || c == C_NL;
}

// a parameter's value V: in "..." (Q) as it is, else split at IFS. An
// unquoted value's * ? [ are wildcards, as POSIX has it (G='*.c'; ls $G),
// and pattern in a pattern (plan-shell D4; until 2026-12-26 a value was
// never a wildcard outside a pattern)
static void x_value(char *v, int q) {
    char *ifs;
    int i, j, c, quoted, nonws;
    if (!v) return;
    quoted = q ? 1 : 0;
    if (q || (xflags & XF_ONE)) {
        x_puts(v, ustrlen(v), quoted);
        return;
    }
    ifs = x_ifs();
    i = 0;
    while (v[i] && !xerr) {
        c = v[i];
        if (!x_in(ifs, c)) {
            // the run up to the next IFS character, in one copy
            j = i + 1;
            while (v[j] && !x_in(ifs, v[j])) ++j;
            x_puts(v + i, j - i, quoted);
            i = j;
            continue;
        }
        // IFS white space runs together, and around one other IFS character
        nonws = 0;
        while (v[i] && x_in(ifs, v[i]) && x_ws(v[i])) ++i;
        if (v[i] && x_in(ifs, v[i]) && !x_ws(v[i])) {
            nonws = 1;
            ++i;
            while (v[i] && x_in(ifs, v[i]) && x_ws(v[i])) ++i;
        }
        if (nonws) x_cut(); else if (xhave) x_field();
    }
}

// $@ and $* (C), in "..." or not (Q)
static void x_posall(int c, int q) {
    char *ifs;
    int i;
    if (q && c == '@') {
        if (!sh_npos) { x_atnone = 1; return; }
        i = 0;
        while (i < sh_npos) { if (i) x_cut(); x_value(sh_pos[i], 1); ++i; }
        return;
    }
    if (q) {
        // "$*": one word, joined by IFS's first character
        ifs = x_ifs();
        i = 0;
        while (i < sh_npos) { if (i && *ifs) x_put(*ifs, 1); x_value(sh_pos[i], 1); ++i; }
        return;
    }
    i = 0;
    while (i < sh_npos) { if (i) x_brk(); x_value(sh_pos[i], 0); ++i; }
}

// what parameter NAME (N) gave, or what set -u says of it unset
static void x_param(char *v, int q, char *name, int n) {
    if (!v && opt_u && !(n == 1 && (name[0] == '@' || name[0] == '*' || name[0] == '!'))) {
        if (!xerr) { name = sh_dup(name, n); sh_ep(); ufprintf(STDERR, "%s: parameter not set\n", name ? name : "?"); if (name) free(name); }
        xerr = 1;
        if (!interactive) { sh_exiting = 1; sh_status = 2; }
        return;
    }
    x_value(v, q);
}

// W to E expanded on its own, apart from the word being made: a block of
// its own, the characters then a 0 then their mask (x_strmask); 0 if it
// could not be. FLAGS: XF_PAT, XF_INQ, XF_HD.
static int x_init() {
    if (xbuf) return 0;
    xbuf = (char *)ualloc(XPOOL);
    xmask = (char *)ualloc(XPOOL);
    xcap = XPOOL;
    if (!xbuf || !xmask) { ufprintf(STDERR, "sh: out of memory\n"); return 0 - 1; }
    return 0;
}

// between commands, a pool grown big given back (a fork would copy it)
static void x_shrink() {
    if (xbuf && xused == 0 && xcap > 4 * XPOOL) { free(xbuf); free(xmask); xbuf = 0; xmask = 0; xcap = 0; }
}

static char *x_strmask;
static char *x_str(char *w, char *e, int flags) {
    int s[XS_N];
    char *r;
    int at, n, i, err;
    if (x_init() < 0) { xerr = 1; return 0; }
    x_save(s);
    at = xused;
    xstart = xused;
    xhave = 0; xwild = 0; x_atnone = 0;
    xflags = XF_ONE | XF_STR | (flags & XF_PAT);
    x_lockq = (flags & XF_LOCKQ) ? 1 : 0;
    if ((flags & XF_TILDE) && w < e && *w == '~') w = x_tildeto(w, e);
    x_word(w, e, (flags & XF_INQ) ? 1 : 0, (flags & XF_HD) ? 1 : 0);
    n = xused - at;
    err = xerr;
    r = 0;
    if (!err && (r = (char *)ualloc(2 * n + 2))) {
        i = 0;
        while (i < n) { r[i] = xbuf[at + i]; r[n + 1 + i] = xmask[at + i]; ++i; }
        r[n] = 0;
        r[2 * n + 1] = 1;
        x_strmask = r + n + 1;
    }
    x_restore(s);
    if (err || !r) { xerr = 1; return 0; }
    return r;
}

// ~ or ~USER at the start of W: the home directory, and past it; W itself if not one
static char homebuf[PATHW];
static char *x_home(char *user, int n) {
    char *buf, *p, *f;
    int k, i;
    if (!(buf = (char *)ualloc(8192))) return 0;
    homebuf[0] = 0;
    if (uslurp("/etc/passwd", buf, 8192) > 0) {
        p = buf;
        while (*p) {
            if (!ustrncmp(p, user, n) && p[n] == ':') {
                // name:password:uid:gid:gecos:home:shell
                f = p;
                k = 0;
                while (*f && *f != C_NL && k < 5) { if (*f == ':') ++k; ++f; }
                i = 0;
                while (k == 5 && f[i] && f[i] != ':' && f[i] != C_NL && i < PATHW - 1) { homebuf[i] = f[i]; ++i; }
                homebuf[i] = 0;
                break;
            }
            while (*p && *p != C_NL) ++p;
            if (*p) ++p;
        }
    }
    free(buf);
    return homebuf[0] ? homebuf : 0;
}

// the ~ at W, in a word that ends at E: as x_tilde
static char *x_tildeto(char *w, char *e) {
    char *p, *h;
    int n;
    p = w + 1;
    while (p < e && *p && *p != '/' && *p != ':') {
        if (*p == C_SQ || *p == C_DQ || *p == C_BS || *p == '$' || *p == C_BQ) return w;
        ++p;
    }
    n = p - w - 1;
    if (!n) h = v_get("HOME", 4);
    else h = x_home(w + 1, n);
    if (!h) return w;
    xhave = 1;
    while (*h) { x_put(*h, 1); ++h; }
    return p;
}

static char *x_tilde(char *w) {
    return x_tildeto(w, w + ustrlen(w));
}

// ---- $((...)) ----
//
// C's integer operators, with C's precedence, in 64 bits: ++ -- (before
// and after a name), unary + - ! ~, ** (power, right to left), * / %, + -,
// << >>, < <= > >=, == !=, &, ^, |, &&, ||, ?:, = *= /= %= += -= <<= >>= &=
// ^= |= to a variable, and , . A number is C's (0x1f, 017, 15) or BASE#N
// (2#101, 36#zz). A name is its variable's value, 0 unset or empty; a
// value that is not a number is evaluated as an expression in turn, as
// ash and bash do (a=b; b=7: $((a+1)) is 8).
// EV: what is computed counts (not the side of && || ?: skipped).
// AR: 64 bits at both word sizes, as ash's MATH_64 (plan-shell D5)
static char *ar_p;
static int ar_err;
static char *ar_msg;
static int ar_deep;        // a name's value being evaluated in turn (a=b; b=a stops)

static void ar_ws() {
    while (*ar_p == ' ' || *ar_p == C_TAB || *ar_p == C_NL) ++ar_p;
}

static void ar_fail(char *m) {
    if (!ar_err) { ar_err = 1; ar_msg = m; }
}

// a number at S (C's forms: 0x1f, 017, 15); *END past it
static char *ar_end;
static AR ar_num(char *s) {
    AR v;
    int base, d;
    char *t;
    v = 0;
    base = 10;
    // BASE#N
    t = s;
    while (*t >= '0' && *t <= '9') ++t;
    if (*t == '#' && t > s) {
        base = 0;
        while (s < t) { base = base * 10 + (*s - '0'); ++s; }
        ++s;
        if (base < 2 || base > 64) { ar_fail("a base from 2 to 64 wanted"); ar_end = s; return 0; }
        while (1) {
            d = 0 - 1;
            if (*s >= '0' && *s <= '9') d = *s - '0';
            else if (*s >= 'a' && *s <= 'z') d = *s - 'a' + 10;
            else if (*s >= 'A' && *s <= 'Z') d = base <= 36 ? *s - 'A' + 10 : *s - 'A' + 36;
            else if (*s == '@') d = 62;
            else if (*s == '_') d = 63;
            if (d < 0 || d >= base) break;
            v = v * base + d;
            ++s;
        }
        ar_end = s;
        return v;
    }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s = s + 2; }
    else if (s[0] == '0') base = 8;
    while (1) {
        d = 0 - 1;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'f') d = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'F') d = *s - 'A' + 10;
        if (d < 0 || d >= base) break;
        v = v * base + d;
        ++s;
    }
    ar_end = s;
    return v;
}

static AR ar_comma(int ev);
static char *sh_numll(AR v);

// a variable's value as a number: a number, or an expression evaluated
static AR ar_var(char *name, int n, int ev) {
    char *v, *t, *op, *oe;
    AR r;
    int neg;
    // a side not taken (&& || ?:): its names not looked at, as ash and bash
    if (!ev) return 0;
    v = sh_param(name, n);
    if (!v) return 0;
    while (*v == ' ' || *v == C_TAB) ++v;
    if (!*v) return 0;
    t = v;
    neg = 0;
    if (*t == '-') { neg = 1; ++t; } else if (*t == '+') ++t;
    if (*t >= '0' && *t <= '9') {
        r = ar_num(t);
        while (*ar_end == ' ' || *ar_end == C_TAB) ++ar_end;
        if (!*ar_end) return neg ? -r : r;
    }
    if (ar_deep >= 16) { ar_fail("a name's value names itself"); return 0; }
    if (!(t = sh_dup(v, ustrlen(v)))) { ar_fail("no memory"); return 0; }
    op = ar_p;
    oe = ar_end;
    ++ar_deep;
    ar_p = t;
    r = ar_comma(1);
    while (*ar_p == ' ' || *ar_p == C_TAB || *ar_p == C_NL) ++ar_p;
    if (*ar_p && !ar_err) ar_fail("a variable's value is not a number");
    --ar_deep;
    free(t);
    ar_p = op;
    ar_end = oe;
    return r;
}

// NAME (N) set to V, if EV
static void ar_set(char *name, int n, AR v, int ev) {
    if (ev && !ar_err) sh_setvar(name, n, sh_numll(v));
}

static AR ar_unary(int ev);

static AR ar_primary(int ev) {
    AR v;
    int n;
    char *s;
    ar_ws();
    if (*ar_p == '(') {
        ++ar_p;
        v = ar_comma(ev);
        ar_ws();
        if (*ar_p != ')') { ar_fail(") expected"); return 0; }
        ++ar_p;
        return v;
    }
    if (*ar_p >= '0' && *ar_p <= '9') {
        v = ar_num(ar_p);
        if (sh_namechar(*ar_end, 0)) { ar_fail("not a number"); return 0; }
        ar_p = ar_end;
        return v;
    }
    if (sh_namechar(*ar_p, 1)) {
        s = ar_p;
        n = 0;
        while (sh_namechar(s[n], 0)) ++n;
        ar_p = s + n;
        v = ar_var(s, n, ev);
        // NAME++ NAME--: its value, then one more or less
        ar_ws();
        if ((ar_p[0] == '+' || ar_p[0] == '-') && ar_p[1] == ar_p[0]) {
            ar_set(s, n, ar_p[0] == '+' ? v + 1 : v - 1, ev);
            ar_p = ar_p + 2;
        }
        return v;
    }
    ar_fail(*ar_p ? "a number or a name expected" : "the expression ended early");
    return 0;
}

static AR ar_unary(int ev) {
    char *s, *t;
    int n;
    AR v;
    ar_ws();
    // ++NAME --NAME: one more or less, then its value
    if ((ar_p[0] == '+' || ar_p[0] == '-') && ar_p[1] == ar_p[0]) {
        t = ar_p + 2;
        while (*t == ' ' || *t == C_TAB) ++t;
        if (sh_namechar(*t, 1)) {
            s = t;
            n = 0;
            while (sh_namechar(s[n], 0)) ++n;
            v = ar_var(s, n, ev);
            v = ar_p[0] == '+' ? v + 1 : v - 1;
            ar_p = s + n;
            ar_set(s, n, v, ev);
            return v;
        }
    }
    if (*ar_p == '-' && ar_p[1] != '=') { ++ar_p; return -ar_unary(ev); }
    if (*ar_p == '+' && ar_p[1] != '=') { ++ar_p; return ar_unary(ev); }
    if (*ar_p == '!' && ar_p[1] != '=') { ++ar_p; return !ar_unary(ev); }
    if (*ar_p == '~') { ++ar_p; return ~ar_unary(ev); }
    return ar_primary(ev);
}

// A ** B, B >= 0, right to left
static AR ar_pow(int ev) {
    AR v, r, x;
    v = ar_unary(ev);
    ar_ws();
    if (ar_err || ar_p[0] != '*' || ar_p[1] != '*' || ar_p[2] == '=') return v;
    ar_p = ar_p + 2;
    r = ar_pow(ev);
    if (r < 0) { if (ev) ar_fail("a negative power"); return 0; }
    x = 1;
    while (r > 0) { x = x * v; --r; }
    return x;
}

static AR ar_mul(int ev) {
    AR v, r;
    int op;
    v = ar_pow(ev);
    while (!ar_err) {
        ar_ws();
        op = *ar_p;
        if ((op != '*' && op != '/' && op != '%') || ar_p[1] == '=') break;
        ++ar_p;
        r = ar_pow(ev);
        if (op == '*') v = v * r;
        else if (!r) { if (ev) ar_fail("division by zero"); v = 0; }
        else if (op == '/') v = v / r;
        else v = v % r;
    }
    return v;
}

static AR ar_add(int ev) {
    AR v;
    int op;
    v = ar_mul(ev);
    while (!ar_err) {
        ar_ws();
        op = *ar_p;
        if ((op != '+' && op != '-') || ar_p[1] == '=') break;
        ++ar_p;
        if (op == '+') v = v + ar_mul(ev); else v = v - ar_mul(ev);
    }
    return v;
}

static AR ar_shift(int ev) {
    AR v;
    int op;
    v = ar_add(ev);
    while (!ar_err) {
        ar_ws();
        op = *ar_p;
        if ((op != '<' && op != '>') || ar_p[1] != op || ar_p[2] == '=') break;
        ar_p = ar_p + 2;
        if (op == '<') v = v << ar_add(ev); else v = v >> ar_add(ev);
    }
    return v;
}

static AR ar_rel(int ev) {
    AR v, r;
    int op, eq;
    v = ar_shift(ev);
    while (!ar_err) {
        ar_ws();
        op = *ar_p;
        if ((op != '<' && op != '>') || ar_p[1] == op) break;
        eq = ar_p[1] == '=';
        ar_p = ar_p + 1 + eq;
        r = ar_shift(ev);
        if (op == '<') v = eq ? v <= r : v < r;
        else v = eq ? v >= r : v > r;
    }
    return v;
}

static AR ar_eq(int ev) {
    AR v;
    int op;
    v = ar_rel(ev);
    while (!ar_err) {
        ar_ws();
        op = *ar_p;
        if ((op != '=' && op != '!') || ar_p[1] != '=') break;
        ar_p = ar_p + 2;
        if (op == '=') v = v == ar_rel(ev); else v = v != ar_rel(ev);
    }
    return v;
}

static AR ar_band(int ev) {
    AR v;
    v = ar_eq(ev);
    while (!ar_err) {
        ar_ws();
        if (*ar_p != '&' || ar_p[1] == '&' || ar_p[1] == '=') break;
        ++ar_p;
        v = v & ar_eq(ev);
    }
    return v;
}

static AR ar_bxor(int ev) {
    AR v;
    v = ar_band(ev);
    while (!ar_err) {
        ar_ws();
        if (*ar_p != '^' || ar_p[1] == '=') break;
        ++ar_p;
        v = v ^ ar_band(ev);
    }
    return v;
}

static AR ar_bor(int ev) {
    AR v;
    v = ar_bxor(ev);
    while (!ar_err) {
        ar_ws();
        if (*ar_p != '|' || ar_p[1] == '|' || ar_p[1] == '=') break;
        ++ar_p;
        v = v | ar_bxor(ev);
    }
    return v;
}

static AR ar_land(int ev) {
    AR v, r;
    v = ar_bor(ev);
    while (!ar_err) {
        ar_ws();
        if (*ar_p != '&' || ar_p[1] != '&') break;
        ar_p = ar_p + 2;
        r = ar_bor(ev && v);
        v = v && r;
    }
    return v;
}

static AR ar_lor(int ev) {
    AR v, r;
    v = ar_land(ev);
    while (!ar_err) {
        ar_ws();
        if (*ar_p != '|' || ar_p[1] != '|') break;
        ar_p = ar_p + 2;
        r = ar_land(ev && !v);
        v = v || r;
    }
    return v;
}

static AR ar_cond(int ev) {
    AR c, a, b;
    c = ar_lor(ev);
    ar_ws();
    if (*ar_p != '?' || ar_err) return c;
    ++ar_p;
    // between ? and : an expression, commas and all, as C's grammar has it
    a = ar_comma(ev && c);
    ar_ws();
    if (*ar_p != ':') { ar_fail(": expected"); return 0; }
    ++ar_p;
    b = ar_cond(ev && !c);
    return c ? a : b;
}

// NAME = ..., NAME op= ...; else ar_cond
static AR ar_assign(int ev) {
    char *s, *save;
    int n, op, l;
    AR v, r;
    ar_ws();
    save = ar_p;
    if (sh_namechar(*ar_p, 1)) {
        s = ar_p;
        n = 0;
        while (sh_namechar(s[n], 0)) ++n;
        ar_p = s + n;
        ar_ws();
        op = 0;
        l = 0;
        if (ar_p[0] == '=' && ar_p[1] != '=') { op = '='; l = 1; }
        else if (ar_p[1] == '=' && (ar_p[0] == '*' || ar_p[0] == '/' || ar_p[0] == '%' || ar_p[0] == '+' ||
                 ar_p[0] == '-' || ar_p[0] == '&' || ar_p[0] == '^' || ar_p[0] == '|')) { op = ar_p[0]; l = 2; }
        else if ((ar_p[0] == '<' || ar_p[0] == '>') && ar_p[1] == ar_p[0] && ar_p[2] == '=') { op = ar_p[0]; l = 3; }
        if (op) {
            ar_p = ar_p + l;
            r = ar_assign(ev);
            if (ar_err) return 0;
            v = op == '=' ? 0 : ar_var(s, n, ev);
            if (op == '=') v = r;
            else if (op == '*') v = v * r;
            else if (op == '/' || op == '%') {
                if (!r) { if (ev) ar_fail("division by zero"); return 0; }
                v = op == '/' ? v / r : v % r;
            }
            else if (op == '+') v = v + r;
            else if (op == '-') v = v - r;
            else if (op == '&') v = v & r;
            else if (op == '^') v = v ^ r;
            else if (op == '|') v = v | r;
            else if (op == '<') v = v << r;
            else v = v >> r;
            ar_set(s, n, v, ev);
            return v;
        }
        ar_p = save;
    }
    return ar_cond(ev);
}

// A , B: both, B's value
static AR ar_comma(int ev) {
    AR v;
    v = ar_assign(ev);
    while (!ar_err) {
        ar_ws();
        if (*ar_p != ',') break;
        ++ar_p;
        v = ar_assign(ev);
    }
    return v;
}

static AR ar_eval(char *s) {
    AR v;
    ar_p = s;
    ar_err = 0;
    ar_deep = 0;
    ar_ws();
    if (!*ar_p) return 0;
    v = ar_comma(1);
    ar_ws();
    if (*ar_p && !ar_err) ar_fail("an operator or the end expected");
    return v;
}

static void x_arith(char *w, char *e, int q) {
    char *s;
    AR v;
    if (!(s = x_str(w, e, XF_INQ))) return;
    v = ar_eval(s);
    if (ar_err) {
        if (!xerr) { sh_ep(); ufprintf(STDERR, "arithmetic syntax error: %s ($((%s)))\n", ar_msg, s); }
        xerr = 1;
        // as ash's and dash's: a script ends there, with 2
        if (!interactive) { sh_exiting = 1; sh_status = 2; }
    }
    else x_value(sh_numll(v), q);
    free(s);
}

// ---- $(...) and `...` ----
//
// TEXT's N characters run in this shell, as a subshell would, its output
// into a file; that, less its newlines at the end, is what the word gets.
static void x_cmdsub(char *text, int n, int q) {
    char nm[PATHW], one[2];
    int s[XS_N];
    int *snap;
    char **otr;
    char *out, *nout;
    int s1, fd, st, got, r, a0, cap, rm, i, ows;
    sh_tmpname(nm);
    if ((fd = uopen(nm, O_WR + O_CREATE + O_TRUNCATE)) < 0) {
        if (!xerr) ufprintf(STDERR, "sh: cannot create %s for $(...)\n", nm);
        xerr = 1;
        return;
    }
    s1 = sh_savefd(1);
    udup2(fd, 1);
    uclose(fd);
    x_save(s);
    a0 = args_top;
    if (xargv == sh_args && xargc + 1 > args_top) args_top = xargc + 1;
    snap = sv_snapshot();
    rm = rd_top;
    otr = tr_enter();
    tr_outer = otr;
    ows = x_wsplit;
    x_wsplit = 0;
    ++sh_sub;
    st = sh_unit(text, n, U_PROG, 1);
    x_wsplit = ows;
    if (sh_exiting) st = sh_status;
    st = tr_leave(otr, st);
    --sh_sub;
    rd_undo(rm);
    if (sh_exiting) st = sh_status;
    sv_restore(snap);
    args_top = a0;
    x_restore(s);
    sh_restorefd(s1, 1);
    x_cmdst = st;
    cap = XPOOL;
    if (!(out = (char *)ualloc(cap + 1))) { ufprintf(STDERR, "sh: out of memory\n"); xerr = 1; uunlink(nm); return; }
    got = 0;
    if ((fd = uopen(nm, O_RD)) >= 0) {
        while ((r = uread(fd, out + got, cap - got)) > 0) {
            got = got + r;
            if (got < cap) continue;
            // all of it, however much: the block twice as big
            if (!(nout = (char *)ualloc(2 * cap + 1))) { ufprintf(STDERR, "sh: no memory for what $(...) printed (%d characters)\n", got); xerr = 1; break; }
            memcpy(nout, out, got);
            free(out);
            out = nout;
            cap = 2 * cap;
        }
        uclose(fd);
    }
    if (uunlink(nm) < 0) tmp_add(nm);
    while (got > 0 && out[got - 1] == C_NL) --got;
    out[got] = 0;
    if (!xerr) x_value(out, q);
    free(out);
}

// `...` at W: its text, with \$ \` \\ (and \" in "...") taken as the character
static char *x_backq(char *w, char *e, int q) {
    char *end, *t, *p;
    int n;
    sc_more = 0;
    end = sc_bq(w + 1);
    if (sc_more) { x_put(C_BQ, 1); return w + 1; }
    if (!(t = (char *)ualloc(end - w))) { xerr = 1; return end; }
    n = 0;
    p = w + 1;
    while (p < end - 1) {
        if (*p == C_BS && (p[1] == '$' || p[1] == C_BQ || p[1] == C_BS || (q && p[1] == C_DQ))) ++p;
        t[n] = *p; ++n; ++p;
    }
    t[n] = 0;
    x_cmdsub(t, n, q);
    free(t);
    return end;
}

// ---- ${...} ----

// V less the shortest or longest (OP # ## % %%, as # H % P) prefix or suffix PAT matches
static char *x_strip(char *v, char *pat, char *m, int op) {
    char *t;
    int n, k, step, end;
    n = ustrlen(v);
    if (!(t = (char *)ualloc(n + 1))) return 0;
    if (op == '#' || op == 'H') {
        k = op == '#' ? 0 : n;
        step = op == '#' ? 1 : 0 - 1;
        end = op == '#' ? n + 1 : 0 - 1;
        while (k != end) {
            ustrcpy(t, v);
            t[k] = 0;
            if (sh_match(pat, m, t)) { ustrcpy(t, v + k); return t; }
            k = k + step;
        }
    }
    else {
        k = op == '%' ? n : 0;
        step = op == '%' ? 0 - 1 : 1;
        end = op == '%' ? 0 - 1 : n + 1;
        while (k != end) {
            if (sh_match(pat, m, v + k)) { ustrcpy(t, v); t[k] = 0; return t; }
            k = k + step;
        }
    }
    ustrcpy(t, v);
    return t;
}

static void x_badsub(char *w, char *end) {
    char *t;
    if (!xerr) {
        t = sh_dup(w, end - w);
        sh_ep(); ufprintf(STDERR, "syntax error: bad substitution\n");
        if (t) free(t);
    }
    xerr = 1;
    if (!interactive) { sh_exiting = 1; sh_status = 2; }
}

// NAME's value for the forms below; 0 unset (said, under set -u)
static char *x_pval(char *nm, int n) {
    if (*nm == '@' || *nm == '*') return sh_npos ? sh_pos[0] : 0;
    return sh_param(nm, n);
}

// the ':' of ${NAME:OFF:LEN} between P and E, at the top level, or E
static char *x_colon(char *p, char *e) {
    int d;
    d = 0;
    while (p < e) {
        if (*p == '(') ++d;
        else if (*p == ')') --d;
        else if (*p == ':' && !d) return p;
        ++p;
    }
    return e;
}

// ${NAME:OFF[:LEN]}: OFF and LEN arithmetic; OFF below 0 counts from the
// end, LEN below 0 is where to stop counted from the end
static char *x_substr(char *nm, int n, char *p, char *wend, char *end, int q, char *w) {
    char *v, *c, *a, *t;
    int len, off, cnt, have;
    sh_bad = 0;
    v = x_pval(nm, n);
    if (sh_bad) { x_badsub(w, end); return end; }
    if (!v) v = "";
    len = ustrlen(v);
    c = x_colon(p, wend);
    if (!(a = x_str(p, c, XF_INQ))) return end;
    off = (int)ar_eval(a);
    free(a);
    if (ar_err) { x_badsub(w, end); return end; }
    have = c < wend;
    cnt = len;
    if (have) {
        if (!(a = x_str(c + 1, wend, XF_INQ))) return end;
        cnt = (int)ar_eval(a);
        free(a);
        if (ar_err) { x_badsub(w, end); return end; }
    }
    if (off < 0) off = len + off;
    if (off < 0) return end;
    if (off > len) off = len;
    if (cnt < 0) cnt = len - off + cnt;
    if (cnt < 0) cnt = 0;
    if (off + cnt > len) cnt = len - off;
    if (!(t = sh_dup(v + off, cnt))) return end;
    x_value(t, q);
    free(t);
    return end;
}

// ${NAME/P/R}: the first (or with // every) longest match of P in NAME's
// value replaced by R; /# only at its start, /% only at its end
static char *x_replace(char *nm, int n, char *p, char *wend, char *end, int q, char *w) {
    char *v, *pat, *pm, *r, *t, *o, *sl, *nb;
    int mode, vl, i, k, best, ol, oc, rl, done;
    mode = 0;
    if (*p == '/') { mode = 'a'; ++p; }
    else if (*p == '#') { mode = '#'; ++p; }
    else if (*p == '%') { mode = '%'; ++p; }
    sh_bad = 0;
    v = x_pval(nm, n);
    if (sh_bad) { x_badsub(w, end); return end; }
    if (!v || !*v) { return end; }
    // the pattern ends at the first / not quoted after its first character
    sl = p;
    if (sl < wend && *sl == '/') ++sl;
    while (sl < wend && *sl != '/') { if (*sl == C_BS && sl + 1 < wend) ++sl; else if (*sl == C_SQ) { ++sl; while (sl < wend && *sl != C_SQ) ++sl; } ++sl; }
    if (!(pat = x_str(p, sl, XF_PAT))) return end;
    pm = x_strmask;
    r = 0;
    if (sl < wend) { if (!(r = x_str(sl + 1, wend, q ? XF_INQ | XF_LOCKQ : 0))) { free(pat); return end; } }
    rl = r ? ustrlen(r) : 0;
    vl = ustrlen(v);
    oc = 2 * vl + 64;
    if (!(o = (char *)ualloc(oc)) || !(t = (char *)ualloc(vl + 1))) { free(pat); if (r) free(r); if (o) free(o); return end; }
    ol = 0;
    i = 0;
    done = 0;
    while (i <= vl) {
        best = 0 - 1;
        if (!done && (mode != '#' || i == 0)) {
            if (mode == '%') { if (sh_match(pat, pm, v + i)) best = vl; }
            else {
                k = vl;
                while (k >= i) {
                    ustrcpy(t, v + i);
                    t[k - i] = 0;
                    if (sh_match(pat, pm, t) && (k > i || *pat)) { best = k; break; }
                    --k;
                }
            }
        }
        if (best >= 0) {
            if (ol + rl + 1 >= oc) { oc = 2 * (ol + rl) + 64; if (!(nb = (char *)ualloc(oc))) break; k = 0; while (k < ol) { nb[k] = o[k]; ++k; } free(o); o = nb; }
            k = 0;
            while (k < rl) { o[ol] = r[k]; ++ol; ++k; }
            if (mode != 'a') done = 1;
            if (best > i) { i = best; continue; }
        }
        if (i < vl) {
            if (ol + 2 >= oc) { oc = 2 * ol + 64; if (!(nb = (char *)ualloc(oc))) break; k = 0; while (k < ol) { nb[k] = o[k]; ++k; } free(o); o = nb; }
            o[ol] = v[i];
            ++ol;
        }
        ++i;
    }
    o[ol] = 0;
    x_value(o, q);
    free(o); free(t); free(pat);
    if (r) free(r);
    return end;
}

// ${...} at W, in "..." or not (Q): where the word goes on
// the word W..E of a ${N-W} or ${N+W}, in "..." or not (Q): unquoted, its
// own blanks split it (POSIX's field splitting); in "...", all of it is
// quoted (x_lockq)
static void x_bword(char *w, char *e, int q) {
    int k, l;
    k = x_wsplit;
    l = x_lockq;
    x_wsplit = !q;
    if (q) x_lockq = 1;
    else if (w < e && *w == '~') w = x_tildeto(w, e);
    x_word(w, e, q, 0);
    x_wsplit = k;
    x_lockq = l;
}

static char *x_brace(char *w, char *e, int q) {
    char *p, *end, *wend, *nm, *v, *r, *name;
    int n, colon, op, set, use, k;
    sc_more = 0;
    end = sc_nest(w + 2, '{', '}');
    if (sc_more || end <= w + 2 || end[0 - 1] != '}') { x_badsub(w, end); return end; }
    wend = end - 1;
    p = w + 2;
    // ${#NAME}: its length; ${#} alone is $#
    if (*p == '#' && p + 1 < wend) {
        n = sh_pname(p + 1, wend);
        if (n && p + 1 + n == wend) {
            sh_bad = 0;
            if (p[1] == '@' || p[1] == '*') v = sh_num(sh_npos);
            else {
                v = sh_param(p + 1, n);
                if (!v && opt_u) { x_param(0, q, p + 1, n); return end; }
                v = sh_num(v ? ustrlen(v) : 0);
            }
            x_value(v, q);
            return end;
        }
    }
    nm = p;
    n = sh_pname(p, wend);
    if (!n) { x_badsub(w, end); return end; }
    p = p + n;
    if (p == wend) {
        if (*nm == '@' || *nm == '*') { x_posall(*nm, q); return end; }
        sh_bad = 0;
        v = sh_param(nm, n);
        if (sh_bad) { x_badsub(w, end); return end; }
        x_param(v, q, nm, n);
        return end;
    }
    colon = 0;
    if (*p == ':') { colon = 1; ++p; }
    // ${NAME:OFF} ${NAME:OFF:LEN}, ash's and bash's
    if (colon && *p != '-' && *p != '=' && *p != '?' && *p != '+') return x_substr(nm, n, p, wend, end, q, w);
    // ${NAME/P/R} ${NAME//P/R} ${NAME/#P/R} ${NAME/%P/R}
    if (!colon && *p == '/') return x_replace(nm, n, p + 1, wend, end, q, w);
    op = *p;
    ++p;
    if (op == '%' || op == '#') {
        if (colon) { x_badsub(w, end); return end; }
        if (*p == op) { op = op == '%' ? 'P' : 'H'; ++p; }
    }
    else if (op != '-' && op != '=' && op != '?' && op != '+') { x_badsub(w, end); return end; }
    if (*nm == '@' || *nm == '*') v = sh_npos ? sh_pos[0] : 0;
    else { sh_bad = 0; v = sh_param(nm, n); if (sh_bad) { x_badsub(w, end); return end; } }
    set = v != 0;
    use = colon ? (!v || !*v) : !set;
    if (op == '-') { if (use) x_bword(p, wend, q); else x_value(v, q); }
    else if (op == '+') { if (!use) x_bword(p, wend, q); }
    else if (op == '=') {
        if (!use) { x_value(v, q); return end; }
        if (!sh_namechar(*nm, 1)) {
            if (!xerr) { name = sh_dup(nm, n); ufprintf(STDERR, "sh: $%s: cannot be assigned this way\n", name); free(name); }
            xerr = 1;
            return end;
        }
        if (!(r = x_str(p, wend, q ? XF_INQ | XF_LOCKQ : 0))) return end;
        sh_setvar(nm, n, r);
        x_value(r, q);
        free(r);
    }
    else if (op == '?') {
        if (!use) { x_value(v, q); return end; }
        r = x_str(p, wend, q ? XF_INQ | XF_LOCKQ : 0);
        name = sh_dup(nm, n);
        if (!xerr || r) { sh_ep(); ufprintf(STDERR, "%s: %s\n", name, (r && *r) ? r : colon ? "parameter not set or null" : "parameter not set"); }
        free(name);
        if (r) free(r);
        xerr = 1;
        if (!interactive) { sh_exiting = 1; sh_status = 2; }
    }
    else {
        // in "..." too, P is a pattern: what quotes it is its own quotes
        if (!(r = x_str(p, wend, XF_PAT | (q ? 0 : XF_TILDE)))) return end;
        name = x_strip(v ? v : "", r, x_strmask, op);
        free(r);
        if (name) { x_value(name, q); free(name); }
    }
    return end;
}

// the $ at W, in "..." or not (Q): its value, and where the word goes on
// $'...' at W (past the $'): its escapes, C's, as bash and ash take
// them, the characters quoted; where the word goes on
static char *x_ansiq(char *w, char *e) {
    int c, v, n;
    xhave = 1;
    while (w < e && *w && *w != C_SQ) {
        c = *w;
        ++w;
        if (c != C_BS || w >= e) { x_put(c, 1); continue; }
        c = *w;
        ++w;
        if (c == 'n') c = C_NL;
        else if (c == 't') c = C_TAB;
        else if (c == 'r') c = 13;
        else if (c == 'a') c = 7;
        else if (c == 'b') c = 8;
        else if (c == 'e' || c == 'E') c = 27;
        else if (c == 'f') c = 12;
        else if (c == 'v') c = 11;
        else if (c >= '0' && c <= '7') {
            v = c - '0'; n = 1;
            while (n < 3 && w < e && *w >= '0' && *w <= '7') { v = v * 8 + (*w - '0'); ++w; ++n; }
            c = v & 255;
        }
        else if (c == 'x') {
            v = 0; n = 0;
            while (n < 2 && w < e && pf_digit(*w, 16) >= 0) { v = v * 16 + pf_digit(*w, 16); ++w; ++n; }
            c = v;
        }
        else if (c == 'c' && w < e) { c = *w & 31; ++w; }
        else if (c != C_BS && c != C_SQ && c != C_DQ && c != '?') x_put(C_BS, 1);
        x_put(c, 1);
    }
    if (w < e && *w == C_SQ) ++w;
    return w;
}

static char *x_dollar(char *w, char *e, int q) {
    char *p;
    int c, k;
    c = w + 1 < e ? w[1] : 0;
    if (c == C_SQ && !q) return x_ansiq(w + 2, e);
    if (c == '(') {
        sc_more = 0;
        p = sc_nest(w + 2, '(', ')');
        if (sc_more || p > e) { x_badsub(w, e); return e; }
        if (w[2] == '(' && p - w >= 5 && p[0 - 2] == ')') { x_arith(w + 3, p - 2, q); return p; }
        x_cmdsub(w + 2, p - 1 - (w + 2), q);
        return p;
    }
    if (c == '{') return x_brace(w, e, q);
    if (c == '@' || c == '*') { x_posall(c, q); return w + 2; }
    if (c == '?' || c == '#' || c == '$' || c == '!' || c == '-' || (c >= '0' && c <= '9')) {
        x_param(sh_param(w + 1, 1), q, w + 1, 1);
        return w + 2;
    }
    if (sh_namechar(c, 1)) {
        k = 2;
        while (w + k < e && sh_namechar(w[k], 0)) ++k;
        x_param(sh_param(w + 1, k - 1), q, w + 1, k - 1);
        return w + k;
    }
    // no name after it: a $ as it is
    x_put('$', 1);
    return w + 1;
}

// W to E, in "..." to begin with or not (Q); HD: a here-document's body,
// where quotes are characters like any other
static void x_word(char *w, char *e, int q, int hd) {
    int c;
    while (w < e && (c = *w) && !xerr) {
        if (c == C_SQ && !q && !hd) {
            xhave = 1;
            ++w;
            while (w < e && *w && *w != C_SQ) { x_put(*w, 1); ++w; }
            if (w < e && *w) ++w;
        }
        else if (c == C_DQ && !hd) { xhave = 1; if (!x_lockq) q = !q; ++w; }
        else if (c == C_BS) {
            c = w + 1 < e ? w[1] : 0;
            if (!c) { if (hd) x_put(C_BS, 1); ++w; }
            else if (c == C_NL) w = w + 2;     // a line continued: nothing
            // in "..." and a here-document, a \ before anything else is a \ (and that is kept)
            else if ((q || hd) && c != '$' && c != C_BS && c != C_BQ && !(q && !hd && c == C_DQ)) { x_put(C_BS, 1); ++w; }
            else { x_put(c, 1); w = w + 2; }
        }
        else if (c == '$') w = x_dollar(w, e, q || hd);
        else if (c == C_BQ) w = x_backq(w, e, q || hd);
        // the word of an unquoted ${N-W} or ${N+W}: its own unquoted blanks
        // split it too, as an expansion's are (POSIX's field splitting)
        else if (c == ':' && !q && !hd && (xflags & XF_ASG) && w + 1 < e && w[1] == '~') {
            x_put(c, 0);
            w = x_tildeto(w + 1, e);
        }
        else if (x_wsplit && !q && !hd && !(xflags & XF_ONE) && x_in(x_ifs(), c)) {
            if (x_ws(c)) x_brk(); else x_cut();
            ++w;
        }
        else { x_put(c, q || hd); ++w; }
    }
}

// W as written, its words onto ARGV from ARGC (up to MAX): the new count,
// or -1 when the command cannot run (said why)
static int sh_expand(char *w, char **argv, int argc, int max, int flags) {
    if (x_init() < 0) return 0 - 1;
    xargv = argv;
    xargc = argc;
    xmax = max;
    xflags = flags;
    xstart = xused;
    xhave = flags & XF_ONE;
    xwild = 0;
    x_atnone = 0;
    x_lockq = 0;
    if ((flags & XF_TILDE) && *w == '~') w = x_tilde(w);
    x_word(w, w + ustrlen(w), 0, 0);
    x_field();
    return xerr ? 0 - 1 : xargc;
}

// ---- redirections ----
//
// Made on the shell's own descriptors, each one's old self kept to put
// back (rd_undo) once the command has run or been spawned: a spawned
// child has the table as it stood.
static int rd_fd[RD_MAX];
static int rd_save[RD_MAX];
static int rd_top;

static void rd_undo(int mark) {
    while (rd_top > mark) {
        --rd_top;
        if (rd_fd[rd_top] == 0) --fd0_moved;
        sh_restorefd(rd_save[rd_top], rd_fd[rd_top]);
    }
    if (ntmp) tmp_reap();
}

// the redirections made since MARK kept: the shell's own descriptors now
// (exec with no command), the old ones they were saved from closed
static void rd_keep(int mark) {
    while (rd_top > mark) {
        --rd_top;
        if (rd_fd[rd_top] == 0) --fd0_moved;
        if (rd_save[rd_top] >= 0) uclose(rd_save[rd_top]);
    }
}

// here-document K's body, expanded unless its word was quoted, into a
// file: that open to read, or -1
static int hd_open(int k) {
    char nm[PATHW];
    char *b, *t, *x, *ls;
    int fd, n, i, j, ok;
    n = hd_n[k];
    if (!(t = (char *)ualloc(n + 1))) { ufprintf(STDERR, "sh: out of memory\n"); return 0 - 1; }
    // <<-: the tabs that begin its lines go
    b = usrc + hd_o[k];
    i = 0; j = 0;
    while (i < n) {
        if (hd_dash[k] && (i == 0 || b[i - 1] == C_NL)) { while (i < n && b[i] == C_TAB) ++i; if (i >= n) break; }
        t[j] = b[i]; ++j; ++i;
    }
    t[j] = 0;
    sh_tmpname(nm);
    if ((fd = uopen(nm, O_WR + O_CREATE + O_TRUNCATE)) < 0) { ufprintf(STDERR, "sh: cannot create %s for a here-document\n", nm); free(t); return 0 - 1; }
    ok = 1;
    if (hd_q[k]) { if (write(fd, t, j) != j) ok = 0; }
    else {
        // a line (and those a \ continues) at a time: the pool is not that big
        ls = t;
        while (*ls && ok) {
            i = 0;
            while (ls[i] && ls[i] != C_NL) { if (ls[i] == C_BS && ls[i + 1]) ++i; ++i; }
            if (ls[i]) ++i;
            if (!(x = x_str(ls, ls + i, XF_HD))) ok = 0;
            else { n = ustrlen(x); if (write(fd, x, n) != n) ok = 0; free(x); }
            ls = ls + i;
        }
    }
    uclose(fd);
    free(t);
    tmp_add(nm);
    if (!ok) { ufprintf(STDERR, "sh: a here-document could not be written\n"); return 0 - 1; }
    return uopen(nm, O_RD);
}

// the redirections among tokens S to E, in order: 0, or 1 (said why;
// what was made is undone by rd_undo, as when it went well)
static int rd_apply(int s, int e) {
    char hn[PATHW];
    char *one[2];
    char *target;
    int i, fd, op, nfd, flags, close, src, cst[4];
    i = s;
    while (i < e) {
        if (tk_t[i] == TK_WORD) { ++i; continue; }
        if (tk_t[i] == TK_OP && (tk_v[i] < OP_LESS || tk_v[i] > OP_CLOBBER)) { ++i; continue; }
        fd = 0 - 1;
        if (tk_t[i] == TK_IONUM) { fd = tk_v[i]; ++i; }
        op = tk_v[i];
        if (fd < 0) fd = (op == OP_LESS || op == OP_DLESS || op == OP_DLESSDASH || op == OP_LESSAND || op == OP_LESSGREAT || op == OP_TLESS) ? 0 : 1;
        if (fd > 63) { sh_ep(); ufprintf(STDERR, "%d: Bad file descriptor\n", fd); return 1; }
        if (rd_top >= RD_MAX) { ufprintf(STDERR, "sh: more than %d redirections at once\n", RD_MAX); return 1; }
        rd_fd[rd_top] = fd;
        rd_save[rd_top] = sh_savefd(fd);
        ++rd_top;
        if (fd == 0) ++fd0_moved;
        close = 0; src = 0 - 1; nfd = 0 - 1;
        if (op == OP_DLESS || op == OP_DLESSDASH) {
            if ((nfd = hd_open(tk_v[i + 1])) < 0) return 1;
        }
        else {
            // no wildcards in a redirection's word, as POSIX's sh and ash (not bash)
            if (sh_expand(tk_w[i + 1], one, 0, 1, XF_ONE | XF_TILDE) < 0) return 1;
            target = one[0];
            // <<< WORD: WORD and a newline, as a here-document's body
            if (op == OP_TLESS) {
                sh_tmpname(hn);
                if ((nfd = uopen(hn, O_WR + O_CREATE + O_TRUNCATE)) < 0) { ufprintf(STDERR, "sh: cannot create %s for <<<\n", hn); return 1; }
                write(nfd, target, ustrlen(target));
                write(nfd, "\n", 1);
                uclose(nfd);
                if ((nfd = uopen(hn, O_RD)) < 0) return 1;
                if (uunlink(hn) < 0) tmp_add(hn);
            }
            else if (op == OP_LESSAND || op == OP_GREATAND) {
                if (!ustrcmp(target, "-")) close = 1;
                else if (sh_digits(target)) src = sh_atoi(target);
                else { sh_ep(); ufprintf(STDERR, "%s: Bad file descriptor\n", target); return 1; }
            }
            else {
                if (op == OP_LESS) flags = O_RD;
                else if (op == OP_DGREAT) flags = O_WR + O_CREATE + O_APPEND_;
                else if (op == OP_LESSGREAT) flags = O_RDWR + O_CREATE;
                else flags = O_WR + O_CREATE + O_TRUNCATE;
                // set -C: > does not replace a file that is there (>| does)
                if (op == OP_GREAT && opt_C && ustat(target, cst) == 0 && cst[0] == 2) {
                    sh_ep(); ufprintf(STDERR, "can't create %s: File exists\n", target);
                    return 1;
                }
                if ((nfd = uopen(target, flags)) < 0) {
                    sh_ep();
                    if (op == OP_LESS) ufprintf(STDERR, "can't open %s: %s\n", target, nfd == 0 - 13 ? "Permission denied" : "no such file");
                    else ufprintf(STDERR, "can't create %s: %s\n", target, nfd == 0 - 13 ? "Permission denied" : nfd == 0 - 21 ? "Is a directory" : "nonexistent directory");
                    return 1;
                }
            }
        }
        if (close) uclose(fd);
        else if (src >= 0) {
            if (src != fd && udup2(src, fd) < 0) { sh_ep(); ufprintf(STDERR, "dup2(%d,%d): Bad file descriptor\n", src, fd); return 1; }
        }
        else if (nfd != fd) { udup2(nfd, fd); uclose(nfd); }
        i = i + 2;
    }
    return 0;
}

// ---- what spawn hands on ----
//
// The exported variables, and the NAME=VALUE words of tokens S to E
// before the command's name, which are its alone: 0, or 1 (said why).
// Each is expanded once those before it are made, as POSIX has it (b=$a
// c=$b cmd: c is a's value): they are the shell's own while the next ones
// are expanded, and put back after (sv_push; until 2026-12-27 each saw the
// variables as they were before the command).
static int env_make(int s, int e) {
    char **env;
    char *one[2];
    char *v;
    int i, k, n, na, j, dup, mark, vi;
    na = 0;
    i = s;
    while (i < e) {
        if (tk_t[i] != TK_WORD) { i = i + (tk_t[i] == TK_IONUM ? 3 : 2); continue; }
        if (!sh_assign(tk_w[i])) break;
        ++na;
        ++i;
    }
    if (!na && !env_dirty) return 0;
    if (!(env = (char **)ualloc((nvars + na + 1) * sizeof(char *)))) { ufprintf(STDERR, "sh: out of memory\n"); return 1; }
    k = 0;
    i = s;
    mark = sv_top;
    while (i < e && k < na) {
        if (tk_t[i] != TK_WORD) { i = i + (tk_t[i] == TK_IONUM ? 3 : 2); continue; }
        n = sh_assign(tk_w[i]);
        if (sh_expand(tk_w[i] + n + 1, one, 0, 1, XF_ONE | XF_TILDE | XF_ASG) < 0) { sv_pop(mark); while (k) { --k; free(env[k]); } free(env); return 1; }
        if (!(v = (char *)ualloc(n + ustrlen(one[0]) + 2))) break;
        j = 0;
        while (j < n) { v[j] = tk_w[i][j]; ++j; }
        v[n] = '=';
        ustrcpy(v + n + 1, one[0]);
        env[k] = v;
        // the shell's for a while, where another follows to see it
        if (k + 1 < na && !((vi = v_find(tk_w[i], n)) >= 0 && (sh_vfl[vi] & V_RO)) && !sv_push(tk_w[i], n)) sh_setvar(tk_w[i], n, v + n + 1);
        ++k;
        ++i;
    }
    sv_pop(mark);
    na = k;
    i = 0;
    while (i < nvars) {
        if (sh_vfl[i] & V_EXPORT) {
            // a NAME=VALUE before the command wins over the variable
            n = 0;
            while (sh_vars[i][n] != '=') ++n;
            dup = 0;
            j = 0;
            while (j < na) { if (sh_isvar(env[j], sh_vars[i], n)) dup = 1; ++j; }
            if (!dup) { env[k] = sh_vars[i]; ++k; }
        }
        ++i;
    }
    env[k] = 0;
    if (uenviron_set(env) < 0) ufprintf(STDERR, "sh: no memory for the environment\n");
    j = 0;
    while (j < na) { free(env[j]); ++j; }
    free(env);
    env_dirty = na > 0;     // the next command's is the variables' alone again
    return 0;
}

// ---- builtins ----

static int fl_brk, fl_cont, fl_ret;   // break, continue (levels left), return pending
static int loopdepth;

static int flow() {
    return fl_brk || fl_cont || fl_ret || sh_exiting;
}

// echo: its words with a space between, and a newline, in one write
static char echo_buf[512];
// echo [-neE] [ARG...], as ash's and bash's: -n no newline at the end, -e
// the escapes below, -E none (the default); the options together (-ne) and
// only before the first word that is not one. \c ends the output there.
static int echo_esc(char *a, char *b, int *k, int *stop) {
    int c, v, n;
    while ((c = *a)) {
        ++a;
        if (c != C_BS || !*a) { b[*k] = c; ++*k; continue; }
        c = *a;
        ++a;
        if (c == 'n') c = C_NL;
        else if (c == 't') c = C_TAB;
        else if (c == 'r') c = 13;
        else if (c == 'a') c = 7;
        else if (c == 'b') c = 8;
        else if (c == 'f') c = 12;
        else if (c == 'v') c = 11;
        else if (c == 'e') c = 27;
        else if (c == 'c') { *stop = 1; return 0; }
        else if (c == '0') {
            v = 0; n = 0;
            while (n < 3 && *a >= '0' && *a <= '7') { v = v * 8 + (*a - '0'); ++a; ++n; }
            c = v & 255;
        }
        else if (c == 'x' && ((*a >= '0' && *a <= '9') || (*a >= 'a' && *a <= 'f') || (*a >= 'A' && *a <= 'F'))) {
            v = 0; n = 0;
            while (n < 2 && ((*a >= '0' && *a <= '9') || (*a >= 'a' && *a <= 'f') || (*a >= 'A' && *a <= 'F'))) {
                v = v * 16 + (*a <= '9' ? *a - '0' : (*a | 32) - 'a' + 10);
                ++a; ++n;
            }
            c = v;
        }
        else if (c != C_BS) { b[*k] = C_BS; ++*k; }
        b[*k] = c;
        ++*k;
    }
    return 0;
}

static int bi_echo(char **argv, int argc) {
    char *b, *a;
    int i, n, k, j, nl, esc, ok, stop;
    nl = 1;
    esc = 0;
    i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1]) {
        a = argv[i] + 1;
        ok = 1;
        j = 0;
        while (a[j]) { if (a[j] != 'n' && a[j] != 'e' && a[j] != 'E') ok = 0; ++j; }
        if (!ok) break;
        j = 0;
        while (a[j]) { if (a[j] == 'n') nl = 0; else if (a[j] == 'e') esc = 1; else esc = 0; ++j; }
        ++i;
    }
    n = 1;
    j = i;
    while (j < argc) { n = n + ustrlen(argv[j]) + 1; ++j; }
    b = echo_buf;
    if (n + 1 > 512 && !(b = (char *)ualloc(n + 1))) { ufprintf(STDERR, "sh: out of memory\n"); return 1; }
    k = 0;
    stop = 0;
    while (i < argc && !stop) {
        if (esc) echo_esc(argv[i], b, &k, &stop);
        else k = ustrcpy(b + k, argv[i]) - b - 1;
        if (i + 1 < argc && !stop) { b[k] = ' '; ++k; }
        ++i;
    }
    if (nl && !stop) { b[k] = C_NL; ++k; }
    i = k ? sh_write(STDOUT, b, k) : 0;
    if (b != echo_buf) free(b);
    return i == k ? 0 : 1;
}

// ---- test, [ ----
//
// POSIX's: -e -f -d -s -r -w -x -n -z FILE/STRING, = != < > for strings,
// -eq -ne -lt -le -gt -ge for numbers, -nt -ot for files' ages, ! ( ) -a -o.
static char **t_av;
static int t_n, t_i, t_err;

static int t_isint(char *s) {
    if (*s == '-' || *s == '+') ++s;
    return sh_digits(s);
}

static int t_unop(char *s) {
    if (s[0] != '-' || !s[1] || s[2]) return 0;
    return x_in("efdsrwxnzLhpbcStgukO", s[1]);
}

static int t_binop(char *s) {
    return !ustrcmp(s, "=") || !ustrcmp(s, "!=") || !ustrcmp(s, "<") || !ustrcmp(s, ">") ||
           !ustrcmp(s, "-eq") || !ustrcmp(s, "-ne") || !ustrcmp(s, "-lt") || !ustrcmp(s, "-le") ||
           !ustrcmp(s, "-gt") || !ustrcmp(s, "-ge") || !ustrcmp(s, "-nt") || !ustrcmp(s, "-ot") || !ustrcmp(s, "==");
}

static int t_unary(char *op, char *a) {
    int st[4], c, sx[ST_WORDS];
    c = op[1];
    if (c == 'n') return *a != 0;
    if (c == 'z') return *a == 0;
    if (c == 't') return uwinsize(sh_atoi(a)) >= 0;
    // -L -h: a symbolic link, whatever it names (nothing too)
    if (c == 'L' || c == 'h') return ulstat2(a, st, 1) == 0 && st[0] == 4;
    if (ustat(a, st) < 0) return 0;
    if (c == 'e' || c == 'r' || c == 'w') return 1;
    if (c == 'f') return st[0] == 2;
    if (c == 'd') return st[0] == 1;
    if (c == 's') return st[0] != 2 || st[1] > 0;
    if (c == 'x') return st[0] == 1 || st[2];
    if (ustat2(a, sx, ST_WORDS) < 0) return 0;
    // the file's type and mode bits, as POSIX's S_IF* and S_IS*
    if (c == 'p') return (sx[ST_MODE] & 61440) == 4096;
    if (c == 'c') return (sx[ST_MODE] & 61440) == 8192;
    if (c == 'b') return (sx[ST_MODE] & 61440) == 24576;
    if (c == 'S') return (sx[ST_MODE] & 61440) == 49152;
    if (c == 'u') return (sx[ST_MODE] & 2048) != 0;
    if (c == 'g') return (sx[ST_MODE] & 1024) != 0;
    if (c == 'k') return (sx[ST_MODE] & 512) != 0;
    if (c == 'O') return sx[ST_UID] == ugeteuid();
    return 0;
}

static int t_binary(char *a, char *op, char *b) {
    int x, y, sa[4], sb[4];
    if (!ustrcmp(op, "=") || !ustrcmp(op, "==")) return !ustrcmp(a, b);
    if (!ustrcmp(op, "!=")) return ustrcmp(a, b) != 0;
    if (!ustrcmp(op, "<")) return ustrcmp(a, b) < 0;
    if (!ustrcmp(op, ">")) return ustrcmp(a, b) > 0;
    if (op[1] == 'n' && op[2] == 't') { if (ustat(a, sa) < 0) return 0; if (ustat(b, sb) < 0) return 1; return sa[3] > sb[3]; }
    if (op[1] == 'o' && op[2] == 't') { if (ustat(b, sb) < 0) return 0; if (ustat(a, sa) < 0) return 1; return sa[3] < sb[3]; }
    if (!t_isint(a) || !t_isint(b)) { ufprintf(STDERR, "test: %s: a number was wanted\n", t_isint(a) ? b : a); t_err = 1; return 0; }
    x = sh_atoi(a + (*a == '+'));
    y = sh_atoi(b + (*b == '+'));
    if (op[1] == 'e') return x == y;
    if (op[1] == 'n') return x != y;
    if (op[1] == 'l') return op[2] == 't' ? x < y : x <= y;
    return op[2] == 't' ? x > y : x >= y;
}

static int t_or();

static int t_prim() {
    int r;
    char *a;
    if (t_i >= t_n) { t_err = 1; return 0; }
    a = t_av[t_i];
    if (!ustrcmp(a, "!")) { ++t_i; return !t_prim(); }
    if (!ustrcmp(a, "(") && t_i + 1 < t_n) {
        ++t_i;
        r = t_or();
        if (t_i >= t_n || ustrcmp(t_av[t_i], ")")) { t_err = 1; return 0; }
        ++t_i;
        return r;
    }
    if (t_i + 2 < t_n + 0 && t_binop(t_av[t_i + 1])) { t_i = t_i + 3; return t_binary(a, t_av[t_i - 2], t_av[t_i - 1]); }
    if (t_i + 2 == t_n && t_binop(t_av[t_i + 1])) { t_err = 1; return 0; }
    if (t_unop(a) && t_i + 1 < t_n) { t_i = t_i + 2; return t_unary(a, t_av[t_i - 1]); }
    ++t_i;
    return *a != 0;
}

static int t_and() {
    int r, s;
    r = t_prim();
    while (t_i < t_n && !ustrcmp(t_av[t_i], "-a")) { ++t_i; s = t_prim(); r = r && s; }
    return r;
}

static int t_or() {
    int r, s;
    r = t_and();
    while (t_i < t_n && !ustrcmp(t_av[t_i], "-o")) { ++t_i; s = t_and(); r = r || s; }
    return r;
}

// AV's N arguments: 1 true, 0 false, by POSIX's rules for four or fewer
static int t_eval(char **av, int n) {
    if (n == 0) return 0;
    if (n == 1) return *av[0] != 0;
    if (n == 2) {
        if (!ustrcmp(av[0], "!")) return *av[1] == 0;
        if (t_unop(av[0])) return t_unary(av[0], av[1]);
        t_err = 1;
        return 0;
    }
    if (n == 3) {
        if (t_binop(av[1])) return t_binary(av[0], av[1], av[2]);
        if (!ustrcmp(av[1], "-a")) return *av[0] && *av[2];
        if (!ustrcmp(av[1], "-o")) return *av[0] || *av[2];
        if (!ustrcmp(av[0], "!")) return !t_eval(av + 1, 2);
        if (!ustrcmp(av[0], "(") && !ustrcmp(av[2], ")")) return *av[1] != 0;
    }
    if (n == 4) {
        if (!ustrcmp(av[0], "!")) return !t_eval(av + 1, 3);
        if (!ustrcmp(av[0], "(") && !ustrcmp(av[3], ")")) return t_eval(av + 1, 2);
    }
    t_av = av; t_n = n; t_i = 0;
    return t_or();
}

static int bi_test(char **argv, int argc) {
    int r;
    if (!ustrcmp(argv[0], "[")) {
        if (argc < 2 || ustrcmp(argv[argc - 1], "]")) { ufprintf(STDERR, "[: no ] at the end\n"); return 2; }
        --argc;
    }
    t_err = 0;
    t_av = argv + 1; t_n = argc - 1; t_i = 0;
    r = t_eval(argv + 1, argc - 1);
    if (!t_err && t_n > 4 && t_i < t_n) t_err = 1;
    if (t_err) { ufprintf(STDERR, "%s: a bad expression\n", argv[0]); return 2; }
    return r ? 0 : 1;
}

// ---- read [-r] [NAME...] ----
//
// A line of fd 0 into the NAMEs, split at IFS, the last taking the rest;
// REPLY with none. Without -r a \ keeps the next character, and \ at the
// line's end goes on to the next. 1 at the end of input.
// read's -t: wait for FD to have something (or its end) until DEADLINE
// (machine ms); 0 when it is time
static int rd_wait(int fd, int deadline) {
    int t[2];
    while (1) {
        if (fd == STDIN && script_fd == STDIN && !fd0_moved && rdpos < rdlen) return 1;
        if (uavail(fd) != 0) return 1;
        if (uclock(1, t) < 0 || t[0] * 1000 + t[1] / 1000000 >= deadline) return 0;
        umsleep(10);
    }
    return 1;
}

static int rd_getfd(int fd) {
    char b[2];
    if (fd == STDIN) return rd_getc();
    if (uread(fd, b, 1) != 1) return 0 - 1;
    return b[0] & 255;
}

// read [-rs] [-p PROMPT] [-n N] [-t SECS] [-u FD] [-d DELIM] [NAME...]: a
// line (to DELIM, or N characters) split at IFS into the NAMEs, REPLY with
// none. -p's PROMPT goes to stderr when FD is a terminal; -s does not echo
// on a terminal; -t gives up after SECS (status 1, as ash's).
static int bi_read(char **argv, int argc) {
    char *b, *m, *ifs, *nb, *prompt, *a, *v;
    int raw, k, c, n, cap, i, j, eof, s, last, nmax, silent, fd, delim, deadline, quiet, tw[UTW_WORDS], tq[UTW_WORDS], t[2], ms, f;
    raw = 0; prompt = 0; nmax = 0 - 1; silent = 0; fd = STDIN; delim = C_NL; deadline = 0 - 1;
    k = 1;
    while (k < argc && argv[k][0] == '-' && argv[k][1]) {
        if (!ustrcmp(argv[k], "--")) { ++k; break; }
        a = argv[k] + 1;
        while (*a) {
            c = *a;
            ++a;
            if (c == 'r') raw = 1;
            else if (c == 's') silent = 1;
            else if (c == 'p' || c == 'n' || c == 't' || c == 'u' || c == 'd') {
                if (*a) { v = a; a = a + ustrlen(a); }
                else if (k + 1 < argc) { ++k; v = argv[k]; }
                else { ufprintf(STDERR, "read: -%c: a value is wanted\n", c); return 2; }
                if (c == 'p') prompt = v;
                else if (c == 'n') nmax = sh_atoi(v);
                else if (c == 'u') fd = sh_atoi(v);
                else if (c == 'd') delim = v[0];
                else {
                    // SECS, with a fraction
                    ms = 0;
                    while (*v >= '0' && *v <= '9') { ms = ms * 10 + (*v - '0'); ++v; }
                    ms = ms * 1000;
                    if (*v == '.') { ++v; f = 100; while (*v >= '0' && *v <= '9') { ms = ms + (*v - '0') * f; f = f / 10; ++v; } }
                    if (uclock(1, t) == 0) deadline = t[0] * 1000 + t[1] / 1000000 + ms;
                }
            }
            else { ufprintf(STDERR, "read: -%c: no such option\n", c); return 2; }
        }
        ++k;
    }
    if (prompt && (uwinsize(fd) >= 0 || sh_is_console(fd))) ufprintf(STDERR, "%s", prompt);
    quiet = 0;
    if (silent && uptyattr(fd, 0, tw) == 0) {
        i = 0;
        while (i < UTW_WORDS) { tq[i] = tw[i]; ++i; }
        tq[UTW_LFLAG] = tq[UTW_LFLAG] & ~8;   // ECHO
        quiet = uptyattr(fd, 1, tq) == 0;
    }
    cap = 256;
    if (!(b = (char *)ualloc(2 * cap))) { ufprintf(STDERR, "sh: out of memory\n"); return 1; }
    n = 0;
    eof = 0;
    while (nmax < 0 || n < nmax) {
        if (deadline >= 0 && !rd_wait(fd, deadline)) { eof = 1; break; }
        if ((c = rd_getfd(fd)) < 0) { eof = 1; break; }
        if (c == delim) break;
        if (c == C_BS && !raw) {
            if ((c = rd_getfd(fd)) < 0) { eof = 1; break; }
            if (c == C_NL && delim == C_NL) continue;
            s = 1;
        }
        else s = 0;
        if (n + 1 >= cap) {
            if (cap * 2 > SRC_MAX || !(nb = (char *)ualloc(4 * cap))) break;
            i = 0;
            while (i < n) { nb[i] = b[i]; nb[2 * cap + i] = b[cap + i]; ++i; }
            free(b);
            b = nb;
            cap = cap * 2;
        }
        b[n] = c;
        b[cap + n] = s;
        ++n;
    }
    b[n] = 0;
    m = b + cap;
    ifs = x_ifs();
    i = 0;
    while (i < n && !m[i] && x_in(ifs, b[i]) && x_ws(b[i])) ++i;
    if (k >= argc) { sh_setvar("REPLY", 5, b); free(b); if (quiet) uptyattr(fd, 1, tw); return eof ? 1 : 0; }
    while (k < argc) {
        last = k == argc - 1;
        if (!sh_isname(argv[k])) { ufprintf(STDERR, "read: %s: not a name\n", argv[k]); free(b); return 2; }
        j = i;
        if (last) {
            j = n;
            while (j > i && !m[j - 1] && x_in(ifs, b[j - 1]) && x_ws(b[j - 1])) --j;
        }
        else while (j < n && (m[j] || !x_in(ifs, b[j]))) ++j;
        c = b[j];
        b[j] = 0;
        sh_setvar(argv[k], ustrlen(argv[k]), b + i);
        b[j] = c;
        i = j;
        // past the field's end: white space, one other IFS character, white space
        while (i < n && !m[i] && x_in(ifs, b[i]) && x_ws(b[i])) ++i;
        if (i < n && !m[i] && x_in(ifs, b[i]) && !x_ws(b[i])) {
            ++i;
            while (i < n && !m[i] && x_in(ifs, b[i]) && x_ws(b[i])) ++i;
        }
        ++k;
    }
    free(b);
    if (quiet) uptyattr(fd, 1, tw);
    return eof ? 1 : 0;
}

// ---- set, export, unset, local, shift ----

// VALUE as a word that reads back as itself: 'it''s' is 'it'\''s'
static void sh_putq(char *v) {
    char q[2];
    q[1] = 0;
    uputs("'");
    while (*v) {
        if (*v == C_SQ) uputs("'\\''");
        else { q[0] = *v; uputs(q); }
        ++v;
    }
    uputs("'");
}

static void sh_listvars(int exported) {
    int i, n;
    char *s;
    i = 0;
    while (i < nvars) {
        if (!exported || (sh_vfl[i] & V_EXPORT)) {
            s = sh_vars[i];
            n = 0;
            while (s[n] != '=') ++n;
            if (exported) uputs("export ");
            s[n] = 0;
            uputs(s);
            s[n] = '=';
            uputs("=");
            sh_putq(s + n + 1);
            uputs("\n");
        }
        ++i;
    }
}

// set's options: a letter's flag (0 for none), and the -o names
static int *opt_ref(int c) {
    if (c == 'e') return &opt_e;
    if (c == 'x') return &opt_x;
    if (c == 'u') return &opt_u;
    if (c == 'f') return &opt_f;
    if (c == 'n') return &opt_n;
    if (c == 'v') return &opt_v;
    if (c == 'C') return &opt_C;
    if (c == 'a') return &opt_a;
    return 0;
}

static char *opt_lname(int k) {
    if (k == 0) return "allexport";
    if (k == 1) return "errexit";
    if (k == 2) return "noclobber";
    if (k == 3) return "noexec";
    if (k == 4) return "noglob";
    if (k == 5) return "nounset";
    if (k == 6) return "pipefail";
    if (k == 7) return "verbose";
    if (k == 8) return "xtrace";
    return 0;
}

static int *opt_lref(int k) {
    if (k == 6) return &opt_pf;
    return opt_ref(k == 0 ? 'a' : k == 1 ? 'e' : k == 2 ? 'C' : k == 3 ? 'n' : k == 4 ? 'f' : k == 5 ? 'u' : k == 7 ? 'v' : k == 8 ? 'x' : 0);
}

// set -o NAME / +o NAME: 0, or -1 for a name there is none of. The ones
// that mean nothing here (no job control, no other editing) are taken
// and left as they are, as scripts and configure's `set -o posix` ask
static int opt_byname(char *name, int on) {
    int k;
    char *n;
    k = 0;
    while ((n = opt_lname(k))) {
        if (!ustrcmp(n, name)) { *opt_lref(k) = on; return 0; }
        ++k;
    }
    if (!ustrcmp(name, "posix") || !ustrcmp(name, "monitor") || !ustrcmp(name, "notify") || !ustrcmp(name, "ignoreeof")
        || !ustrcmp(name, "vi") || !ustrcmp(name, "emacs") || !ustrcmp(name, "nolog") || !ustrcmp(name, "hashall")) return 0;
    return 0 - 1;
}

// set -o: each option, on or off; set +o: as commands that set them so
static void opt_list(int on) {
    int k;
    char *n;
    k = 0;
    while ((n = opt_lname(k))) {
        if (on) uprintf("%-16s%s\n", n, *opt_lref(k) ? "on" : "off");
        else uprintf("set %co %s\n", *opt_lref(k) ? '-' : '+', n);
        ++k;
    }
}

static int bi_set(char **argv, int argc) {
    int k, j, on, c, *o;
    if (argc == 1) { sh_listvars(0); return 0; }
    k = 1;
    while (k < argc && (argv[k][0] == '-' || argv[k][0] == '+') && argv[k][1]) {
        if (!ustrcmp(argv[k], "--")) { ++k; return pos_set(argv + k, argc - k); }
        on = argv[k][0] == '-';
        if (argv[k][1] == 'o' && !argv[k][2]) {
            if (k + 1 >= argc) { opt_list(on); return 0; }
            if (opt_byname(argv[k + 1], on) < 0) { ufprintf(STDERR, "set: -o %s: no such option\n", argv[k + 1]); return 2; }
            k = k + 2;
            continue;
        }
        j = 1;
        while ((c = argv[k][j])) {
            if (!(o = opt_ref(c))) { ufprintf(STDERR, "set: -%c: no such option\n", c); return 2; }
            *o = on;
            ++j;
        }
        ++k;
    }
    if (k < argc) return pos_set(argv + k, argc - k);
    return 0;
}

static int bi_export(char **argv, int argc) {
    int k, n, i, bad;
    if (argc == 1 || (argc == 2 && !ustrcmp(argv[1], "-p"))) { sh_listvars(1); return 0; }
    bad = 0;
    k = 1;
    while (k < argc) {
        n = sh_assign(argv[k]);
        if (n) sh_setvar(argv[k], n, argv[k] + n + 1);
        else n = ustrlen(argv[k]);
        if (!n || (!sh_assign(argv[k]) && !sh_isname(argv[k]))) { ufprintf(STDERR, "export: %s: not a name\n", argv[k]); bad = 1; }
        else if ((i = v_find(argv[k], n)) >= 0) v_flags(i, sh_vfl[i] | V_EXPORT);
        ++k;
    }
    return bad;
}

static int bi_unset(char **argv, int argc) {
    int k, fns, i, bad;
    char *a;
    fns = 0;
    bad = 0;
    k = 1;
    // -f, -v, and -- to end them; another is refused (2), as ash does
    while (k < argc && argv[k][0] == '-' && argv[k][1]) {
        a = argv[k];
        ++k;
        if (!ustrcmp(a, "--")) break;
        // each letter its own option, as getopt reads them (unset -ff f)
        ++a;
        while (*a) {
            if (*a == 'f') fns = 1;
            else if (*a == 'v') fns = 0;
            else {
                sh_bep("unset"); ufprintf(STDERR, "illegal option -%c\n", *a);
                if (!interactive && !cmd_soft) { sh_exiting = 1; sh_status = 2; }
                return 2;
            }
            ++a;
        }
    }
    while (k < argc) {
        // a variable's name, or none ("-" among them): said, 2
        if (!fns && !sh_isname(argv[k])) {
            sh_bep("unset"); ufprintf(STDERR, "%s: bad variable name\n", argv[k]);
            if (!interactive && !cmd_soft) { sh_exiting = 1; sh_status = 2; }
            return 2;
        }
        if (fns) { if ((i = fn_find(argv[k])) >= 0) fn_unset(i); }
        else if ((i = v_find(argv[k], ustrlen(argv[k]))) >= 0) {
            if (sh_vfl[i] & V_RO) {
                sh_bep("unset"); ufprintf(STDERR, "%s: is read only\n", argv[k]);
                bad = 1;
                if (!interactive && !cmd_soft) { sh_exiting = 1; sh_status = 2; }
            }
            else v_unset(i);
        }
        ++k;
    }
    return bad;
}

// local NAME[=VALUE]...: NAME as it is now comes back when the function returns
static int fn_svbase;      // sv_top as the function running began: its locals are above
static int bi_local(char **argv, int argc) {
    int k, n, i, j, again;
    if (!fn_depth) { sh_bep("local"); ufprintf(STDERR, "not in a function\n"); return 1; }
    k = 1;
    while (k < argc) {
        n = sh_assign(argv[k]);
        if (!n) n = ustrlen(argv[k]);
        if (!sh_namechar(argv[k][0], 1)) { ufprintf(STDERR, "local: %s: not a name\n", argv[k]); return 1; }
        if ((i = v_find(argv[k], n)) >= 0 && (sh_vfl[i] & V_RO)) { ufprintf(STDERR, "local: %.*s: is read only\n", n, argv[k]); return 1; }
        // already this function's local: left as it is (local x; x=1; local x keeps 1)
        again = 0;
        j = fn_svbase;
        while (j < sv_top) { if (ustrlen(sv_name[j]) == n && !ustrcmp_n(sv_name[j], argv[k], n)) again = 1; ++j; }
        if (!again && sv_push(argv[k], n)) return 1;
        if (argv[k][n] == '=') sh_setvar(argv[k], n, argv[k] + n + 1);
        else if (!again && (i = v_find(argv[k], n)) >= 0) v_unset(i);
        ++k;
    }
    return 0;
}

static int bi_shift(char **argv, int argc) {
    int n;
    n = argc > 1 ? sh_atoi(argv[1]) : 1;
    // past the end: nothing shifted, status 1, as ash (a number below 0 said)
    if (n < 0) { sh_bep("shift"); ufprintf(STDERR, "Illegal number: %d\n", n); return 2; }
    if (n > sh_npos) return 1;
    sh_pos = sh_pos + n;
    sh_npos = sh_npos - n;
    return 0;
}

// . FILE [ARG...]: FILE's commands in this shell; found by PATH if its name has no /
static int bi_dot(char **argv, int argc) {
    char path[PATHW];
    char *t, *d, **opos, **oblk;
    int st[4], n, i, r, onpos;
    if (argc < 2) { ufprintf(STDERR, ".: a file to read is wanted\n"); return 2; }
    ustrcpy(path, argv[1]);
    if (!sh_has(argv[1], "/") && (ustat(path, st) < 0 || st[0] != 2)) {
        if (!(d = v_get("PATH", 4))) d = sh_pathdef;
        while (*d) {
            n = 0;
            while (d[n] && d[n] != ':') ++n;
            if (n && n + ustrlen(argv[1]) + 2 <= PATHW) {
                i = 0;
                while (i < n) { path[i] = d[i]; ++i; }
                path[n] = '/';
                ustrcpy(path + n + 1, argv[1]);
                if (ustat(path, st) == 0 && st[0] == 2) break;
            }
            d = d + n;
            if (*d == ':') ++d;
        }
        if (!*d) ustrcpy(path, argv[1]);
    }
    // a file, or a device (. /dev/null)
    if (ustat(path, st) < 0 || st[0] == 1) { sh_bep("."); ufprintf(STDERR, "can't open '%s'\n", argv[1]); return 2; }
    n = st[1];
    if (n >= SRC_MAX * 16) { ufprintf(STDERR, ".: %s is too big\n", argv[1]); return 2; }
    if (!(t = (char *)ualloc(n + 2))) { ufprintf(STDERR, "sh: out of memory\n"); return 2; }
    n = uslurp(path, t, n + 1);
    if (n < 0) { free(t); sh_bep("."); ufprintf(STDERR, "can't open '%s'\n", argv[1]); return 2; }
    opos = sh_pos; onpos = sh_npos; oblk = pos_blk;
    if (argc > 2) { pos_blk = 0; pos_set(argv + 2, argc - 2); }
    ++dot_depth;
    u_nextline = 1;
    r = sh_unit(t, n, U_PROG, 1);
    --dot_depth;
    fl_ret = 0;
    if (argc > 2) { if (pos_blk) free(pos_blk); sh_pos = opos; sh_npos = onpos; pos_blk = oblk; }
    free(t);
    return r;
}

static int bi_eval(char **argv, int argc) {
    char *t;
    int n, i, r;
    n = 0;
    i = 1;
    while (i < argc) { n = n + ustrlen(argv[i]) + 1; ++i; }
    if (!n) return 0;
    if (!(t = (char *)ualloc(n + 1))) { ufprintf(STDERR, "sh: out of memory\n"); return 1; }
    t[0] = 0;
    i = 1;
    n = 0;
    while (i < argc) {
        n = ustrcpy(t + n, argv[i]) - t - 1;
        if (i + 1 < argc) { t[n] = ' '; ++n; t[n] = 0; }
        ++i;
    }
    sh_synerr = 0;
    r = sh_unit(t, n, U_PROG, 1);
    free(t);
    // a syntax error in eval's text ends a script, as POSIX's shell does
    if (sh_synerr && !interactive) { sh_exiting = 1; sh_status = 2; }
    return r;
}

static int bi_help() {
    uprintf("c4ix-sh: a POSIX shell's language (docs/c4ix-design.md, 6.1)\n");
    uprintf("  cmd [args] [< in] [> out] [>> out] [2> err] [2>&1] [<<END] [| cmd ...] [&]\n");
    uprintf("  a ; b   a && b   a || b   ! a   ( a )   { a; }   # a comment\n");
    uprintf("  if A; then B; elif C; then D; else E; fi   while A; do B; done   until ...\n");
    uprintf("  for X in A B C; do ...; done   case W in P1|P2) ...;; *) ...;; esac   f() { ...; }\n");
    uprintf("  'as written'  \"$X expands\"  \\x  $X ${X} ${X:-W} ${X#P} ${#X} $(cmd) $((1+2)) ~\n");
    uprintf("  $? $# $@ $* $0..$9 $$ $!   NAME=VALUE   NAME=VALUE cmd   wildcards * ? [a-z]\n");
    uprintf("builtins: : true false echo test [ cd pwd exit jobs wait kill rm mv break continue\n");
    uprintf("  return shift set unset export read local . eval exec umask help\n");
    uprintf("  trap printf command type hash getopts readonly alias unalias ulimit times\n");
    uprintf("  kill [-SIG] %%JOB | PID   default signal 15 (TERM)\n");
    uprintf("  wait [PID]                every job, or task PID\n");
    uprintf("  rm [-r] [-f] PATH...      -r: a directory and all in it\n");
    uprintf("  mv SRC DST | SRC... DIR   a new name, or moved (into DIR)\n");
    uprintf("  set [-aCefnuvx] [-o NAME] [--] [ARG...]  options, and $1 ...\n");
    uprintf("  exec [CMD [ARG...]]       CMD in the shell's place; with none, the\n");
    uprintf("                            redirections the shell's own from now on\n");
    uprintf("PATH=%s\n", v_get("PATH", 4) ? v_get("PATH", 4) : "");
    return 0;
}

// cd [DIR | -]: HOME without one, / without that
// cd [-L|-P] [DIR | -]: DIR, or HOME; - the one before (and said); a DIR
// that does not start with / or . is looked for along CDPATH first (and
// said when found there). -L and -P are taken: the kernel's working
// directory has its links resolved, so they come to the same here.
static int bi_cd(char **argv, int argc) {
    char cwd[PATHW], try[PATHW], one[PATHW];
    char *dir, *cp;
    int had, k, n, said, st[4];
    k = 1;
    while (k < argc && (!ustrcmp(argv[k], "-L") || !ustrcmp(argv[k], "-P") || !ustrcmp(argv[k], "--"))) ++k;
    if (k < argc) dir = argv[k];
    else if (!(dir = v_get("HOME", 4)) || !*dir) dir = "/";
    said = 0;
    if (!ustrcmp(dir, "-")) {
        if (!(dir = v_get("OLDPWD", 6))) { ufprintf(STDERR, "cd: no OLDPWD\n"); return 1; }
        said = 1;
    }
    else if (dir[0] != '/' && dir[0] != '.' && (cp = v_get("CDPATH", 6)) && *cp) {
        while (*cp) {
            n = 0;
            while (cp[n] && cp[n] != ':') ++n;
            if (n && n < PATHW) {
                k = 0;
                while (k < n) { one[k] = cp[k]; ++k; }
                one[n] = 0;
                if (upathjoin(try, PATHW, one, dir) >= 0 && ustat(try, st) == 0 && st[0] == 1) { dir = try; said = 1; break; }
            }
            cp = cp + n;
            if (*cp == ':') ++cp;
        }
    }
    had = ugetcwd(cwd, PATHW) > 0;
    if (uchdir(dir) < 0) { sh_bep("cd"); ufprintf(STDERR, "can't cd to %s: No such file or directory\n", dir); return 2; }
    if (had) sh_setvar("OLDPWD", 6, cwd);
    if (ugetcwd(cwd, PATHW) > 0) { sh_setvar("PWD", 3, cwd); if (said) uprintf("%s\n", cwd); }
    return 0;
}

// umask [MODE]: the shell's umask, which what it starts inherits and the
// kernel takes off the mode of what they make (F3, docs/c4ix-files.md):
// said in octal, or set from an octal MODE
static int bi_umask(char **argv, int argc) {
    int m, i;
    if (argc == 2 && !ustrcmp(argv[1], "-S")) { um_show(uumask(0 - 1)); return 0; }
    if (argc > 1 && (argv[1][0] < '0' || argv[1][0] > '7')) {
        m = uumask(0 - 1);
        uumask(m);
        if ((m = um_sym(argv[1], m)) < 0) { ufprintf(STDERR, "umask: %s: no such mode\n", argv[1]); return 1; }
        uumask(m & 511);
        return 0;
    }
    if (argc < 2) {
        m = uumask(0 - 1);
        uprintf("%c%c%c%c\n", '0', '0' + ((m >> 6) & 7), '0' + ((m >> 3) & 7), '0' + (m & 7));
        return 0;
    }
    m = 0;
    i = 0;
    while (argv[1][i]) {
        if (argv[1][i] < '0' || argv[1][i] > '7' || i > 3) { ufprintf(STDERR, "umask: %s: an octal mode, as 022\n", argv[1]); return 1; }
        m = m * 8 + argv[1][i] - '0';
        ++i;
    }
    uumask(m & 511);
    return 0;
}

// ---- signal names ----
//
// Linux's numbers and names, as kill -l, trap and kill -NAME take them:
// a name with or without SIG, in either case, or the number.
static char sig_buf[8];
static char *sig_names = "EXIT HUP INT QUIT ILL TRAP ABRT BUS FPE KILL USR1 SEGV USR2 PIPE ALRM TERM STKFLT CHLD CONT STOP TSTP TTIN TTOU URG XCPU XFSZ VTALRM PROF WINCH IO PWR SYS";
enum { TR_ERR = 32, TR_N = 33, TR_SIGS = 32 };

static char *sig_name(int n) {
    char *p;
    int k, i;
    if (n == TR_ERR) return "ERR";
    if (n < 0 || n >= TR_SIGS) return sh_num(n);
    p = sig_names;
    k = 0;
    while (k < n) { while (*p && *p != ' ') ++p; if (*p) ++p; ++k; }
    i = 0;
    while (p[i] && p[i] != ' ' && i < 7) { sig_buf[i] = p[i]; ++i; }
    sig_buf[i] = 0;
    return sig_buf;
}

static int sig_up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

// the condition S names: 0 EXIT, 1-31 a signal, TR_ERR; -1 none
static int sig_num(char *s) {
    char *p;
    int k, i;
    if (sh_digits(s)) { k = sh_atoi(s); return k < TR_SIGS ? k : 0 - 1; }
    if (sig_up(s[0]) == 'S' && sig_up(s[1]) == 'I' && sig_up(s[2]) == 'G') s = s + 3;
    if (sig_up(s[0]) == 'E' && sig_up(s[1]) == 'R' && sig_up(s[2]) == 'R' && !s[3]) return TR_ERR;
    p = sig_names;
    k = 0;
    while (*p) {
        i = 0;
        while (s[i] && p[i] != ' ' && p[i] && sig_up(s[i]) == p[i]) ++i;
        if (!s[i] && (!p[i] || p[i] == ' ')) return k;
        while (*p && *p != ' ') ++p;
        if (*p) ++p;
        ++k;
    }
    return 0 - 1;
}

// ---- trap ----
//
// trap [ACTION] CONDITION...: ACTION run when CONDITION comes -- EXIT (0)
// as the shell ends, ERR where a failure would end it under set -e, or a
// signal. '' ignores the signal; - (or a number alone first) puts the
// conditions back. A signal's trap runs between commands, never in the
// middle of one: the handler only notes it (tr_pend), and sh_runtraps runs
// what is noted after the command, or the program it waited for, is done
// -- with $? as it was, and never one trap inside another. In ( ... ) and
// $(...) the traps start unset, ignored ones staying ignored, their EXIT
// trap runs at their end, and the outer ones come back (tr_enter,
// tr_leave), as a forked subshell's would. A program the shell starts has
// every caught signal at its default, and an ignored one ignored: '' is the
// kernel's mark too (SYS_SIGIGN), which spawn and execve keep, as POSIX
// has it, so trap '' INT; prog leaves prog alone at a Ctrl-C. A signal
// ignored when a non-interactive shell started cannot be trapped or put
// back there (POSIX): as ash does, trap keeps the action, and lists it,
// but the signal stays ignored and the action never runs.
static char *tr_act[TR_N];     // the action; 0 none; "" ignored
static int tr_entry[TR_N];     // ignored at entry: 0 not asked, 1 yes, 2 no
static int tr_changed[TR_N];   // set by this shell (or the one it was forked from)
static int tr_pend[TR_N];
static int tr_any;             // a tr_pend is set
static int tr_running;
static int tr_st;          // $? as the trap running began: a bare exit in it exits with that
static void sh_on_int(int type, int sig, int mode, int a, int *bp, int *sp, int *returnpc);

static void tr_on_sig(int type, int sig, int mode, int a, int *bp, int *sp, int *returnpc) {
    if (sig > 0 && sig < TR_SIGS) { tr_pend[sig] = 1; tr_any = 1; }
}
static void tr_on_ign(int type, int sig, int mode, int a, int *bp, int *sp, int *returnpc) {}

static void tr_install(int s) {
    if (s < 1 || s >= TR_SIGS) return;
    tr_changed[s] = 1;
    if (!tr_act[s]) __c4_signal(s, (s == 2 && interactive) ? (int *)&sh_on_int : (int *)0);
    else if (!tr_act[s][0]) { __c4_signal(s, (int *)&tr_on_ign); usigign(s, 1); }
    else __c4_signal(s, (int *)&tr_on_sig);
}

// S ignored when this non-interactive shell started: asked of the kernel
// once, before the shell changed S itself
static int tr_ignored_at_entry(int s) {
    if (interactive || s < 1 || s >= TR_SIGS || tr_changed[s]) return 0;
    if (!tr_entry[s]) tr_entry[s] = usigign(s, 0 - 1) == 1 ? 1 : 2;
    return tr_entry[s] == 1;
}

// trap K's action run, $? kept as it was (unless it ends the shell)
static void tr_run(int k) {
    char *t;
    int keep;
    if (!tr_act[k] || !tr_act[k][0] || tr_running) return;
    if (!(t = sh_dup(tr_act[k], ustrlen(tr_act[k])))) return;
    keep = sh_last;
    tr_st = keep;
    ++tr_running;
    sh_unit(t, ustrlen(t), U_PROG, 1);
    --tr_running;
    free(t);
    sh_last = keep;
}

static void sh_runtraps() {
    int i;
    if (!tr_any || tr_running) return;
    tr_any = 0;
    i = 1;
    while (i < TR_SIGS) {
        if (tr_pend[i]) { tr_pend[i] = 0; tr_run(i); }
        ++i;
    }
}

// the EXIT trap, once, as the shell (or a subshell) ends with ST: what
// the shell ends with then (an exit in it says)
static int sh_exittrap(int st) {
    char *t;
    int ox;
    if (!tr_act[0] || !tr_act[0][0] || tr_running) return st;
    t = tr_act[0];
    tr_act[0] = 0;
    ox = sh_exiting;
    sh_exiting = 0;
    sh_last = st;
    tr_st = st;
    ++tr_running;
    sh_unit(t, ustrlen(t), U_PROG, 1);
    --tr_running;
    free(t);
    if (sh_exiting) st = sh_status;
    sh_exiting = ox;
    return st;
}

// The outer traps while a $(...) has set none of its own: what trap with
// no operands lists there, so that old=$(trap) keeps the shell's to eval
// later (POSIX; ash). A ( ... ) lists its own alone, as ash's. 0 once one
// is set, or outside.
static char **tr_outer;

// into a ( ... ) or $(...): the outer traps kept, the inner ones started
static char **tr_enter() {
    char **o;
    int i;
    if (!(o = (char **)ualloc((TR_N + 1) * sizeof(char *)))) return 0;
    o[TR_N] = (char *)tr_outer;
    tr_outer = 0;
    i = 0;
    while (i < TR_N) {
        o[i] = tr_act[i];
        tr_act[i] = (o[i] && !o[i][0]) ? sh_dup("", 0) : 0;
        if (o[i] && i > 0 && i < TR_SIGS) tr_install(i);
        ++i;
    }
    return o;
}

// out of it, with ST: its EXIT trap run, the outer traps back; the status
static int tr_leave(char **o, int st) {
    int i;
    if (!o) return st;
    st = sh_exittrap(st);
    i = 0;
    while (i < TR_N) {
        if (tr_act[i]) free(tr_act[i]);
        tr_act[i] = o[i];
        if (i > 0 && i < TR_SIGS) tr_install(i);
        tr_pend[i] = 0;
        ++i;
    }
    tr_outer = (char **)o[TR_N];
    free(o);
    return st;
}

static void tr_list() {
    char **t;
    int i;
    t = tr_outer ? tr_outer : tr_act;
    i = 0;
    while (i < TR_N) {
        if (t[i]) { uputs("trap -- "); sh_putq(t[i]); uprintf(" %s\n", sig_name(i)); }
        ++i;
    }
}

static int bi_trap(char **argv, int argc) {
    char *act;
    int k, s, bad;
    k = 1;
    if (k < argc && !ustrcmp(argv[k], "--")) ++k;
    if (k >= argc || (k + 1 == argc && !ustrcmp(argv[k], "-p"))) { tr_list(); return 0; }
    act = argv[k];
    // one operand that is a condition, or a number first: the conditions put back
    if (k + 1 == argc || sh_digits(act) || !ustrcmp(act, "-")) {
        if (ustrcmp(act, "-")) act = "-"; else ++k;
    }
    else ++k;
    bad = 0;
    while (k < argc) {
        s = sig_num(argv[k]);
        if (s < 0) { ufprintf(STDERR, "trap: %s: no such signal\n", argv[k]); bad = 1; }
        else if (s == 9 || s == 19) { ufprintf(STDERR, "trap: %s: cannot be caught\n", argv[k]); bad = 1; }
        else {
            tr_outer = 0;    // the subshell's own from now on
            if (tr_act[s]) free(tr_act[s]);
            tr_act[s] = !ustrcmp(act, "-") ? 0 : sh_dup(act, ustrlen(act));
            if (!tr_ignored_at_entry(s)) tr_install(s);
        }
        ++k;
    }
    return bad;
}

// ---- printf ----
//
// printf FORMAT [ARG...], POSIX's: %s %b %c %d %i %u %o %x %X %%, the flags
// - + space # 0, a width and a precision (or * for either), the format used
// again while ARGs are left, a missing ARG "" or 0. A number may be
// decimal, 0x hex, 0 octal, or 'c for c's code; one that is not is said,
// and the status is 1. %b takes echo -e's escapes, and \c there ends all
// output. The format's own escapes: \\ \a \b \f \n \r \t \v \NNN (\" is
// none, as POSIX and ash have it).
// There are no floats here: %e %f %g say so (plan-shell.md D5).
static char *pf_buf;
static int pf_n, pf_cap, pf_err, pf_stop;

static void pf_put(int c) {
    char *nb;
    int i;
    if (pf_n + 1 >= pf_cap) {
        if (!(nb = (char *)ualloc(pf_cap * 2 + 64))) return;
        i = 0;
        while (i < pf_n) { nb[i] = pf_buf[i]; ++i; }
        if (pf_buf) free(pf_buf);
        pf_buf = nb;
        pf_cap = pf_cap * 2 + 64;
    }
    pf_buf[pf_n] = c;
    ++pf_n;
}

static void pf_pad(int n, int c) { while (n > 0) { pf_put(c); --n; } }

static int pf_digit(int c, int base) {
    int d;
    if (c >= '0' && c <= '9') d = c - '0';
    else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
    else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
    else return 0 - 1;
    return d < base ? d : 0 - 1;
}

static int pf_num(char *a) {
    char *p, *q;
    int neg, v, base, d;
    if (!a || !*a) return 0;
    if (a[0] == C_SQ || a[0] == C_DQ) return a[1] & 255;
    p = a;
    while (*p == ' ' || *p == C_TAB) ++p;
    neg = 0;
    if (*p == '-') { neg = 1; ++p; } else if (*p == '+') ++p;
    base = 10;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { base = 16; p = p + 2; }
    else if (p[0] == '0' && p[1]) base = 8;
    q = p;
    v = 0;
    while ((d = pf_digit(*p, base)) >= 0) { v = v * base + d; ++p; }
    if (*p || p == q) { ufprintf(STDERR, "printf: %s: not a number\n", a); pf_err = 1; }
    return neg ? -v : v;
}

static void pf_int(int v, int conv, int fm, int fplus, int fsp, int falt, int fz, int width, int prec) {
    char dig[80];
    int nd, neg, base, bits, w, d, zeros, len, pad, q, r, sign, pre;
    base = conv == 'o' ? 8 : (conv == 'x' || conv == 'X') ? 16 : 10;
    w = sizeof(int) * 8;
    neg = 0;
    nd = 0;
    if (conv == 'd' || conv == 'i') {
        neg = v < 0;
        do { d = v % 10; if (d < 0) d = -d; dig[nd] = '0' + d; ++nd; v = v / 10; } while (v);
    }
    else if (base != 10) {
        bits = base == 8 ? 3 : 4;
        do {
            d = v & (base - 1);
            dig[nd] = d < 10 ? '0' + d : (conv == 'X' ? 'A' : 'a') + d - 10;
            ++nd;
            v = (v >> bits) & ((1 << (w - bits)) - 1);
        } while (v);
    }
    else {
        // the word unsigned: halved first, so the division is a signed one's
        if (v < 0) {
            q = ((v >> 1) & ~(1 << (w - 1))) / 5;
            r = v - q * 10;
            dig[nd] = '0' + r; ++nd;
            v = q;
        }
        do { dig[nd] = '0' + v % 10; ++nd; v = v / 10; } while (v);
    }
    if (prec == 0 && nd == 1 && dig[0] == '0') nd = 0;
    zeros = prec > nd ? prec - nd : 0;
    pre = 0;
    if (falt && conv == 'o' && !zeros && (!nd || dig[nd - 1] != '0')) zeros = 1;
    if (falt && (conv == 'x' || conv == 'X') && nd && !(nd == 1 && dig[0] == '0')) pre = 2;
    sign = 0;
    if (conv == 'd' || conv == 'i') sign = neg ? '-' : fplus ? '+' : fsp ? ' ' : 0;
    len = (sign ? 1 : 0) + pre + zeros + nd;
    if (prec >= 0) fz = 0;
    pad = width > len ? width - len : 0;
    if (!fm && !fz) pf_pad(pad, ' ');
    if (sign) pf_put(sign);
    if (pre) { pf_put('0'); pf_put(conv); }
    if (!fm && fz) pf_pad(pad, '0');
    pf_pad(zeros, '0');
    while (nd > 0) { --nd; pf_put(dig[nd]); }
    if (fm) pf_pad(pad, ' ');
}

static void pf_str(char *s, int n, int fm, int width) {
    int pad;
    pad = width > n ? width - n : 0;
    if (!fm) pf_pad(pad, ' ');
    while (n > 0) { pf_put(*s); ++s; --n; }
    if (fm) pf_pad(pad, ' ');
}

// the format's escape at P (past its \): the character put, where it goes on
static char *pf_fesc(char *p) {
    int c, v, n;
    c = *p;
    if (!c) { pf_put(C_BS); return p; }
    ++p;
    if (c >= '0' && c <= '7') {
        v = c - '0';
        n = 1;
        while (n < 3 && *p >= '0' && *p <= '7') { v = v * 8 + (*p - '0'); ++p; ++n; }
        pf_put(v & 255);
        return p;
    }
    if (c == 'n') c = C_NL;
    else if (c == 't') c = C_TAB;
    else if (c == 'r') c = 13;
    else if (c == 'a') c = 7;
    else if (c == 'b') c = 8;
    else if (c == 'f') c = 12;
    else if (c == 'v') c = 11;
    else if (c != C_BS) pf_put(C_BS);
    pf_put(c);
    return p;
}

static int bi_printf(char **argv, int argc) {
    char *f, *p, *a, *t;
    int k, used, fm, fplus, fsp, falt, fz, width, prec, conv, n, stop, i;
    k = 1;
    if (k < argc && !ustrcmp(argv[k], "--")) ++k;
    if (k >= argc) { ufprintf(STDERR, "printf: a format is wanted\n"); return 2; }
    f = argv[k];
    ++k;
    pf_n = 0; pf_err = 0; pf_stop = 0;
    while (!pf_stop) {
        used = 0;
        p = f;
        while (*p && !pf_stop) {
            if (*p == C_BS) { p = pf_fesc(p + 1); continue; }
            if (*p != '%') { pf_put(*p); ++p; continue; }
            ++p;
            if (*p == '%') { pf_put('%'); ++p; continue; }
            fm = 0; fplus = 0; fsp = 0; falt = 0; fz = 0;
            while (*p == '-' || *p == '+' || *p == ' ' || *p == '#' || *p == '0') {
                if (*p == '-') fm = 1; else if (*p == '+') fplus = 1; else if (*p == ' ') fsp = 1;
                else if (*p == '#') falt = 1; else fz = 1;
                ++p;
            }
            width = 0;
            if (*p == '*') { width = pf_num(k < argc ? argv[k] : 0); if (k < argc) { ++k; ++used; } ++p; if (width < 0) { fm = 1; width = -width; } }
            else while (*p >= '0' && *p <= '9') { width = width * 10 + (*p - '0'); ++p; }
            prec = 0 - 1;
            if (*p == '.') {
                ++p;
                prec = 0;
                if (*p == '*') { prec = pf_num(k < argc ? argv[k] : 0); if (k < argc) { ++k; ++used; } ++p; }
                else while (*p >= '0' && *p <= '9') { prec = prec * 10 + (*p - '0'); ++p; }
            }
            while (*p == 'l' || *p == 'h' || *p == 'j' || *p == 'z' || *p == 't' || *p == 'q' || *p == 'L') ++p;
            conv = *p;
            if (conv) ++p;
            a = k < argc ? argv[k] : 0;
            if (conv == 's' || conv == 'b' || conv == 'c' || conv == 'd' || conv == 'i' || conv == 'u' ||
                conv == 'o' || conv == 'x' || conv == 'X') { if (k < argc) { ++k; ++used; } }
            if (conv == 's') { if (!a) a = ""; n = ustrlen(a); if (prec >= 0 && prec < n) n = prec; pf_str(a, n, fm, width); }
            else if (conv == 'c') { if (!a) a = ""; pf_str(a, *a ? 1 : 0, fm, width); }
            else if (conv == 'b') {
                if (!a) a = "";
                if (!(t = (char *)ualloc(ustrlen(a) + 1))) { pf_err = 1; continue; }
                n = 0;
                stop = 0;
                echo_esc(a, t, &n, &stop);
                if (prec >= 0 && prec < n) n = prec;
                pf_str(t, n, fm, width);
                free(t);
                if (stop) pf_stop = 1;
            }
            else if (conv == 'd' || conv == 'i' || conv == 'u' || conv == 'o' || conv == 'x' || conv == 'X')
                pf_int(pf_num(a), conv, fm, fplus, fsp, falt, fz, width, prec);
            else if (conv == 'e' || conv == 'E' || conv == 'f' || conv == 'F' || conv == 'g' || conv == 'G' || conv == 'a' || conv == 'A') {
                ufprintf(STDERR, "printf: %%%c: no floats here\n", conv);
                if (k < argc) { ++k; ++used; }
                pf_err = 1;
            }
            else {
                ufprintf(STDERR, "printf: %%%c: no such conversion\n", conv ? conv : '?');
                pf_err = 1;
                pf_stop = 1;
            }
        }
        if (!used || k >= argc) break;
    }
    i = pf_n ? sh_write(STDOUT, pf_buf, pf_n) : 0;
    if (pf_cap > 4096) { free(pf_buf); pf_buf = 0; pf_cap = 0; }
    if (i != pf_n) return 1;
    return pf_err;
}

// ---- command, type, hash, alias ----

enum { AL_MAX = 128, HS_MAX = 64 };
static char *al_name[AL_MAX];
static char *al_val[AL_MAX];
static int al_busy[AL_MAX];   // being expanded now: not again in its own text
static int al_n;
static char *hs_name[HS_MAX];
static char *hs_path[HS_MAX];
static int hs_n;
static int bi_find(char *n);

static int al_find(char *n) {
    int i;
    i = 0;
    while (i < al_n) { if (!ustrcmp(al_name[i], n)) return i; ++i; }
    return 0 - 1;
}

static int sh_keyword(char *n) {
    return !ustrcmp(n, "if") || !ustrcmp(n, "then") || !ustrcmp(n, "else") || !ustrcmp(n, "elif") ||
           !ustrcmp(n, "fi") || !ustrcmp(n, "do") || !ustrcmp(n, "done") || !ustrcmp(n, "case") ||
           !ustrcmp(n, "esac") || !ustrcmp(n, "while") || !ustrcmp(n, "until") || !ustrcmp(n, "for") ||
           !ustrcmp(n, "in") || !ustrcmp(n, "{") || !ustrcmp(n, "}") || !ustrcmp(n, "!");
}

// the program NAME is along PATH (or itself, with a /), or 0
static char *sh_whichpath(char *name) {
    int st[4], i;
    i = 0;
    while (name[i] && name[i] != '/') ++i;
    if (name[i]) return (ustat(name, st) == 0 && st[0] == 2) ? name : 0;
    return sh_candidate(name, 0);
}

static void hs_clear() {
    while (hs_n > 0) { --hs_n; free(hs_name[hs_n]); free(hs_path[hs_n]); }
}

// command -v (V 0) and -V and type (V 1): what NAME is; 0, or 127 for nothing
static int sh_describe(char *n, int v) {
    char *p;
    int a;
    if ((a = al_find(n)) >= 0) {
        if (v) uprintf("%s is an alias for %s\n", n, al_val[a]);
        else { uprintf("alias %s=", n); sh_putq(al_val[a]); uputs("\n"); }
        return 0;
    }
    if (sh_keyword(n)) { if (v) uprintf("%s is a shell keyword\n", n); else uprintf("%s\n", n); return 0; }
    if (fn_find(n) >= 0) { if (v) uprintf("%s is a function\n", n); else uprintf("%s\n", n); return 0; }
    if (bi_find(n) >= 0 || !ustrcmp(n, "exec")) { if (v) uprintf("%s is a shell builtin\n", n); else uprintf("%s\n", n); return 0; }
    if ((p = sh_whichpath(n))) { if (v) uprintf("%s is %s\n", n, p); else uprintf("%s\n", p); return 0; }
    if (v) ufprintf(STDERR, "%s: not found\n", n);
    return 127;
}

// command [-p] -v|-V NAME...; running a command is sh_simple2's (it skips
// the functions)
static int bi_command(char **argv, int argc) {
    int k, v, st, r;
    k = 1;
    v = 0 - 1;
    while (k < argc && argv[k][0] == '-' && argv[k][1]) {
        if (!ustrcmp(argv[k], "-v")) v = 0;
        else if (!ustrcmp(argv[k], "-V")) v = 1;
        else if (ustrcmp(argv[k], "-p")) { ufprintf(STDERR, "command: %s: no such option\n", argv[k]); return 2; }
        ++k;
    }
    if (v < 0) return 0;
    st = 0;
    while (k < argc) { if ((r = sh_describe(argv[k], v))) st = r; ++k; }
    return st;
}

static int bi_type(char **argv, int argc) {
    int k, st, r;
    st = 0;
    k = 1;
    while (k < argc) { if ((r = sh_describe(argv[k], 1))) st = r; ++k; }
    return st;
}

// hash [-r] [NAME...]: the programs NAMEs are, looked up and remembered;
// hash alone lists them. (The shell looks along PATH each time anyway;
// this answers what scripts ask of it.)
static int bi_hash(char **argv, int argc) {
    char *p;
    int k, st, i;
    if (argc == 1) { i = 0; while (i < hs_n) { uprintf("%s\n", hs_path[i]); ++i; } return 0; }
    st = 0;
    k = 1;
    while (k < argc) {
        if (!ustrcmp(argv[k], "-r")) hs_clear();
        else if (!(p = sh_whichpath(argv[k]))) { ufprintf(STDERR, "hash: %s: not found\n", argv[k]); st = 1; }
        else {
            i = 0;
            while (i < hs_n && ustrcmp(hs_name[i], argv[k])) ++i;
            if (i == hs_n && hs_n < HS_MAX) {
                hs_name[hs_n] = sh_dup(argv[k], ustrlen(argv[k]));
                hs_path[hs_n] = sh_dup(p, ustrlen(p));
                if (hs_name[hs_n] && hs_path[hs_n]) ++hs_n;
            }
        }
        ++k;
    }
    return st;
}

// alias [NAME[=VALUE]...]: a command word NAME becomes VALUE when it is run
// (sh_simple2); alias alone lists them as NAME='VALUE'
static int bi_alias(char **argv, int argc) {
    int k, i, n, st;
    char *v;
    if (argc == 1) {
        i = 0;
        while (i < al_n) { uprintf("%s=", al_name[i]); sh_putq(al_val[i]); uputs("\n"); ++i; }
        return 0;
    }
    st = 0;
    k = 1;
    while (k < argc) {
        n = 0;
        while (argv[k][n] && argv[k][n] != '=') ++n;
        if (!argv[k][n]) {
            if ((i = al_find(argv[k])) >= 0) { uprintf("%s=", al_name[i]); sh_putq(al_val[i]); uputs("\n"); }
            else { ufprintf(STDERR, "alias: %s: not found\n", argv[k]); st = 1; }
        }
        else if (n) {
            argv[k][n] = 0;
            i = al_find(argv[k]);
            v = sh_dup(argv[k] + n + 1, ustrlen(argv[k] + n + 1));
            if (i >= 0) { free(al_val[i]); al_val[i] = v; }
            else if (al_n < AL_MAX && v) { al_name[al_n] = sh_dup(argv[k], n); al_val[al_n] = v; al_busy[al_n] = 0; ++al_n; }
            else { ufprintf(STDERR, "alias: more than %d\n", AL_MAX); st = 1; }
            argv[k][n] = '=';
        }
        ++k;
    }
    return st;
}

static int bi_unalias(char **argv, int argc) {
    int k, i, st;
    st = 0;
    k = 1;
    while (k < argc) {
        if (!ustrcmp(argv[k], "-a")) { while (al_n > 0) { --al_n; free(al_name[al_n]); free(al_val[al_n]); } }
        else if ((i = al_find(argv[k])) < 0) { ufprintf(STDERR, "unalias: %s: not found\n", argv[k]); st = 1; }
        else {
            free(al_name[i]); free(al_val[i]);
            while (i + 1 < al_n) { al_name[i] = al_name[i + 1]; al_val[i] = al_val[i + 1]; al_busy[i] = al_busy[i + 1]; ++i; }
            --al_n;
        }
        ++k;
    }
    return st;
}

// ---- getopts ----
//
// getopts OPTSTRING NAME [ARG...], POSIX's: the next option of ARG... (or
// $1...) into NAME, its argument into OPTARG, OPTIND the next word's
// number. A cluster (-ab) is gone through a letter at a time; go_pos is
// where in the word, kept while OPTIND is what getopts last left it (a
// script that sets OPTIND=1, or a function's local OPTIND, starts again).
// An unknown option or a missing argument: NAME '?', and a message, or
// with OPTSTRING's leading ':' no message, OPTARG the letter, and ':' for
// the missing argument. At the end, NAME '?' and status 1.
static int go_pos, go_last;

static void v_unset_name(char *n) {
    int i;
    if ((i = v_find(n, ustrlen(n))) >= 0) v_unset(i);
}

// the end of the options: NAME '?', OPTIND past them
static int go_done(char *name, int ind) {
    v_unset_name("OPTARG");
    go_pos = 1;
    go_last = ind;
    sh_setvar("OPTIND", 6, sh_num(ind));
    sh_setvar(name, ustrlen(name), "?");
    return 1;
}

static int bi_getopts(char **argv, int argc) {
    char **av;
    char *os, *name, *a, *o, *ov;
    char one[2];
    int nav, ind, c, silent, quiet;
    if (argc < 3) { ufprintf(STDERR, "getopts: OPTSTRING NAME [ARG...]\n"); return 2; }
    os = argv[1];
    name = argv[2];
    if (argc > 3) { av = argv + 3; nav = argc - 3; } else { av = sh_pos; nav = sh_npos; }
    silent = os[0] == ':';
    if (silent) ++os;
    // OPTERR=0: no message of its own, though the answers are as without it (POSIX)
    quiet = (ov = v_get("OPTERR", 6)) && ov[0] == '0' && !ov[1];
    ov = v_get("OPTIND", 6);
    ind = ov ? sh_atoi(ov) : 1;
    if (ind < 1) ind = 1;
    if (ind != go_last || go_pos < 1) go_pos = 1;
    one[1] = 0;
    if (ind > nav) return go_done(name, ind);
    a = av[ind - 1];
    if (go_pos == 1) {
        if (a[0] != '-' || !a[1]) return go_done(name, ind);
        if (a[1] == '-' && !a[2]) return go_done(name, ind + 1);
    }
    c = a[go_pos];
    ++go_pos;
    one[0] = c;
    o = os;
    while (*o && (*o != c || c == ':')) ++o;
    if (!*o) {
        if (silent) sh_setvar("OPTARG", 6, one);
        else { if (!quiet) ufprintf(STDERR, "Illegal option -%c\n", c); v_unset_name("OPTARG"); }
        sh_setvar(name, ustrlen(name), "?");
    }
    else if (o[1] == ':') {
        if (a[go_pos]) { sh_setvar("OPTARG", 6, a + go_pos); ++ind; go_pos = 1; }
        else if (ind < nav) { sh_setvar("OPTARG", 6, av[ind]); ind = ind + 2; go_pos = 1; }
        else {
            if (silent) { sh_setvar("OPTARG", 6, one); sh_setvar(name, ustrlen(name), ":"); }
            else { if (!quiet) ufprintf(STDERR, "No arg for -%c option\n", c); v_unset_name("OPTARG"); sh_setvar(name, ustrlen(name), "?"); }
            ++ind;
            go_pos = 1;
            go_last = ind;
            sh_setvar("OPTIND", 6, sh_num(ind));
            return 0;
        }
        sh_setvar(name, ustrlen(name), one);
    }
    else { v_unset_name("OPTARG"); sh_setvar(name, ustrlen(name), one); }
    if (go_pos > 1 && !a[go_pos]) { ++ind; go_pos = 1; }
    go_last = ind;
    sh_setvar("OPTIND", 6, sh_num(ind));
    return 0;
}

// ---- readonly ----

static int bi_readonly(char **argv, int argc) {
    int k, n, i, st;
    char *s;
    if (argc == 1 || (argc == 2 && !ustrcmp(argv[1], "-p"))) {
        i = 0;
        while (i < nvars) {
            if (sh_vfl[i] & V_RO) {
                s = sh_vars[i];
                n = 0;
                while (s[n] != '=') ++n;
                s[n] = 0;
                uprintf("readonly %s=", s);
                s[n] = '=';
                sh_putq(s + n + 1);
                uputs("\n");
            }
            ++i;
        }
        return 0;
    }
    st = 0;
    k = 1;
    if (!ustrcmp(argv[k], "-p") || !ustrcmp(argv[k], "--")) ++k;
    while (k < argc) {
        n = sh_assign(argv[k]);
        if (!n && !sh_isname(argv[k])) { ufprintf(STDERR, "readonly: %s: not a name\n", argv[k]); st = 1; ++k; continue; }
        if (!n) n = ustrlen(argv[k]);
        if (argv[k][n] == '=') { if (sh_setvar(argv[k], n, argv[k] + n + 1)) { st = 1; ++k; continue; } }
        else if (v_find(argv[k], n) < 0) sh_setvar(argv[k], n, "");
        if ((i = v_find(argv[k], n)) >= 0) v_flags(i, sh_vfl[i] | V_RO);
        ++k;
    }
    return st;
}

// ---- ulimit, times ----
//
// ulimit [-HSacdfnstv] [N]: C4IX's limits as there are any -- 64 open
// descriptors a task -- and unlimited for the rest. Setting one is taken
// and does nothing (no limit is enforced that a shell could lower), so
// `ulimit -c 0` in a script goes by.
static int bi_ulimit(char **argv, int argc) {
    int k, c, all;
    char *a;
    c = 'f';
    all = 0;
    k = 1;
    while (k < argc && argv[k][0] == '-' && argv[k][1]) {
        a = argv[k] + 1;
        while (*a) {
            if (*a == 'a') all = 1;
            else if (*a != 'H' && *a != 'S') {
                if (!x_in("cdfnstvlmu", *a)) { ufprintf(STDERR, "ulimit: -%c: no such limit\n", *a); return 2; }
                c = *a;
            }
            ++a;
        }
        ++k;
    }
    if (k < argc) return 0;
    if (all) {
        uprintf("core file size (blocks)  (-c) unlimited\n");
        uprintf("data seg size (kb)       (-d) unlimited\n");
        uprintf("file size (blocks)       (-f) unlimited\n");
        uprintf("open files               (-n) 64\n");
        uprintf("stack size (kb)          (-s) unlimited\n");
        uprintf("cpu time (seconds)       (-t) unlimited\n");
        uprintf("virtual memory (kb)      (-v) unlimited\n");
        return 0;
    }
    if (c == 'n') uprintf("64\n"); else uprintf("unlimited\n");
    return 0;
}

// times: the shell's own processor time, user and system, from the
// kernel's accounting (cpustat.h); the children's line is what of its
// children is still running, the kernel keeping no total for those gone
static void tm_put(int ms) {
    int m;
    m = ms / 60000;
    ms = ms - m * 60000;
    uprintf("%dm%d.%c%c%cs", m, ms / 1000, '0' + (ms / 100) % 10, '0' + (ms / 10) % 10, '0' + ms % 10);
}

static int bi_times() {
    struct cpustat h;
    struct cpustat_task *r;
    int n, i, me, us, ks, uc, kc, cpms;
    if (!(r = (struct cpustat_task *)ualloc(CPU_MAXT * sizeof(struct cpustat_task)))) return 1;
    n = ucpustat((int *)&h, (int *)r, CPU_MAXT);
    me = getpid();
    us = 0; ks = 0; uc = 0; kc = 0;
    cpms = h.cpms > 0 ? h.cpms : 20000;
    i = 0;
    while (i < n) {
        if (r[i].id == me) { us = r[i].user / cpms; ks = r[i].kernel / cpms; }
        else if (r[i].parent == me) { uc = uc + r[i].user / cpms; kc = kc + r[i].kernel / cpms; }
        ++i;
    }
    free(r);
    tm_put(us); uputs(" "); tm_put(ks); uputs("\n");
    tm_put(uc); uputs(" "); tm_put(kc); uputs("\n");
    return 0;
}

// umask -S, and a symbolic MODE (u=rwx,g=rx,o=): what bi_umask passes on
static int um_sym(char *s, int m) {
    int who, op, bits, c;
    // m is the umask: the permissions are its complement
    m = 511 & ~m;
    while (*s) {
        who = 0;
        while (*s == 'u' || *s == 'g' || *s == 'o' || *s == 'a') {
            if (*s == 'u') who = who | 448; else if (*s == 'g') who = who | 56; else if (*s == 'o') who = who | 7; else who = 511;
            ++s;
        }
        if (!who) who = 511;
        if (*s != '=' && *s != '+' && *s != '-') return 0 - 1;
        op = *s;
        ++s;
        bits = 0;
        while ((c = *s) == 'r' || c == 'w' || c == 'x') { bits = bits | (c == 'r' ? 292 : c == 'w' ? 146 : 73); ++s; }
        bits = bits & who;
        if (op == '=') m = (m & ~who) | bits;
        else if (op == '+') m = m | bits;
        else m = m & ~bits;
        if (*s == ',') ++s; else if (*s) return 0 - 1;
    }
    return 511 & ~m;
}

static void um_show(int m) {
    int p, i, w;
    char b[24];
    p = 511 & ~m;
    i = 0;
    w = 0;
    while (w < 3) {
        b[i] = w == 0 ? 'u' : w == 1 ? 'g' : 'o'; ++i;
        b[i] = '='; ++i;
        if (p & (256 >> (3 * w))) { b[i] = 'r'; ++i; }
        if (p & (128 >> (3 * w))) { b[i] = 'w'; ++i; }
        if (p & (64 >> (3 * w))) { b[i] = 'x'; ++i; }
        if (w < 2) { b[i] = ','; ++i; }
        ++w;
    }
    b[i] = C_NL; ++i;
    write(STDOUT, b, i);
}

// the builtin NAME is, or -1
enum { B_COLON = 1, B_TRUE, B_FALSE, B_ECHO, B_TEST, B_EXIT, B_JOBS, B_WAIT, B_KILL, B_HELP,
       B_CD, B_PWD, B_RM, B_MV, B_BREAK, B_CONT, B_RETURN, B_SHIFT, B_SET, B_UNSET, B_EXPORT,
       B_READ, B_LOCAL, B_DOT, B_EVAL, B_UMASK, B_TRAP, B_PRINTF, B_COMMAND, B_TYPE, B_HASH,
       B_ALIAS, B_UNALIAS, B_GETOPTS, B_READONLY, B_ULIMIT, B_TIMES };
static int bi_find(char *n) {
    if (!ustrcmp(n, ":")) return B_COLON;
    if (!ustrcmp(n, "true")) return B_TRUE;
    if (!ustrcmp(n, "false")) return B_FALSE;
    if (!ustrcmp(n, "echo")) return B_ECHO;
    if (!ustrcmp(n, "test") || !ustrcmp(n, "[")) return B_TEST;
    if (!ustrcmp(n, "exit")) return B_EXIT;
    if (!ustrcmp(n, "jobs")) return B_JOBS;
    if (!ustrcmp(n, "wait")) return B_WAIT;
    if (!ustrcmp(n, "kill")) return B_KILL;
    if (!ustrcmp(n, "help")) return B_HELP;
    if (!ustrcmp(n, "cd")) return B_CD;
    if (!ustrcmp(n, "pwd")) return B_PWD;
    if (!ustrcmp(n, "rm")) return B_RM;
    if (!ustrcmp(n, "mv")) return B_MV;
    if (!ustrcmp(n, "break")) return B_BREAK;
    if (!ustrcmp(n, "continue")) return B_CONT;
    if (!ustrcmp(n, "return")) return B_RETURN;
    if (!ustrcmp(n, "shift")) return B_SHIFT;
    if (!ustrcmp(n, "set")) return B_SET;
    if (!ustrcmp(n, "unset")) return B_UNSET;
    if (!ustrcmp(n, "export")) return B_EXPORT;
    if (!ustrcmp(n, "read")) return B_READ;
    if (!ustrcmp(n, "local")) return B_LOCAL;
    if (!ustrcmp(n, ".") || !ustrcmp(n, "source")) return B_DOT;
    if (!ustrcmp(n, "eval")) return B_EVAL;
    if (!ustrcmp(n, "umask")) return B_UMASK;
    if (!ustrcmp(n, "trap")) return B_TRAP;
    if (!ustrcmp(n, "printf")) return B_PRINTF;
    if (!ustrcmp(n, "command")) return B_COMMAND;
    if (!ustrcmp(n, "type")) return B_TYPE;
    if (!ustrcmp(n, "hash")) return B_HASH;
    if (!ustrcmp(n, "alias")) return B_ALIAS;
    if (!ustrcmp(n, "unalias")) return B_UNALIAS;
    if (!ustrcmp(n, "getopts")) return B_GETOPTS;
    if (!ustrcmp(n, "readonly")) return B_READONLY;
    if (!ustrcmp(n, "ulimit")) return B_ULIMIT;
    if (!ustrcmp(n, "times")) return B_TIMES;
    return 0 - 1;
}

static int bi_run(int b, char **argv, int argc) {
    char cwd[PATHW];
    int n, k, j;
    if (b == B_COLON || b == B_TRUE) return 0;
    if (b == B_FALSE) return 1;
    if (b == B_ECHO) return bi_echo(argv, argc);
    if (b == B_TEST) return bi_test(argv, argc);
    if (b == B_EXIT) {
        sh_exiting = 1;
        sh_status = (argc > 1 ? sh_atoi(argv[1]) : tr_running ? tr_st : sh_last) & 255;
        return sh_status;
    }
    if (b == B_JOBS) { sh_jobs(); return 0; }
    // "wait PID" waits for any task, not only this shell's jobs: the
    // root archive unpacks in the background at boot, and vfsload
    // names its task so a script can wait for the files.
    if (b == B_WAIT) {
        if (argc > 1) {
            n = 0;
            k = 1;
            while (k < argc) {
                if (argv[k][0] == '%') {
                    j = sh_atoi(argv[k] + 1);
                    n = (j >= 1 && j <= njobs) ? sh_waitone(job_pid[j - 1]) : 127;
                }
                else n = sh_waitone(sh_atoi(argv[k]));
                ++k;
            }
            return n;
        }
        sh_waitall();
        return 0;
    }
    if (b == B_KILL) return sh_kill(argv, argc);
    if (b == B_HELP) return bi_help();
    if (b == B_CD) return bi_cd(argv, argc);
    // the syscalls Files and the IDE use, for the console too
    if (b == B_RM) return sh_rm(argv, argc);
    if (b == B_MV) return sh_mv(argv, argc);
    if (b == B_PWD) {
        if (ugetcwd(cwd, PATHW) > 0) { uprintf("%s\n", cwd); return 0; }
        ufprintf(STDERR, "pwd: failed\n");
        return 1;
    }
    if (b == B_BREAK || b == B_CONT) {
        n = argc > 1 ? sh_atoi(argv[1]) : 1;
        if (n < 1) { ufprintf(STDERR, "%s: %s: a count of 1 or more\n", argv[0], argv[1]); return 1; }
        if (!loopdepth && sh_sub) { sh_exiting = 1; sh_status = 0; return 0; }
        if (n > loopdepth) n = loopdepth;
        if (b == B_BREAK) fl_brk = n; else fl_cont = n;
        return 0;
    }
    if (b == B_RETURN) {
        if (!fn_depth && !dot_depth) { ufprintf(STDERR, "return: not in a function\n"); return 1; }
        fl_ret = 1;
        return argc > 1 ? sh_atoi(argv[1]) : sh_last;
    }
    if (b == B_SHIFT) return bi_shift(argv, argc);
    if (b == B_SET) return bi_set(argv, argc);
    if (b == B_UNSET) return bi_unset(argv, argc);
    if (b == B_EXPORT) return bi_export(argv, argc);
    if (b == B_READ) return bi_read(argv, argc);
    if (b == B_LOCAL) return bi_local(argv, argc);
    if (b == B_DOT) return bi_dot(argv, argc);
    if (b == B_UMASK) return bi_umask(argv, argc);
    if (b == B_TRAP) return bi_trap(argv, argc);
    if (b == B_PRINTF) return bi_printf(argv, argc);
    if (b == B_COMMAND) return bi_command(argv, argc);
    if (b == B_TYPE) return bi_type(argv, argc);
    if (b == B_HASH) return bi_hash(argv, argc);
    if (b == B_ALIAS) return bi_alias(argv, argc);
    if (b == B_UNALIAS) return bi_unalias(argv, argc);
    if (b == B_GETOPTS) return bi_getopts(argv, argc);
    if (b == B_READONLY) return bi_readonly(argv, argc);
    if (b == B_ULIMIT) return bi_ulimit(argv, argc);
    if (b == B_TIMES) return bi_times();
    return bi_eval(argv, argc);
}

// ---- the parser ----
//
// Each p_ function takes the construct at tp and leaves tp past it. EX:
// run it, or only walk it (to check it, to find its end, to skip what a
// false condition or a break passes over).
static int perr;           // a syntax error
static int pinc;           // ... at the text's end: more text may make it whole
static int perr_at;        // the token it was at
static char *p_want;       // what was wanted there, if one thing
static int p_any;          // p_list found a command
static int cond_depth;     // in an if's or while's condition, or after ! (set -e lets them fail)
static int p_neg;          // the pipeline just run had a !

static int t_op(int i, int op) { return i < tn && tk_t[i] == TK_OP && tk_v[i] == op; }
static int t_word(int i) { return i < tn && tk_t[i] == TK_WORD; }
static int t_kw(int i, char *k) { return t_word(i) && !ustrcmp(tk_w[i], k); }
static int t_redir(int i) {
    if (i >= tn) return 0;
    if (tk_t[i] == TK_IONUM) return 1;
    return tk_t[i] == TK_OP && tk_v[i] >= OP_LESS && tk_v[i] <= OP_CLOBBER;
}

static void p_fail() {
    if (perr) return;
    perr = 1;
    pinc = tp >= tn;
    perr_at = tp;
}

static void p_nl() {
    while (t_op(tp, OP_NL)) ++tp;
}

static int p_kw(char *k) {
    if (t_kw(tp, k)) { ++tp; return 1; }
    if (!perr) p_want = k;
    p_fail();
    return 0;
}

static void p_need() {
    if (!p_any) p_fail();
}

static char *op_name(int op) {
    if (op == OP_NL) return "newline";
    if (op == OP_SEMI) return ";";
    if (op == OP_AMP) return "&";
    if (op == OP_PIPE) return "|";
    if (op == OP_AND) return "&&";
    if (op == OP_OR) return "||";
    if (op == OP_DSEMI) return ";;";
    if (op == OP_LESS) return "<";
    if (op == OP_GREAT) return ">";
    if (op == OP_DLESS) return "<<";
    if (op == OP_DLESSDASH) return "<<-";
    if (op == OP_TLESS) return "<<<";
    if (op == OP_DGREAT) return ">>";
    if (op == OP_LESSAND) return "<&";
    if (op == OP_GREATAND) return ">&";
    if (op == OP_LESSGREAT) return "<>";
    if (op == OP_CLOBBER) return ">|";
    if (op == OP_LP) return "(";
    return ")";
}

// a syntax error, as ash says it: unexpected "X", or the end of the text
// (with what was wanted there, if one thing)
static void p_report(char *what) {
    char *t;
    int o;
    sh_synerr = 1;
    o = cur_o;
    if (!pinc && perr_at < tn) cur_o = tk_o[perr_at];
    if (pinc) cur_o = ulen > 0 ? ulen - 1 : 0;
    sh_ep();
    cur_o = o;
    if (pinc) {
        if (p_want) ufprintf(STDERR, "syntax error: unexpected end of file (expecting \"%s\")\n", p_want);
        else ufprintf(STDERR, "syntax error: unexpected end of file\n");
        return;
    }
    if (tk_t[perr_at] == TK_OP) t = op_name(tk_v[perr_at]);
    else t = tk_w[perr_at];
    if (tk_t[perr_at] == TK_OP && tk_v[perr_at] == OP_NL) ufprintf(STDERR, "syntax error: unexpected newline\n");
    else if (p_want) ufprintf(STDERR, "syntax error: unexpected \"%s\" (expecting \"%s\")\n", t, p_want);
    else ufprintf(STDERR, "syntax error: unexpected \"%s\"\n", t);
}

// a list ends here: the text's end, ), ;; or then else elif fi do done esac }
static int p_listend() {
    char *w;
    if (tp >= tn) return 1;
    if (tk_t[tp] == TK_OP) return tk_v[tp] == OP_RP || tk_v[tp] == OP_DSEMI;
    if (tk_t[tp] != TK_WORD) return 0;
    w = tk_w[tp];
    return !ustrcmp(w, "then") || !ustrcmp(w, "else") || !ustrcmp(w, "elif") || !ustrcmp(w, "fi") ||
           !ustrcmp(w, "do") || !ustrcmp(w, "done") || !ustrcmp(w, "esac") || !ustrcmp(w, "}");
}

static int p_compound_start(int i) {
    if (t_op(i, OP_LP)) return 1;
    return t_kw(i, "if") || t_kw(i, "while") || t_kw(i, "until") || t_kw(i, "for") || t_kw(i, "case") || t_kw(i, "{");
}

// one redirection: [N] OP WORD
static void p_redir1() {
    if (tk_t[tp] == TK_IONUM) ++tp;
    if (!t_redir(tp) || tk_t[tp] != TK_OP) { p_fail(); return; }
    ++tp;
    if (!t_word(tp)) { p_fail(); return; }
    ++tp;
}

static void p_redirs() {
    while (t_redir(tp) && !perr) p_redir1();
}

// ---- running a pipeline ----
//
// Each stage gets its input from the stage before (a pipe, or the file an
// in-shell stage wrote) and its output to the next. A program is spawned
// and not waited for until the last has started; what runs in the shell
// runs there and then, its output into a file when a stage follows it --
// a pipe would fill with nothing yet reading it.
static int *pl_stk;   // where each stage of the pipelines being run starts
static int pl_top;
static int pl_stage;       // the command about to run is a stage: 1 one with a stage after it, 2 the last
static int pl_bg;          // ... of a pipeline run in the background (&)
static int pl_temp;        // an in-shell stage wrote its output into pl_tmpnm
static char pl_tmpnm[PATHW];
static int pl_spawned;     // the program a stage started, -1 none
static int *pid_stk;
static int *pid_stg;    // ... the stage of its pipeline each is (set -o pipefail)
static int pid_top;
static int pl_k;                  // the stage being started

// A stage that is shell code (a builtin, a function, a compound command)
// with a stage after it runs in a child of its own where C4IX has fork (its
// MMU): it runs at the same time as the stages after it, on a live pipe,
// and what it changes is its own, as a forked subshell's (plan-shell M3).
// Where there is no fork (no MMU: c4m, c4pc-host without --mmu, ?mmu=0)
// it runs here as before, its output into a file the next stage reads.
// pl_child's answer: 0 run it here (the child, or with no fork), 2 the
// child runs it (the parent goes on), -1 it could not be started.
static int pl_level;       // sh_pipeline's nesting
static int *pl_snap;       // with no fork: the shell as it was before the stage that runs in it
static int pl_rd;          // the read end of the pipe the stage writes into, -1 none: the child closes
                           // it, or it would be a reader of its own output and never told EPIPE
static int pl_kid;         // in a stage's child: the level it was made at
static int sh_nofork;      // fork answered ENOSYS: there is no MMU
enum { E_NOSYS = 38 };

static int pl_totemp();

// the child of a stage or a background list ends, with ST
static void sh_kidexit(int st) {
    if (sh_exiting) st = sh_status;
    tmp_reap();
    uexit(st & 255);
}

static int pl_child() {
    int pid;
    if (!sh_nofork) {
        pid = ufork();
        if (pid == 0) { pl_kid = pl_level; njobs = 0; if (pl_rd >= 0) uclose(pl_rd); return 0; }
        if (pid > 0) {
            if (pid_top < STAGE_MAX) { pid_stk[pid_top] = pid; pid_stg[pid_top] = pl_k; ++pid_top; }
            pl_spawned = pid;
            return 2;
        }
        if (pid == 0 - E_NOSYS) sh_nofork = 1;
    }
    // here, then: what it changes put back after, as a subshell's
    if (pl_totemp()) return 0 - 1;
    pl_snap = sv_snapshot();
    return 0;
}

// what a builtin writes to stdout: in a stage's child, a write that fails
// (the reader has gone: C4IX's SIGPIPE ends nobody) ends the child, as
// SIGPIPE would (141), so `f | head -1` ends however long f would go on
static int sh_write(int fd, char *b, int n) {
    int r;
    r = write(fd, b, n);
    if (r < 0 && pl_kid && fd == STDOUT) { tmp_reap(); uexit(141); }
    return r;
}

// an in-shell stage with a stage after it: its output into a file
static int pl_totemp() {
    int fd;
    sh_tmpname(pl_tmpnm);
    if ((fd = uopen(pl_tmpnm, O_WR + O_CREATE + O_TRUNCATE)) < 0) { ufprintf(STDERR, "sh: cannot create %s\n", pl_tmpnm); return 1; }
    udup2(fd, 1);
    uclose(fd);
    pl_temp = 1;
    tmp_add(pl_tmpnm);
    return 0;
}

static int sh_pipeline2(int first, int n, int bg);
static int sh_pipeline(int first, int n, int bg) {
    int st;
    if (n == 1 && !bg) { tp = pl_stk[first]; return p_command(1); }
    ++pl_level;
    st = sh_pipeline2(first, n, bg);
    --pl_level;
    return st;
}

static int sh_pipeline2(int first, int n, int bg) {
    char otmpnm[PATHW];
    int *osnap;
    int k, st, prev, last, s0, s1, pbase, lastpid, moved, r, otemp, ospawned, pf, pfk, ok, ord, oexit;
    int p[2], q[2];
    // a stage of a pipeline this one is inside (a function's, ...) reads these after
    otemp = pl_temp;
    ospawned = pl_spawned;
    ustrcpy(otmpnm, pl_tmpnm);
    pbase = pid_top;
    prev = 0 - 1;
    st = 0;
    lastpid = 0 - 1;
    // set -o pipefail: the status of the last stage that failed
    pf = 0;
    pfk = 0 - 1;
    ok = pl_k;
    k = 0;
    while (k < n) {
        last = k == n - 1;
        s0 = sh_savefd(0);
        s1 = sh_savefd(1);
        moved = 0;
        if (prev >= 0) { udup2(prev, 0); uclose(prev); prev = 0 - 1; moved = 1; }
        // A background job does not read this shell's input, as POSIX's
        // shell has it (an asynchronous list's is /dev/null): that is the
        // shell's, and its foreground jobs'. Its input is a pipe with no
        // writer, at its end at once. In the desktop's Terminal that is
        // also what tells a program wanting a canvas that the Terminal's
        // is not its own (window.c, win_open).
        else if (bg && upipe(q) == 0) { uclose(q[1]); udup2(q[0], 0); uclose(q[0]); moved = 1; }
        fd0_moved = fd0_moved + moved;
        p[0] = 0 - 1;
        if (!last) {
            if (upipe(p) < 0) { ufprintf(STDERR, "sh: pipe failed\n"); sh_restorefd(s0, 0); sh_restorefd(s1, 1); fd0_moved = fd0_moved - moved; st = 1; break; }
            ucloexec(p[0], 1);
            udup2(p[1], 1);
            uclose(p[1]);
        }
        pl_stage = last ? 2 : 1;
        pl_bg = bg;
        pl_temp = 0;
        pl_spawned = 0 - 1;
        tp = pl_stk[first + k];
        pl_k = k;
        osnap = pl_snap;
        pl_snap = 0;
        ord = pl_rd;
        pl_rd = p[0];
        oexit = sh_exiting;
        st = p_command(1);
        if (last && sh_exiting && !oexit) { st = sh_status; sh_exiting = 0; }
        pl_rd = ord;
        // the stage's own child: its command has run
        if (pl_kid && pl_kid == pl_level) sh_kidexit(st);
        if (pl_snap) { if (sh_exiting) st = sh_status; sv_restore(pl_snap); }
        pl_snap = osnap;
        if (pl_spawned < 0 && st) { pf = st; pfk = k; }
        pl_stage = 0;
        pl_bg = 0;
        sh_restorefd(s0, 0);
        sh_restorefd(s1, 1);
        fd0_moved = fd0_moved - moved;
        if (!last) {
            if (pl_temp) {
                uclose(p[0]);
                if ((prev = uopen(pl_tmpnm, O_RD)) >= 0) ucloexec(prev, 1);
            }
            else prev = p[0];
        }
        else lastpid = pl_spawned;
        ++k;
    }
    if (prev >= 0) uclose(prev);
    pl_temp = otemp;
    pl_spawned = ospawned;
    ustrcpy(pl_tmpnm, otmpnm);
    pl_k = ok;
    if (bg) { pid_top = pbase; return 0; }
    // the stages, all started: wait for each; the last one's status is the pipeline's
    k = pbase;
    while (k < pid_top) {
        r = sh_waitpid(pid_stk[k]);
        if (pid_stk[k] == lastpid) st = r;
        if (r && pid_stg[k] > pfk) { pf = r; pfk = pid_stg[k]; }
        ++k;
    }
    pid_top = pbase;
    if (opt_pf) st = pf;
    if (ntmp) tmp_reap();
    return st;
}

// ---- running a simple command ----

// set -x: the command on stderr, after $PS4 ("+ " when unset)
// W as set -x shows it: as it is, or quoted ('...', a ' as '"'"') where
// it has a blank, a quote or another character the shell would take
static void tr_word(char *w) {
    char *p;
    int plain;
    plain = *w != 0;
    p = w;
    while (*p) {
        if (!sh_namechar(*p, 0) && !x_in("/.,:-+=_%@^", *p)) plain = 0;
        ++p;
    }
    // NAME=V as a word (not an assignment): quoted whole, as ash
    p = w;
    while (*p && *p != '=') ++p;
    if (*p == '=' && sh_assign(w)) plain = 0;
    if (plain) { ufprintf(STDERR, "%s", w); return; }
    ufprintf(STDERR, "'");
    while (*w) {
        if (*w == C_SQ) ufprintf(STDERR, "'\"'\"'"); else write(STDERR, w, 1);
        ++w;
    }
    ufprintf(STDERR, "'");
}

static void sh_trace(char **argv, int n) {
    char *p4;
    int i;
    p4 = v_get("PS4", 3);
    ufprintf(STDERR, "%s", p4 ? p4 : "+ ");
    i = 0;
    while (i < n) { if (i) ufprintf(STDERR, " "); tr_word(argv[i]); ++i; }
    ufprintf(STDERR, "\n");
}

// the NAME=VALUE words before the command's name, among tokens S to E,
// set: for a while (TEMP, sv_push) or for good. 0, or 1.
static int sh_assigns(int s, int e, int temp) {
    char *one[2];
    int i, n;
    i = s;
    while (i < e) {
        if (tk_t[i] != TK_WORD) { i = i + (tk_t[i] == TK_IONUM ? 3 : 2); continue; }
        if (!(n = sh_assign(tk_w[i]))) break;
        if (sh_expand(tk_w[i] + n + 1, one, 0, 1, XF_ONE | XF_TILDE | XF_ASG) < 0) return 1;
        if (temp && sv_push(tk_w[i], n)) return 1;
        if (opt_x && !temp) {
            tk_w[i][n] = 0;
            ufprintf(STDERR, "%s%s=", v_get("PS4", 3) ? v_get("PS4", 3) : "+ ", tk_w[i]);
            tk_w[i][n] = '=';
            if (*one[0]) tr_word(one[0]); else ufprintf(STDERR, "''");
            ufprintf(STDERR, "\n");
        }
        if (sh_setvar(tk_w[i], n, one[0])) return 1;
        ++i;
    }
    return 0;
}

// function I called with ARGV's N: $1 ... are its arguments meanwhile
static int fn_call(int i, char **argv, int n) {
    char **opos, **oblk;
    char *t;
    int onpos, st, svm, ofb;
    if (fn_depth >= FN_DEEP || sh_stack_full()) {
        ufprintf(STDERR, "sh: %s: functions called %d deep, more than the shell's stack holds\n", argv[0], fn_depth);
        return 2;
    }
    if (!(t = sh_dup(fn_text[i], ustrlen(fn_text[i])))) { ufprintf(STDERR, "sh: out of memory\n"); return 1; }
    opos = sh_pos; onpos = sh_npos; oblk = pos_blk;
    pos_blk = 0;
    if (pos_set(argv + 1, n - 1)) { pos_blk = oblk; free(t); return 1; }
    ++fn_depth;
    svm = sv_top;
    ofb = fn_svbase;
    fn_svbase = sv_top;
    u_nextline = fn_line[i];
    st = sh_unit(t, ustrlen(t), U_CMD, 1);
    fl_ret = 0;
    fn_svbase = ofb;
    sv_pop(svm);
    --fn_depth;
    if (pos_blk) free(pos_blk);
    sh_pos = opos; sh_npos = onpos; pos_blk = oblk;
    free(t);
    return st;
}

// a program: started, and waited for unless it is a pipeline's stage or in the background
// A file that is there and may be run, that the loader refused, and that is
// no program and has no #! line, is a script of this shell's, as POSIX has
// it (execve's ENOEXEC): text, no 0 byte in its first 256. An empty one too.
static int sh_istext(char *path) {
    char b[256];
    int fd, r, i, sx[ST_WORDS];
    // one the caller may run, as POSIX's execve fallback has it: an x bit
    // in its mode (root's too, as on Linux), and access says so
    if (ustat2(path, sx, ST_WORDS) < 0 || !(sx[ST_MODE] & 73)) return 0;
    if (ufaccess(path, ACC_X | ACC_EFFECTIVE) != 0) return 0;
    if ((fd = uopen(path, O_RD)) < 0) return 0;
    r = uread(fd, b, 256);
    uclose(fd);
    if (r < 0) return 0;
    if (r >= 2 && b[0] == '#' && b[1] == '!') return 0;
    i = 0;
    while (i < r) { if (!b[i]) return 0; ++i; }
    return 1;
}

// such a script run by a shell of its own: sh PATH ARG..., its task's id,
// or what spawn said. *SPAWNED becomes that shell's words.
static int sh_runtext(char *path, char ***spawned, int n) {
    char **av, **nw;
    char *cand, *p;
    int i, pid, form;
    if (!(p = sh_dup(path, ustrlen(path)))) return SPAWN_NOMEM;
    if (!(av = (char **)ualloc((n + 2) * sizeof(char *)))) { free(p); return SPAWN_NOMEM; }
    av[0] = "sh";
    av[1] = p;
    i = 1;
    while (i < n) { av[i + 1] = (*spawned)[i]; ++i; }
    av[n + 1] = 0;
    nw = sh_dup_argv(av, n + 1);
    free(av);
    free(p);
    if (!nw) return SPAWN_NOMEM;
    free(*spawned);
    *spawned = nw;
    pid = SPAWN_NOENT;
    form = 0;
    while (form < 4 && pid == SPAWN_NOENT) {
        if ((cand = sh_candidate("sh", form))) pid = spawn(cand, n + 1, nw);
        ++form;
    }
    return pid;
}

static int sh_external(int s, int e, int mine, int bg, char **argv, int n) {
    char **spawned;
    char *cand;
    int pid, err, form, mark;
    if (env_make(s, e)) return 1;
    mark = rd_top;
    if (rd_apply(s, e)) { rd_undo(mark); return 1; }
    spawned = sh_dup_argv(argv, n);
    // the first candidate that is there is the program: a later one
    // is not tried when it would not load or there was no memory
    pid = SPAWN_NOENT;
    err = SPAWN_NOENT;
    form = 0;
    while (spawned && form < 4 && pid < 0 && err == SPAWN_NOENT) {
        cand = sh_candidate(argv[0], form);
        if (cand) { pid = spawn(cand, n, spawned); if (pid < 0) err = pid; }
        ++form;
    }
    if (pid < 0 && err == SPAWN_BAD && cand && sh_istext(cand)) { pid = sh_runtext(cand, &spawned, n); if (pid < 0) err = pid; }
    // what went wrong is said where the command's own stderr goes (2>/dev/null hides it)
    if (!spawned) { ufprintf(STDERR, "sh: out of memory starting %s\n", argv[0]); rd_undo(mark); return 1; }
    if (pid < 0) {
        sh_ep();
        if (err == SPAWN_NOMEM) ufprintf(STDERR, "%s: out of memory to start it\n", argv[0]);
        // an empty name: ash's words, and 127 as ash and bash, the name being none
        else if (err == SPAWN_NOENT && !argv[0][0]) ufprintf(STDERR, ": Permission denied\n");
        else if (err == SPAWN_NOENT) ufprintf(STDERR, "%s: not found\n", argv[0]);
        else if (err == SPAWN_ACCES) ufprintf(STDERR, "%s: Permission denied\n", argv[0]);
        else { ufprintf(STDERR, "%s: cannot run it\n", argv[0]); sh_why(argv[0]); }
        rd_undo(mark);
        free(spawned);
        return err == SPAWN_NOENT ? 127 : 126;
    }
    rd_undo(mark);
    if (bg) { sh_addjob(pid, spawned); return 0; }
    free(spawned);
    if (mine) {
        if (pid_top < STAGE_MAX) { pid_stk[pid_top] = pid; pid_stg[pid_top] = pl_k; ++pid_top; pl_spawned = pid; return 0; }
    }
    return sh_waitpid(pid);
}

// exec [CMD [ARG...]], POSIX's (autoconf's configure: exec 5>>config.log,
// exec 6>&1, exec 7<&0 </dev/null, and exec $CONFIG_SHELL "$0" "$@" to run
// itself again in a better shell). ARGV's N words are exec and CMD's.
// - No CMD: the assignments are the shell's, and the redirections its own
//   descriptors from now on -- to the end of the ( ... ) or $(...) it is in,
//   which run in this shell (sh_sub); in a pipeline's stage, or in the
//   background, they go with the command, as a child's would.
// - CMD: it replaces the shell (SYS_EXECVE), found as sh_external finds a
//   program, with the exported variables, the NAME=VALUE words before
//   exec, and the redirections. In a ( ... ) or $(...), CMD runs and that
//   ends there with its status: a subshell's exec ends the subshell, not
//   this shell. In a pipeline's stage or the background, CMD is that stage.
// - CMD not there: 127, "not found"; there but it will not run: 126. A
//   shell that is not interactive ends then, with that status, as POSIX's
//   does; one at a prompt goes on.
static int sh_exec(int s, int e, int mine, int bg, char **argv, int n) {
    char *cand;
    int sb[4];
    int mark, form, found, r, st;
    if (n == 1) {
        // the redirections first, then the assignments (POSIX 2.9.1): one
        // that cannot be made ends a script, exec being a special builtin
        mark = rd_top;
        if (rd_apply(s, e)) {
            rd_undo(mark);
            if (!interactive && !cmd_soft) { sh_exiting = 1; sh_status = 2; }
            return 2;
        }
        if (sh_assigns(s, e, 0)) { rd_undo(mark); return 1; }
        if (mine || bg) rd_undo(mark);
        else if (!sh_sub) rd_keep(mark);
        return 0;
    }
    if (mine || bg) return sh_external(s, e, mine, bg, argv + 1, n - 1);
    if (sh_sub) {
        st = sh_external(s, e, 0, 0, argv + 1, n - 1);
        sh_exiting = 1;
        sh_status = st;
        return st;
    }
    if (env_make(s, e)) return 1;
    mark = rd_top;
    if (rd_apply(s, e)) {
        rd_undo(mark);
        if (!interactive) { sh_exiting = 1; sh_status = 1; }
        return 1;
    }
    // the first candidate that is there is the program (sh_external)
    found = 0;
    r = 0;
    form = 0;
    while (form < 4 && !found) {
        cand = sh_candidate(argv[1], form);
        if (cand && ustat(cand, sb) == 0) { found = 1; r = uexecve(cand, argv + 1, uenviron()); }
        ++form;
    }
    // back: it is not there, or it would not run (said where its stderr goes)
    sh_bep("exec");
    if (!found) { ufprintf(STDERR, "%s: not found\n", argv[1]); st = 127; }
    else if (r == 0 - 13) { ufprintf(STDERR, "%s: Permission denied\n", argv[1]); st = 126; }
    else { ufprintf(STDERR, "%s: cannot run it\n", argv[1]); sh_why(argv[1]); st = 126; }
    rd_undo(mark);
    if (!interactive) { sh_exiting = 1; sh_status = st; }
    return st;
}

// An alias's NAME as the command word: the command's text again, VALUE in
// NAME's place, run as eval would; not in VALUE's own text again
static int al_expand(int s, int e, int w, int mine) {
    char *t, *v;
    int k, a, o1, w1, w2, e1, n, st;
    if ((a = al_find(tk_w[w])) < 0 || al_busy[a]) return 0 - 1;
    k = 0;
    while (tk_w[w][k]) { if (tk_w[w][k] == C_SQ || tk_w[w][k] == C_DQ || tk_w[w][k] == C_BS || tk_w[w][k] == '$' || tk_w[w][k] == C_BQ) return 0 - 1; ++k; }
    v = al_val[a];
    o1 = tk_o[s]; w1 = tk_o[w]; w2 = tk_e[w]; e1 = tk_e[e - 1];
    n = (w1 - o1) + ustrlen(v) + (e1 - w2);
    if (!(t = (char *)ualloc(n + 2))) return 0 - 1;
    k = 0;
    while (o1 + k < w1) { t[k] = usrc[o1 + k]; ++k; }
    k = ustrcpy(t + k, v) - t - 1;
    while (w2 < e1) { t[k] = usrc[w2]; ++k; ++w2; }
    t[k] = 0;
    if (mine == 1 && (k = pl_child()) != 0) { free(t); return k < 0 ? 1 : 0; }
    al_busy[a] = 1;
    st = sh_unit(t, k, U_PROG, 1);
    al_busy[a] = 0;
    free(t);
    return st;
}

// POSIX's special builtins: an error of theirs ends a script
static int bi_special(char *n) {
    static char *sp[16];
    int i;
    if (!sp[0]) {
        sp[0] = "break"; sp[1] = ":"; sp[2] = "continue"; sp[3] = "."; sp[4] = "eval";
        sp[5] = "exec"; sp[6] = "exit"; sp[7] = "export"; sp[8] = "readonly";
        sp[9] = "return"; sp[10] = "set"; sp[11] = "shift"; sp[12] = "times";
        sp[13] = "trap"; sp[14] = "unset"; sp[15] = 0;
    }
    i = 0;
    while (sp[i]) { if (!ustrcmp(sp[i], n)) return 1; ++i; }
    return 0;
}

static int sh_simple2(int s, int e, int mine, int bg, int base) {
    char **argv;
    int i, argc, n, prefix, st, mark, svm, svm2, fi, bi, nofn;
    // set -n: nothing more is run (not set +n either, as POSIX lets it be)
    if (opt_n && !interactive) return 0;
    cur_o = tk_o[s];
    if (al_n) {
        i = s;
        while (i < e && (tk_t[i] != TK_WORD || sh_assign(tk_w[i]))) i = i + (tk_t[i] == TK_WORD ? 1 : tk_t[i] == TK_IONUM ? 3 : 2);
        if (i < e && (st = al_expand(s, e, i, mine)) >= 0) return st;
    }
    xerr = 0;
    x_cmdst = 0 - 1;
    argc = base;
    i = s;
    prefix = 1;
    while (i < e) {
        if (tk_t[i] != TK_WORD) { i = i + (tk_t[i] == TK_IONUM ? 3 : 2); continue; }
        if (prefix && sh_assign(tk_w[i])) { ++i; continue; }
        prefix = 0;
        if ((argc = sh_expand(tk_w[i], sh_args, argc, ARG_MAX - 1, XF_TILDE)) < 0) return 1;
        ++i;
    }
    n = argc - base;
    sh_args[argc] = 0;
    args_top = argc + 1;
    argv = sh_args + base;
    if (!n) {
        // no command: the assignments are this shell's; the redirections are
        // made (first, so that what an assignment says goes where they say)
        // and undone
        mark = rd_top;
        st = rd_apply(s, e);
        sh_rofail = 0;
        if (!st && sh_assigns(s, e, 0)) st = sh_rofail ? 2 : 1;
        rd_undo(mark);
        if (st) return st;
        return x_cmdst >= 0 ? x_cmdst : 0;
    }
    if (opt_x) sh_trace(argv, n);
    // command [-p] NAME ARG...: NAME, a builtin or a program, never a function
    nofn = 0;
    while (n > 1 && !ustrcmp(argv[0], "command") && (argv[1][0] != '-' || !ustrcmp(argv[1], "-p") || !ustrcmp(argv[1], "--"))) {
        if (argv[1][0] == '-') { if (n < 3 || (argv[2][0] == '-' && argv[2][1])) break; ++argv; --n; }
        ++argv; --n;
        nofn = 1;
    }
    fi = nofn ? 0 - 1 : fn_find(argv[0]);
    if (fi < 0 && !ustrcmp(argv[0], "exec")) return sh_exec(s, e, mine, bg, argv, n);
    bi = fi < 0 ? bi_find(argv[0]) : 0 - 1;
    if (fi < 0 && bi < 0) return sh_external(s, e, mine, bg, argv, n);
    // in the shell, or in a child of its own if a stage follows
    if (mine == 1 && (i = pl_child()) != 0) return i < 0 ? 1 : 0;
    mark = rd_top;
    if (rd_apply(s, e)) {
        rd_undo(mark);
        if (fi < 0 && !nofn && bi_special(argv[0]) && !interactive) { sh_exiting = 1; sh_status = 2; }
        return fi < 0 && bi_special(argv[0]) ? 2 : 1;
    }
    svm = sv_top;
    if (sh_assigns(s, e, 1)) { sv_pop(svm); rd_undo(mark); return 1; }
    svm2 = sv_top;
    if (nofn) ++cmd_soft;
    if (fi >= 0) st = fn_call(fi, argv, n);
    else st = bi_run(bi, argv, n);
    if (nofn) --cmd_soft;
    rd_undo(mark);
    if (svm2 > svm) sv_drop(svm, svm2);
    return st;
}

// tokens S to E, a simple command: its words expanded above those being
// used, which it leaves as it found them
static int sh_simple(int s, int e, int mine, int bg) {
    int base, x0, g0, st;
    base = args_top;
    x0 = xused;
    g0 = glob_used;
    st = sh_simple2(s, e, mine, bg, base);
    args_top = base;
    xused = x0;
    glob_used = g0;
    return st;
}

static int p_simple(int ex, int mine, int bg) {
    int s;
    s = tp;
    while (tp < tn && !perr) {
        if (t_redir(tp)) { p_redir1(); continue; }
        if (t_word(tp)) { ++tp; continue; }
        break;
    }
    if (perr) return 1;
    if (tp == s) { p_fail(); return 1; }
    if (!ex) return 0;
    return sh_simple(s, tp, mine, bg);
}

// ---- the grammar ----

// ( list ): in the shell, which is put back as it was after
static int p_sub(int ex) {
    int *snap;
    char **otr;
    int st, ob, oc, oret, rm;
    if (!ex) { p_list(0); p_need(); return 0; }
    snap = sv_snapshot();
    ob = loopdepth;
    loopdepth = 0;
    // what an exec in it does to the descriptors lasts until its end (sh_exec)
    rm = rd_top;
    otr = tr_enter();
    ++sh_sub;
    st = p_list(1);
    if (sh_exiting) st = sh_status;
    st = tr_leave(otr, st);
    --sh_sub;
    rd_undo(rm);
    if (sh_exiting) st = sh_status;
    p_need();
    loopdepth = ob;
    fl_brk = 0; fl_cont = 0; fl_ret = 0;
    sv_restore(snap);
    return st;
}

static int p_if(int ex) {
    int st, c, done, run, r;
    ++tp;
    done = 0;
    st = 0;
    while (1) {
        ++cond_depth;
        c = p_list(ex && !done);
        --cond_depth;
        p_need();
        if (!p_kw("then")) return 1;
        run = ex && !done && !flow() && c == 0;
        r = p_list(run);
        p_need();
        if (run) { st = r; done = 1; }
        if (t_kw(tp, "elif")) { ++tp; continue; }
        if (t_kw(tp, "else")) {
            ++tp;
            run = ex && !done && !flow();
            r = p_list(run);
            p_need();
            if (run) st = r;
        }
        if (!p_kw("fi")) return 1;
        return st;
    }
}

// after a loop's body or condition: 1 to leave the loop
static int p_loopflow() {
    if (fl_brk) { --fl_brk; return 1; }
    if (fl_cont) { --fl_cont; return fl_cont > 0; }
    return fl_ret || sh_exiting;
}

static int p_while(int ex, int until) {
    int cs, st, c;
    ++tp;
    cs = tp;
    if (!ex) {
        p_list(0); p_need();
        if (!p_kw("do")) return 1;
        p_list(0); p_need();
        if (!p_kw("done")) return 1;
        return 0;
    }
    st = 0;
    ++loopdepth;
    while (1) {
        tp = cs;
        ++cond_depth;
        c = p_list(1);
        --cond_depth;
        if (flow()) { if (fl_ret) st = c; if (p_loopflow()) break; continue; }
        if (until ? c == 0 : c != 0) break;
        ++tp;      // do
        st = p_list(1);
        if (flow() && p_loopflow()) break;
    }
    --loopdepth;
    // past it all
    tp = cs; p_list(0); ++tp; p_list(0); ++tp;
    return st;
}

// for's words, expanded (and wildcards matched) into a block of the
// shell's: for_n of them; 0 if they could not be. for_n is the last
// call's: a for inside the body calls this again, so p_for keeps its own
// count (until 2026-12-19 it read for_n each time round, and an outer
// loop ran only as many times as the inner one had words)
static int for_n;
static char **for_items(int ws, int we) {
    char **items;
    int base, x0, g0, argc, i;
    if (ws < 0) { for_n = sh_npos; return sh_dup_argv(sh_pos, sh_npos); }
    base = args_top; x0 = xused; g0 = glob_used;
    xerr = 0;
    argc = base;
    i = ws;
    while (i < we && argc >= 0) { argc = sh_expand(tk_w[i], sh_args, argc, ARG_MAX - 1, XF_TILDE); ++i; }
    items = 0;
    if (argc >= 0) { for_n = argc - base; items = sh_dup_argv(sh_args + base, for_n); }
    args_top = base; xused = x0; glob_used = g0;
    return items;
}

static int p_for(int ex) {
    char **items;
    char *name;
    int ws, we, bs, i, st, t, n, count;
    ++tp;
    if (!t_word(tp) || !sh_isname(tk_w[tp])) { if (!perr) p_want = "a name"; p_fail(); return 1; }
    name = tk_w[tp];
    ++tp;
    t = tp;
    p_nl();
    ws = 0 - 1; we = 0 - 1;
    if (t_kw(tp, "in")) {
        ++tp;
        ws = tp;
        while (t_word(tp)) ++tp;
        we = tp;
        if (!t_op(tp, OP_SEMI) && !t_op(tp, OP_NL)) { p_fail(); return 1; }
        ++tp;
    }
    else {
        tp = t;
        if (t_op(tp, OP_SEMI)) ++tp;
    }
    p_nl();
    if (!p_kw("do")) return 1;
    bs = tp;
    st = 0;
    if (ex) {
        if (!(items = for_items(ws, we))) {
            st = 1;
        }
        else {
            count = for_n;
            n = ustrlen(name);
            ++loopdepth;
            i = 0;
            while (i < count) {
                sh_setvar(name, n, items[i]);
                tp = bs;
                st = p_list(1);
                if (flow() && p_loopflow()) break;
                ++i;
            }
            --loopdepth;
            free(items);
        }
    }
    tp = bs;
    p_list(0);
    p_need();
    if (!p_kw("done")) return 1;
    return st;
}

static int p_case(int ex) {
    char *word, *pat;
    int wi, matched, this, st, r, s, x0, g0;
    char *one[2];
    ++tp;
    if (!t_word(tp)) { p_fail(); return 1; }
    wi = tp;
    ++tp;
    p_nl();
    if (!p_kw("in")) return 1;
    p_nl();
    word = 0;
    st = 0;
    if (ex) {
        x0 = xused; g0 = glob_used;
        xerr = 0;
        if (sh_expand(tk_w[wi], one, 0, 1, XF_ONE | XF_TILDE) >= 0) word = sh_dup(one[0], ustrlen(one[0]));
        xused = x0; glob_used = g0;
        if (!word) { ex = 0; st = 1; }
    }
    matched = 0;
    while (!t_kw(tp, "esac") && !perr) {
        if (tp >= tn) { p_fail(); break; }
        if (t_op(tp, OP_LP)) ++tp;
        this = 0;
        while (!perr) {
            if (!t_word(tp)) { p_fail(); break; }
            if (ex && !matched && !this && !flow()) {
                xerr = 0;
                if ((pat = x_str(tk_w[tp], tk_w[tp] + ustrlen(tk_w[tp]), XF_PAT))) {
                    if (sh_match(pat, x_strmask, word)) this = 1;
                    free(pat);
                }
            }
            ++tp;
            if (!t_op(tp, OP_PIPE)) break;
            ++tp;
        }
        if (perr) break;
        if (!t_op(tp, OP_RP)) { p_fail(); break; }
        ++tp;
        r = p_list(this);
        if (this) { st = r; matched = 1; }
        if (t_op(tp, OP_DSEMI)) { ++tp; p_nl(); continue; }
        if (!t_kw(tp, "esac")) { if (!perr) p_want = ";; or esac"; p_fail(); }
    }
    if (word) free(word);
    if (perr) return 1;
    ++tp;
    return st;
}

static int p_compound(int ex) {
    int st;
    if (t_kw(tp, "{")) {
        ++tp;
        st = p_list(ex);
        p_need();
        if (!p_kw("}")) return 1;
        return st;
    }
    if (t_op(tp, OP_LP)) {
        ++tp;
        st = p_sub(ex);
        if (!t_op(tp, OP_RP)) { if (!perr) p_want = ")"; p_fail(); return 1; }
        ++tp;
        return st;
    }
    if (t_kw(tp, "if")) return p_if(ex);
    if (t_kw(tp, "while")) return p_while(ex, 0);
    if (t_kw(tp, "until")) return p_while(ex, 1);
    if (t_kw(tp, "for")) return p_for(ex);
    return p_case(ex);
}

static int p_command(int ex) {
    char *name;
    int mine, bg, s, rs, re, st, mark;
    mine = pl_stage;
    bg = pl_bg;
    pl_stage = 0;
    pl_bg = 0;
    if (p_compound_start(tp)) {
        s = tp;
        p_compound(0);
        if (perr) return 1;
        rs = tp;
        p_redirs();
        if (perr) return 1;
        re = tp;
        if (!ex) return 0;
        if (mine == 1 && (st = pl_child()) != 0) { tp = re; return st < 0 ? 1 : 0; }
        mark = rd_top;
        if (rd_apply(rs, re)) st = 1;
        else { tp = s; st = p_compound(1); }
        rd_undo(mark);
        tp = re;
        return st;
    }
    // function NAME [( )] COMPOUND, ksh's and ash's
    if (t_kw(tp, "function") && t_word(tp + 1) && sh_isname(tk_w[tp + 1])) {
        name = tk_w[tp + 1];
        tp = tp + 2;
        if (t_op(tp, OP_LP)) { if (!t_op(tp + 1, OP_RP)) { p_fail(); return 1; } tp = tp + 2; }
        p_nl();
        s = tp;
        if (!p_compound_start(tp)) { if (!perr) p_want = "{"; p_fail(); return 1; }
        p_compound(0);
        if (perr) return 1;
        p_redirs();
        if (perr) return 1;
        if (!ex) return 0;
        return fn_define(name, tk_o[s], tk_e[tp - 1]);
    }
    // NAME ( ) COMPOUND [REDIRECTIONS]: a function
    if (t_word(tp) && t_op(tp + 1, OP_LP)) {
        name = tk_w[tp];
        if (!sh_isname(name) || !t_op(tp + 2, OP_RP)) { ++tp; p_fail(); return 1; }
        tp = tp + 3;
        p_nl();
        s = tp;
        if (!p_compound_start(tp)) { if (!perr) p_want = "{"; p_fail(); return 1; }
        p_compound(0);
        if (perr) return 1;
        p_redirs();
        if (perr) return 1;
        if (!ex) return 0;
        return fn_define(name, tk_o[s], tk_e[tp - 1]);
    }
    return p_simple(ex, mine, bg);
}

// a pipeline whose stages are all simple commands: run as jobs with &
static int p_plainpipe(int s, int e) {
    int t;
    t = tp;
    tp = s;
    if (t_kw(tp, "!")) { tp = t; return 0; }
    while (1) {
        if (p_compound_start(tp) || (t_word(tp) && t_op(tp + 1, OP_LP))) { tp = t; return 0; }
        p_command(0);
        if (!t_op(tp, OP_PIPE)) break;
        ++tp;
        p_nl();
    }
    s = tp == e;
    tp = t;
    return s;
}

// tokens S to E, with & after them: a pipeline's programs become jobs;
// anything else is a shell of its own, sh -c with its text (the
// exported variables go with it; functions and the rest do not)
// The first word of each stage of the plain pipeline S to E is a builtin,
// a function or an alias's: then it runs in the shell, and in the
// background only as a child of its own
static int bg_inshell(int s, int e) {
    int i, start;
    char *w;
    start = 1;
    i = s;
    while (i < e) {
        if (tk_t[i] == TK_OP && tk_v[i] == OP_PIPE) { start = 1; ++i; continue; }
        if (tk_t[i] == TK_IONUM) { i = i + 3; continue; }
        if (tk_t[i] == TK_OP) { i = i + 2; continue; }
        if (start && !sh_assign(tk_w[i])) {
            w = tk_w[i];
            if (bi_find(w) >= 0 || fn_find(w) >= 0 || al_find(w) >= 0 || !ustrcmp(w, "exec")) return 1;
            start = 0;
        }
        ++i;
    }
    return 0;
}

// V as a word that reads back as itself, onto FD
static void wq(int fd, char *v) {
    char *p;
    write(fd, "'", 1);
    while (*v) {
        p = v;
        while (*p && *p != C_SQ) ++p;
        if (p > v) write(fd, v, p - v);
        if (!*p) break;
        write(fd, "'\\''", 4);
        v = p + 1;
    }
    write(fd, "'", 1);
}

// Where there is no fork: this shell's state as a script, which a shell
// of its own runs before TEXT (N characters) -- the variables (exported,
// read only), the functions, the aliases, $1..., set's options, the
// directory and the umask. The script removes itself first. 0, or 1.
static int sh_statefile(char *nm, char *text, int n) {
    char cwd[PATHW];
    char *v;
    int fd, i, k, m;
    sh_tmpname(nm);
    if ((fd = uopen(nm, O_WR + O_CREATE + O_TRUNCATE)) < 0) return 1;
    write(fd, "rm -f ", 6); wq(fd, nm); write(fd, "\n", 1);
    i = 0;
    while (i < nvars) {
        v = sh_vars[i];
        k = 0;
        while (v[k] != '=') ++k;
        if (!(k == 4 && !ustrcmp_n(v, "PPID", 4))) {
            write(fd, v, k + 1);
            wq(fd, v + k + 1);
            write(fd, "\n", 1);
            if (sh_vfl[i] & V_EXPORT) { write(fd, "export ", 7); write(fd, v, k); write(fd, "\n", 1); }
            if (sh_vfl[i] & V_RO) { write(fd, "readonly ", 9); write(fd, v, k); write(fd, "\n", 1); }
        }
        ++i;
    }
    i = 0;
    while (i < nfns) { write(fd, fn_name[i], ustrlen(fn_name[i])); write(fd, "() ", 3); write(fd, fn_text[i], ustrlen(fn_text[i])); write(fd, "\n", 1); ++i; }
    i = 0;
    while (i < al_n) { write(fd, "alias ", 6); write(fd, al_name[i], ustrlen(al_name[i])); write(fd, "=", 1); wq(fd, al_val[i]); write(fd, "\n", 1); ++i; }
    write(fd, "set --", 6);
    i = 0;
    while (i < sh_npos) { write(fd, " ", 1); wq(fd, sh_pos[i]); ++i; }
    write(fd, "\n", 1);
    ufprintf(fd, "set %ce %cu %cx %cf %cC %ca\n", opt_e ? '-' : '+', opt_u ? '-' : '+', opt_x ? '-' : '+', opt_f ? '-' : '+', opt_C ? '-' : '+', opt_a ? '-' : '+');
    if (opt_pf) ufprintf(fd, "set -o pipefail\n");
    if (ugetcwd(cwd, PATHW) > 0) { write(fd, "cd ", 3); wq(fd, cwd); write(fd, "\n", 1); }
    m = uumask(0 - 1);
    uumask(m);
    ufprintf(fd, "umask %c%c%c%c\n", '0', '0' + ((m >> 6) & 7), '0' + ((m >> 3) & 7), '0' + (m & 7));
    write(fd, text, n);
    write(fd, "\n", 1);
    uclose(fd);
    return 0;
}

// Tokens S to E with & after them. A plain pipeline of programs: started
// with no shell between (sh_pipeline). Anything else -- a list, a compound
// command, a builtin or function -- runs in a child of its own: a fork,
// which has all of this shell (plan-shell M3); where there is no fork, a
// shell started with this one's state (sh_statefile). Either way its input
// is a pipe with nothing in it, as POSIX's shell gives a background job.
static int sh_bg(int s, int e) {
    char nm[PATHW], dotnm[PATHW + 4];
    char *av[4];
    char **spawned;
    char *text, *cand;
    int first, n, pid, form, err, q[2], s0, st;
    if (p_plainpipe(s, e) && !bg_inshell(s, e)) {
        tp = s;
        first = pl_top;
        while (1) {
            pl_stk[pl_top] = tp;
            ++pl_top;
            p_command(0);
            if (!t_op(tp, OP_PIPE)) break;
            ++tp;
            p_nl();
        }
        n = pl_top - first;
        sh_pipeline(first, n, 1);
        pl_top = first;
        tp = e;
        return 0;
    }
    av[0] = "sh"; av[1] = 0; av[2] = 0; av[3] = 0;
    s0 = sh_savefd(0);
    if (upipe(q) == 0) { uclose(q[1]); udup2(q[0], 0); uclose(q[0]); }
    if (!sh_nofork) {
        pid = ufork();
        if (pid == 0) {
            njobs = 0;
            pl_kid = 0;
            ++fd0_moved;
            tp = s;
            st = p_andor(1);
            sh_kidexit(st);
        }
        if (pid > 0) {
            sh_restorefd(s0, 0);
            tp = e;
            if (!(spawned = sh_dup_argv(av, 1))) return 1;
            sh_addjob(pid, spawned);
            return 0;
        }
        if (pid == 0 - E_NOSYS) sh_nofork = 1;
    }
    tp = e;
    if (!(text = sh_dup(usrc + tk_o[s], tk_e[e - 1] - tk_o[s]))) { sh_restorefd(s0, 0); ufprintf(STDERR, "sh: out of memory\n"); return 1; }
    st = sh_statefile(nm, text, ustrlen(text));
    free(text);
    if (st) { sh_restorefd(s0, 0); ufprintf(STDERR, "sh: cannot create %s for the background\n", nm); return 1; }
    // sh -c '. FILE' $0: the job's $0 this shell's, as a fork's would be
    av[1] = "-c";
    ustrcpy(dotnm, ". ");
    ustrcpy(dotnm + 2, nm);
    av[2] = dotnm;
    av[3] = sh_zero ? sh_zero : "sh";
    spawned = sh_dup_argv(av, 4);
    if (!spawned || env_make(e, e)) { sh_restorefd(s0, 0); return 1; }
    pid = SPAWN_NOENT; err = SPAWN_NOENT;
    form = 0;
    while (form < 4 && pid < 0 && err == SPAWN_NOENT) {
        cand = sh_candidate("sh", form);
        if (cand) { pid = spawn(cand, 4, spawned); if (pid < 0) err = pid; }
        ++form;
    }
    sh_restorefd(s0, 0);
    if (pid < 0) { uunlink(nm); ufprintf(STDERR, "sh: cannot start a shell for the background\n"); free(spawned); return 1; }
    sh_addjob(pid, spawned);
    return 0;
}

static int p_pipeline(int ex) {
    int neg, first, n, end, st;
    neg = 0;
    if (t_kw(tp, "!")) { neg = 1; ++tp; }
    first = pl_top;
    while (1) {
        if (pl_top >= STAGE_MAX) { ufprintf(STDERR, "sh: more than %d commands in pipelines at once\n", STAGE_MAX); p_fail(); break; }
        pl_stk[pl_top] = tp;
        ++pl_top;
        p_command(0);
        if (perr) break;
        if (!t_op(tp, OP_PIPE)) break;
        ++tp;
        p_nl();
    }
    if (perr) { pl_top = first; return 1; }
    n = pl_top - first;
    end = tp;
    st = 0;
    if (ex) {
        if (neg) ++cond_depth;
        // one command: run here, not in sh_pipeline's bigger frame (a
        // function calling itself goes through this at every level)
        if (n == 1) { tp = pl_stk[first]; st = p_command(1); }
        else st = sh_pipeline(first, n, 0);
        if (neg) { --cond_depth; st = !st; }
        tp = end;
        sh_last = st;
    }
    p_neg = neg;
    pl_top = first;
    return st;
}

// A pipeline with && or || after it is a condition: set -e lets it fail
static int p_andor(int ex) {
    int st, isand, run, r, ranlast, s, cond;
    st = 0;
    ranlast = 0;
    run = ex;
    while (1) {
        cond = 0;
        if (ex) {
            s = tp;
            p_pipeline(0);
            if (perr) return 1;
            cond = t_op(tp, OP_AND) || t_op(tp, OP_OR);
            tp = s;
        }
        if (cond) ++cond_depth;
        r = p_pipeline(run);
        if (cond) --cond_depth;
        if (run) { st = r; ranlast = 1; } else ranlast = 0;
        if (perr || !(t_op(tp, OP_AND) || t_op(tp, OP_OR))) break;
        isand = t_op(tp, OP_AND);
        ++tp;
        p_nl();
        run = ex && !flow() && (isand ? st == 0 : st != 0);
    }
    // trap ERR, and set -e: a failure that was no condition
    if (ex && st && ranlast && !p_neg && !cond_depth && !flow()) {
        if (tr_act[TR_ERR] && !tr_running) { sh_last = st; tr_run(TR_ERR); }
        if (opt_e) { sh_exiting = 1; sh_status = st; }
    }
    return st;
}

static int p_list(int ex) {
    int st, s, e, bg, any;
    st = 0;
    any = 0;
    p_nl();
    while (!p_listend() && !perr) {
        s = tp;
        p_andor(0);
        if (perr) return 1;
        e = tp;
        bg = t_op(tp, OP_AMP);
        any = 1;
        if (ex && !flow()) {
            tp = s;
            if (bg) { st = sh_bg(s, e); sh_last = st; }
            else st = p_andor(1);
            tp = e;
            if (tr_any) sh_runtraps();
        }
        if (t_op(tp, OP_SEMI) || t_op(tp, OP_AMP) || t_op(tp, OP_NL)) { ++tp; p_nl(); }
        else break;
    }
    p_any = any;
    return st;
}

static int p_program(int ex) {
    int st;
    p_nl();
    st = p_list(ex);
    if (!perr && tp < tn) p_fail();
    return st;
}

// ---- units ----
//
// A text split and run on its own -- a function's body, $(...), eval, . --
// with the tokens of the one it is inside kept and put back after.
static char *u_what;       // what to call the text in what is said of it (-c), or 0

enum { US_N = 26 };
static char *ln_src;            // sh_lineat's last count: in this text,
static int ln_o, ln_l, ln_base; // ... to offset ln_o, line ln_l, from line ln_base
static void u_save(int *s) {
    s[0] = (int)usrc; s[1] = ulen; s[2] = (int)tk_blk; s[3] = (int)tk_t; s[4] = (int)tk_v;
    s[5] = (int)tk_o; s[6] = (int)tk_e; s[7] = (int)tk_w; s[8] = tn; s[9] = tcap; s[10] = tp;
    s[11] = (int)wpool; s[12] = wused; s[13] = (int)hd_blk; s[14] = hdn; s[15] = npend;
    s[16] = perr; s[17] = pinc; s[18] = perr_at; s[19] = (int)p_want; s[20] = p_any;
    s[21] = (int)hd_o; s[22] = (int)hd_n; s[23] = (int)hd_q; s[24] = (int)hd_dash; s[25] = (int)hd_d;
}
static void u_restore(int *s) {
    usrc = (char *)s[0]; ulen = s[1]; tk_blk = (int *)s[2]; tk_t = (int *)s[3]; tk_v = (int *)s[4];
    tk_o = (int *)s[5]; tk_e = (int *)s[6]; tk_w = (char **)s[7]; tn = s[8]; tcap = s[9]; tp = s[10];
    wpool = (char *)s[11]; wused = s[12]; hd_blk = (int *)s[13]; hdn = s[14]; npend = s[15];
    perr = s[16]; pinc = s[17]; perr_at = s[18]; p_want = (char *)s[19]; p_any = s[20];
    hd_o = (int *)s[21]; hd_n = (int *)s[22]; hd_q = (int *)s[23]; hd_dash = (int *)s[24]; hd_d = (char **)s[25];
    hd_pend = hd_blk ? hd_blk + 5 * HD_MAX : 0;
    ln_src = 0;
}

// TEXT's N characters split and checked, then run: U_PROG commands, or
// U_CMD one command (a function's). SH_MORE if it is not whole and FINAL
// is not set: more lines may make it so.
//
// The blocks a unit needs are kept for the next at the same depth (a line
// read, a function called, ...), not given back and asked for again: each
// is a syscall.
enum { UC_MAX = 8 };
static char *uc_src[UC_MAX];
static int uc_srccap[UC_MAX];
static char *uc_wp[UC_MAX];
static int uc_wpcap[UC_MAX];
static int *uc_hd[UC_MAX];
static int *uc_tk[UC_MAX];
static int uc_tkcap[UC_MAX];
static int u_depth;

// a block of at least N bytes at *P (holding *CAP): 0, or -1
static int uc_room(char **p, int *cap, int n) {
    int c;
    if (*cap >= n) return 0;
    if (*p) free(*p);
    c = *cap ? *cap : 256;
    while (c < n) c = c * 2;
    if (!(*p = (char *)ualloc(c))) { *cap = 0; return 0 - 1; }
    *cap = c;
    return 0;
}

// the line of the script offset O of the unit's text is on. Counted on
// from the last one asked of the same unit (ln_*: a long if's $(...)s ask
// in order); sh_unit and u_restore forget it when the text changes
static int sh_lineat(int o) {
    int i, l;
    l = u_line;
    i = 0;
    if (usrc && usrc == ln_src && ln_base == u_line && o >= ln_o) { i = ln_o; l = ln_l; }
    while (usrc && i < o && i < ulen) { if (usrc[i] == C_NL) ++l; ++i; }
    ln_src = usrc; ln_o = i; ln_l = l; ln_base = u_line;
    return l;
}
static int sh_curline() { return sh_lineat(cur_o); }

// The shell's stack: where main's frame is, and how much of the default a
// unit may take before it is refused (a function calling itself, eval in
// eval, ...): an error, where running on would be the kernel's page fault.
// The kernel gives a task 65536 words unless its parent asked for more
// (ustack); a quarter is kept for the commands and builtins the deepest
// level runs.
static int sh_stack_top;
enum { SH_STACK_WORDS = 65536 };
static int sh_stack_full() {
    int here;
    if (!sh_stack_top) return 0;
    return sh_stack_top - (int)&here > SH_STACK_WORDS * sizeof(int) / 4 * 3;
}

// The reserved words' nesting over a command's tokens as they come, so
// that one read a line at a time and still open at its end (an if before
// its fi, a case before its esac) is not parsed again at every line: the
// parse checks it only when nothing is open (kt_sp 0). Only where the
// parser takes a word for a reserved one: a command's first word, not
// after an assignment or a redirection, not a for's or case's words, not
// a case's patterns. What it cannot follow (a fi with no if) makes it
// unsure, and the parse checks every line again, as before. And a
// safety net: the parse checks whenever the tokens have doubled since it
// last did, whatever this says.
enum { KT_MAX = 128, KM_ARG = 0, KM_CMD = 1, KM_NOKW = 2, KM_FNAME = 3, KM_CASEW = 4, KM_CASEIN = 5, KM_PAT = 6 };
enum { KS_IF = 1, KS_LOOP = 2, KS_CASE = 3, KS_BRACE = 4, KS_PAREN = 5 };
static int rs_cont;             // sh_loop: this text is the last one's and a line more
static char *rs_src;            // ... and where it was copied, rs_n characters of it
static int rs_n;
static int rs_ok;               // rs_* and kt_* are for the text sh_unit had last at depth 0
static char *rs_wpool;          // ... whose words were in this pool
static int kt_n, kt_sp, kt_mode, kt_redir, kt_unsure, kt_full;
static int kt_stk[KT_MAX];

static void kt_reset() { kt_n = 0; kt_sp = 0; kt_mode = KM_CMD; kt_redir = 0; kt_unsure = 0; kt_full = 0; }
static void kt_push(int k) { if (kt_sp >= KT_MAX) kt_unsure = 1; else { kt_stk[kt_sp] = k; ++kt_sp; } }
static void kt_pop(int k) {
    if (!kt_sp || kt_stk[kt_sp - 1] != k) { kt_unsure = 1; return; }
    --kt_sp;
}
static void kt_word(char *w) {
    if (kt_redir) { kt_redir = 0; return; }
    if (kt_mode == KM_CASEW) { kt_mode = KM_CASEIN; return; }
    if (kt_mode == KM_CASEIN) { if (ustrcmp(w, "in")) kt_unsure = 1; kt_mode = KM_PAT; return; }
    if (kt_mode == KM_PAT) { if (!ustrcmp(w, "esac")) { kt_pop(KS_CASE); kt_mode = KM_ARG; } return; }
    if (kt_mode == KM_FNAME) { kt_mode = KM_CMD; return; }
    if (kt_mode == KM_NOKW) { if (!sh_assign(w)) kt_mode = KM_ARG; return; }
    if (kt_mode != KM_CMD) return;
    if (!ustrcmp(w, "if")) kt_push(KS_IF);
    else if (!ustrcmp(w, "while") || !ustrcmp(w, "until")) kt_push(KS_LOOP);
    else if (!ustrcmp(w, "for")) { kt_push(KS_LOOP); kt_mode = KM_ARG; }
    else if (!ustrcmp(w, "case")) { kt_push(KS_CASE); kt_mode = KM_CASEW; }
    else if (!ustrcmp(w, "{")) kt_push(KS_BRACE);
    else if (!ustrcmp(w, "fi")) { kt_pop(KS_IF); kt_mode = KM_ARG; }
    else if (!ustrcmp(w, "done")) { kt_pop(KS_LOOP); kt_mode = KM_ARG; }
    else if (!ustrcmp(w, "esac")) { kt_pop(KS_CASE); kt_mode = KM_ARG; }
    else if (!ustrcmp(w, "}")) { kt_pop(KS_BRACE); kt_mode = KM_ARG; }
    else if (!ustrcmp(w, "function")) kt_mode = KM_FNAME;
    else if (!ustrcmp(w, "then") || !ustrcmp(w, "else") || !ustrcmp(w, "elif") || !ustrcmp(w, "do") || !ustrcmp(w, "!")) { }
    else if (sh_assign(w)) kt_mode = KM_NOKW;
    else kt_mode = KM_ARG;
}
static void kt_op(int v) {
    if (v >= OP_LESS && v <= OP_CLOBBER) { kt_redir = 1; if (kt_mode == KM_CMD) kt_mode = KM_NOKW; return; }
    kt_redir = 0;
    if (kt_mode == KM_CASEW || kt_mode == KM_CASEIN) { if (v != OP_NL) kt_unsure = 1; return; }
    if (kt_mode == KM_PAT) {
        if (v == OP_RP) kt_mode = KM_CMD;
        else if (v != OP_NL && v != OP_LP && v != OP_PIPE) kt_unsure = 1;
        return;
    }
    if (v == OP_DSEMI) { if (kt_sp && kt_stk[kt_sp - 1] == KS_CASE) kt_mode = KM_PAT; else kt_unsure = 1; return; }
    if (v == OP_LP) { kt_push(KS_PAREN); kt_mode = KM_CMD; return; }
    if (v == OP_RP) { kt_pop(KS_PAREN); kt_mode = KM_CMD; return; }
    kt_mode = KM_CMD;
}
// tokens kt_n to tn followed: 1 if the command is still open at its end
static int kt_open() {
    while (kt_n < tn) {
        if (tk_t[kt_n] == TK_WORD) kt_word(tk_w[kt_n]);
        else if (tk_t[kt_n] == TK_OP) kt_op(tk_v[kt_n]);
        ++kt_n;
    }
    if (kt_unsure || !kt_sp) return 0;
    if (tn >= 2 * kt_full + 64) return 0;
    return 1;
}

static int sh_unit(char *text, int n, int kind, int final) {
    int us[US_N];
    int st, r, i, d, oline, oo, cont;
    if (sh_stack_full()) {
        ufprintf(STDERR, "sh: commands nested too deep for the shell's stack (functions calling functions, eval in eval)\n");
        return 2;
    }
    // sh_loop's text with a line more, at depth 0, aliases none (an
    // alias's text would change what the tokens are): go on from before
    cont = rs_cont && !u_depth && kind == U_PROG && rs_ok && !al_n;
    rs_cont = 0;
    oline = u_line;
    oo = cur_o;
    u_line = u_nextline > 0 ? u_nextline : u_nextline < 0 ? 0 : (u_depth ? sh_curline() : 1);
    u_nextline = 0;
    cur_o = 0;
    u_save(us);
    d = u_depth;
    ++u_depth;
    tn = 0;
    if (d < UC_MAX) {
        usrc = 0; wpool = 0;
        if (uc_room(&uc_src[d], &uc_srccap[d], n + 1) == 0) usrc = uc_src[d];
        if (uc_room(&uc_wp[d], &uc_wpcap[d], 3 * n + 4) == 0) wpool = uc_wp[d];
        if (!uc_hd[d]) uc_hd[d] = ualloc(6 * HD_MAX * sizeof(int));
        hd_blk = uc_hd[d];
        tk_blk = uc_tk[d]; tcap = uc_tkcap[d];
        if (tk_blk) {
            tk_t = tk_blk; tk_v = tk_blk + tcap; tk_o = tk_blk + 2 * tcap; tk_e = tk_blk + 3 * tcap;
            tk_w = (char **)(tk_blk + 4 * tcap);
        }
    }
    else {
        usrc = (char *)ualloc(n + 1);
        wpool = (char *)ualloc(3 * n + 4);
        hd_blk = ualloc(6 * HD_MAX * sizeof(int));
        tk_blk = 0; tcap = 0;
    }
    st = 0;
    if (!usrc || !wpool || !hd_blk) { ufprintf(STDERR, "sh: out of memory\n"); st = 1; }
    else {
        // going on from the last text: only its new line copied
        i = 0;
        if (cont && usrc == rs_src && rs_n <= n) i = rs_n;
        while (i < n) { usrc[i] = text[i]; ++i; }
        usrc[n] = 0;
        ulen = n;
        ln_src = 0;
        if (!d) { rs_src = usrc; rs_n = n; }
        hd_o = hd_blk; hd_n = hd_blk + HD_MAX; hd_q = hd_blk + 2 * HD_MAX; hd_dash = hd_blk + 3 * HD_MAX;
        hd_d = (char **)(hd_blk + 4 * HD_MAX); hd_pend = hd_blk + 5 * HD_MAX;
        // the words' pool moved (grown): its words scanned again, the whole text
        if (!cont || wpool != rs_wpool || rs_off > n) cont = 0;
        if (!cont && !d) kt_reset();
        rs_go = cont;
        r = tk_scan(final);
        rs_go = 0;
        if (!d) { rs_ok = r >= 0; rs_wpool = wpool; }
        if (r < 0) { ufprintf(STDERR, "sh: out of memory\n"); st = 1; }
        else if (r == TK_MORE) st = SH_MORE;
        // still open at its end (an if without its fi yet): not parsed again
        else if (!d && kind == U_PROG && !final && rs_ok && !al_n && kt_open()) st = SH_MORE;
        else if (r == TK_OPEN) {
            sh_ep();
            ufprintf(STDERR, "syntax error: unterminated quoted string\n");
            sh_synerr = 1;
            st = 2;
        }
        else {
            perr = 0; pinc = 0; p_want = 0; tp = 0;
            if (!d) kt_full = tn;
            if (kind == U_PROG) p_program(0);
            else { p_command(0); p_nl(); if (!perr && tp < tn) p_fail(); }
            if (perr && pinc && !final) st = SH_MORE;
            else if (perr) { p_report(u_what); st = 2; }
            // set -n: read, checked, and not run (at a prompt it is run, as POSIX lets a shell)
            else if (opt_n && !interactive) st = 0;
            else {
                tp = 0;
                if (kind == U_PROG) st = p_program(1);
                else st = p_command(1);
            }
        }
    }
    if (d < UC_MAX) { uc_tk[d] = tk_blk; uc_tkcap[d] = tcap; }
    else {
        if (usrc) free(usrc);
        if (wpool) free(wpool);
        if (hd_blk) free(hd_blk);
        if (tk_blk) free(tk_blk);
    }
    --u_depth;
    u_restore(us);
    u_line = oline;
    cur_o = oo;
    return st;
}

// ---- the prompt ----
//
// With no script the shell reads fd 0, which is a person, so it
// prints a prompt carrying the working directory.
//
// The prompt sits on the input line, "c4ix@NAME:/$ ls", NAME the
// machine's (hostname), asked for each time, so a new one shows at
// once -- on a terminal whose writes are seen as soon as they are made,
// where what is typed is echoed after the prompt (sh_prompt_inline).
// Elsewhere it ends with a NEWLINE:
//   - on native c4m, and plain c4 under it, the console is the host's
//     stdio, which has no flush a program can reach -- the only thing
//     that pushes its output out is the newline itself -- so a trailing
//     "$ " would still be sitting in the host's buffer while the shell
//     waited for a key, and the session would look hung. c4sh does the
//     same;
//   - where the console's input is a script (cli.js or c4pc-host with
//     stdin piped, not -i): nothing echoes it, and the output would
//     follow the prompt on its line ("c4ix@c4ix:/$ bin");
//   - on a hypervisor's guest's console, which reaches the control
//     machine a line at a time ("vm1 NAME: ...", hv.c and hv.js), typed
//     at with no echo by vm send.
//
// The desktop's Terminal reads the shell through a pipe, where every
// write arrives at once, and echoes what it sends; it passes -p.
//
// The terminals that do:
//   - the console where the host says it is a terminal someone types at,
//     INFO's C4I_TTY: libjs's page and cli.js -i, c4pc on a PC (the
//     keyboard and COM1) and c4pc-host -i, the Pi's too. Each echoes
//     the keys and writes a task's bytes out as they come (c4pc-host and
//     cli.js flush after every run of the machine). Only where fd 0 and
//     fd 1 are the console itself (its vnode, number 1, vfs.c): on such
//     a host `ssh -T` gives the shell Dropbear's pipes, which echo
//     nothing;
//   - a pty's slave (SYS_TTY's TTY_ISTTY): an ssh login, whose server
//     reads the master the moment the shell writes and whose pty echoes,
//     on any host and in any guest.
enum { C4I_TTY = 0x4000000 };
static int sh_is_console(int fd) {
    int st[ST_WORDS];
    return ufstat(fd, st, ST_WORDS) >= 0 && st[ST_TYPE] == 3 && st[ST_INO] == 1;
}
static int sh_prompt_inline() {
    if (uptykind(STDOUT) == 1) return 1;
    // (native c4m has no C4I_TTY: no syscall more there, x5-c4m.txt)
    if (!(__c4_info() & C4I_TTY)) return 0;
    return sh_is_console(STDIN) && sh_is_console(STDOUT);
}

// the prompt last shown on the input line, which the line editor draws
// again (ed_*, below)
static char pr_text[256];

// $PROMPT_COMMAND, if it is set, is run before each prompt, as bash does it,
// and $? is as it was after. Midnight Commander's subshell is the one that
// asks (ports/mc): it has the shell say where it is and wait to be let go on.
static void sh_text(char *text, char *what);
static void sh_promptcmd() {
    char *c, *own;
    int last;
    c = v_get("PROMPT_COMMAND", 14);
    if (!c || !*c) return;
    // a copy: it may set PROMPT_COMMAND
    if (!(own = (char *)ualloc(ustrlen(c) + 1))) return;
    ustrcpy(own, c);
    last = sh_last;
    sh_text(own, "PROMPT_COMMAND");
    free(own);
    sh_last = last;
    sh_synerr = 0;
}

static int sh_euid = 0 - 1;   // whose shell this is
// $PS1 (or PS2), its parameters expanded, into pr_text: 0, or -1 for none
static int ps_expand(char *name) {
    char *v, *r;
    int n;
    if (!(v = v_get(name, 3))) return 0 - 1;
    n = ustrlen(v);
    if (x_init() < 0 || !(r = x_str(v, v + n, XF_INQ))) return 0 - 1;
    n = 0;
    while (r[n] && n < 255) { pr_text[n] = r[n]; ++n; }
    pr_text[n] = 0;
    free(r);
    return 0;
}

static void sh_prompt() {
    char cwd[128], host[68];
    char *p;
    if (!interactive) return;
    sh_promptcmd();
    if (sh_exiting) return;
    // the person's own PS1 (since plan-shell M7), as POSIX's shell: its
    // parameters expanded, printed as it is
    if (ps1_user && ps_expand("PS1") == 0) { uprintf(inline_prompt ? "%s" : "%s\n", pr_text); return; }
    if (ugethostname(host, 68) < 0) ustrcpy(host, "c4ix");
    // its user's name, where that is not root (plan-users.md U4). (Not
    // asked on native c4m, which has no users: x5-c4m.txt counts the calls)
    if (sh_euid < 0) sh_euid = __c4_info() & C4I_TTY ? ugeteuid() : 0;
    p = ustpcpy(pr_text, sh_euid ? pw_nameof(sh_euid, 0) : "c4ix");
    p = ustpcpy(p, "@");
    p = ustpcpy(p, host);
    if (ugetcwd(cwd, 128) > 0) { p = ustpcpy(p, ":"); p = ustpcpy(p, cwd); }
    // "$ " on the input line, "$" and a newline elsewhere
    ustpcpy(p, inline_prompt ? "$ " : "$");
    uprintf(inline_prompt ? "%s" : "%s\n", pr_text);
}

// Ctrl-C at an interactive shell does nothing to it, as a shell ignores
// SIGINT: the console's goes to the job in front (sched.c), and only a
// shell run from a shell, waiting at its own prompt, is in front itself.
// Entered through a trap frame: the arguments are the trap's.
static void sh_on_int(int type, int sig, int mode, int a, int *bp, int *sp, int *returnpc) {}

// TEXT (a -c or -e argument) run; WHAT names it in what is said
static void sh_text(char *text, char *what) {
    int n;
    n = ustrlen(text);
    if (n >= SRC_MAX) { ufprintf(STDERR, "sh: %s: longer than %d characters: not run\n", what, SRC_MAX - 1); sh_last = 2; sh_synerr = 1; return; }
    u_what = what;
    sh_synerr = 0;
    // sh -c's lines count from 0, as ash's ($LINENO and what is said)
    u_nextline = sa_c ? 0 - 1 : 1;
    if (sh_unit(text, n, U_PROG, 1) == 2 && sh_synerr) sh_last = 2;
    u_what = 0;
}

// ---- the line editor: an ssh login's keys, and the console's ----
//
// Where fd 0 and fd 1 are a pty's slave (an ssh login, uptykind), the
// shell edits the line itself, as readline would: the pty's own lines
// (console.c's ICANON) take Backspace and Ctrl-U and nothing more, and
// show an arrow key as ^[[D. While a line is read the pty is raw -- no
// ICANON, ECHO, ISIG or IEXTEN, a byte a read -- and the shell echoes;
// the termios it found goes back before the line is run, so a program
// gets the pty as it was (and a program that left it raw, ended, has it
// put right). The console of a C4I_TTY host the same (the Pi's, the
// page's, c4pc-host -i's): there the host edits a line, with Backspace
// and nothing more, unless a program asks for its raw keys, as top does
// -- ESC _ T e ESC \ while the line is read, whose Ctrl-C the kernel
// gives the shell as a key (console.c), and ESC _ T c ESC \ after. A
// host that gives no raw keys (SYS_TTY's TTY_CONRAW says) has its own
// line read as before. The desktop's Terminal (-p, on pipes it has given
// a size) the same as the console, ESC _ T e and c, which the Terminal
// takes out of what is written (term.c). The keys:
//   Left Right, Ctrl-B Ctrl-F    a character back or on
//   Ctrl-Left Ctrl-Right, Alt-B Alt-F   a word
//   Home End, Ctrl-A Ctrl-E      the line's start or end
//   Up Down, Ctrl-P Ctrl-N       the lines entered before (ED_HIST of
//                                them): the line being typed is kept
//                                while they are looked at
//   Backspace, Delete, Ctrl-D    the character before the cursor, at it;
//                                Ctrl-D on an empty line is the end of
//                                input, as the pty's VEOF
//   Ctrl-U Ctrl-K Ctrl-W         to the start, to the end, the word before
//   Ctrl-L                       the screen cleared, the line drawn at its top
//   Ctrl-C                       the line dropped (^C), and a new prompt
//   Tab                          the word completed: a command or a file
//                                (ed_complete)
//   Enter                        the line, which goes on the history
// Keys come as an xterm sends them, CSI (ESC [) or SS3 (ESC O) and a
// final; a lone ESC waits for the key after it. A line wider than the
// terminal wraps: the cursor is moved by rows and columns from where it
// is (ed_goto), the columns the pty's size says (80 when never set). A
// character is a cell, a UTF-8 character's continuation bytes none.
// Typing at the line's end only echoes what is typed, as the pty did.
enum { ED_MAX = 4096, ED_HIST = 100, ED_OUT = 512,
       ED_ICANON = 2, ED_ECHO = 8, ED_ISIG = 1, ED_IEXTEN = 32768, ED_VTIME = 5, ED_VMIN = 6,
       ED_ESC = 27, ED_CR = 13, ED_DEL = 127, CM_POOL = 16384, CM_MAX = 512 };
static int ed_on;               // lines are edited here
static int ed_cook[UTW_WORDS];  // the pty's termios, as the shell found it
static int ed_rw[UTW_WORDS];    // ... raw, while a line is read
static char *ed_b;              // the line: ed_n bytes, the cursor before ed_b[ed_p]
static int ed_n, ed_p;
static char *ed_keep;           // the line being typed, while the history is shown
static int ed_nkeep;
static char *ed_h[ED_HIST];     // the lines entered, oldest first
static int ed_nh, ed_hi;        // how many; the one shown (ed_nh: the line typed)
static int ed_cols;
static int ed_plen;             // the prompt's cells
static int ed_cur;              // the terminal's cursor: cells from the prompt's start
static int ed_edge;             // ... at the right margin, its wrap not yet made
static char ed_o[ED_OUT];       // what is to be written
static int ed_no;
static char ed_kb[4];

static void ed_flush() {
    if (ed_no) write(STDOUT, ed_o, ed_no);
    ed_no = 0;
}
static void ed_put(int c) {
    if (ed_no == ED_OUT) ed_flush();
    ed_o[ed_no] = c;
    ++ed_no;
}

static int ed_con;              // the console's keys, not a pty's (ESC _ T e)
static char *cm_pool;           // Tab's names (ed_complete)

static void ed_init() {
    // (native c4m's prompt has its newline: no syscall more there, x5-c4m.txt)
    if (!inline_prompt) return;
    if (uptykind(STDIN) == 1 && uptykind(STDOUT) == 1) {
        if (uptyattr(STDIN, 0, ed_cook) < 0 || !(ed_cook[UTW_LFLAG] & ED_ICANON)) return;
    }
    // the console (inline_prompt: fd 0 and fd 1 are it, on a C4I_TTY host),
    // where the kernel says how its keys are (-1: a kernel from before)
    else if (uconraw(STDIN) == 0) ed_con = 1;
    // the desktop's Terminal (-p, and its pipes have a size): raw keys
    // with ESC _ T e as at the console, its Ctrl-C a key (term.c)
    else if (sa_p && uwinsize(STDIN) >= 0) ed_con = 2;
    else return;
    if (!(ed_b = (char *)ualloc(ED_MAX)) || !(ed_keep = (char *)ualloc(ED_MAX))) return;
    cm_pool = (char *)ualloc(CM_POOL);
    ed_on = 1;
}

// The keys raw while a line is read (ON 1) and back as they were (0). A
// pty: its termios. The console: ESC _ T e ESC \ and ESC _ T c ESC \,
// which the kernel takes out of what is written (console.c) -- 0 if the
// host gave no raw keys, and the line is then the host's to edit.
static int ed_raw(int on) {
    int k;
    if (ed_con) {
        ed_put(ED_ESC); ed_put('_'); ed_put('T'); ed_put(on ? 'e' : 'c'); ed_put(ED_ESC); ed_put(92);
        ed_flush();
        return !on || ed_con == 2 || uconraw(STDIN) == 1;
    }
    if (!on) { uptyattr(STDIN, 1, ed_cook); return 1; }
    if (uptyattr(STDIN, 0, ed_rw) == 0 && (ed_rw[UTW_LFLAG] & ED_ICANON)) {
        k = 0;
        while (k < UTW_WORDS) { ed_cook[k] = ed_rw[k]; ++k; }
    }
    k = 0;
    while (k < UTW_WORDS) { ed_rw[k] = ed_cook[k]; ++k; }
    ed_rw[UTW_LFLAG] = ed_rw[UTW_LFLAG] & ~(ED_ICANON | ED_ECHO | ED_ISIG | ED_IEXTEN);
    ed_rw[UTW_CC + ED_VMIN] = 1;
    ed_rw[UTW_CC + ED_VTIME] = 0;
    uptyattr(STDIN, 1, ed_rw);
    return 1;
}

static void ed_puts(char *s) { while (*s) { ed_put(*s); ++s; } }
// ESC [ N F, N left out when 1
static void ed_csi(int n, int f) {
    char d[12];
    ed_put(ED_ESC); ed_put('[');
    if (n != 1) ed_puts(uitoa(n, d));
    ed_put(f);
}

// the cells of S's bytes FROM to TO
static int ed_cells(char *s, int from, int to) {
    int n;
    n = 0;
    while (from < to) { if ((s[from] & 192) != 128) ++n; ++from; }
    return n;
}
static int ed_at(int i) { return ed_plen + ed_cells(ed_b, 0, i); }

// the cursor to cell TO, by rows and then columns from where it is
static void ed_goto(int to) {
    int r0, c0, r1, c1;
    if (to == ed_cur) return;
    if (ed_edge) { r0 = (ed_cur - 1) / ed_cols; c0 = ed_cols - 1; }
    else { r0 = ed_cur / ed_cols; c0 = ed_cur % ed_cols; }
    r1 = to / ed_cols;
    c1 = to % ed_cols;
    if (r1 < r0) ed_csi(r0 - r1, 'A');
    if (r1 > r0) ed_csi(r1 - r0, 'B');
    // a column, or the margin's wrap undone (CR does)
    if (c1 != c0 || ed_edge) { ed_put(ED_CR); if (c1) ed_csi(c1, 'C'); }
    ed_cur = to;
    ed_edge = 0;
}

// the line's bytes I to J written where the cursor is (at I's cell)
static void ed_text(int i, int j) {
    int c, moved;
    moved = 0;
    while (i < j) {
        c = ed_b[i] & 255;
        ed_put(c);
        if ((c & 192) != 128) { ++ed_cur; moved = 1; }
        ++i;
    }
    if (moved) ed_edge = ed_cur % ed_cols == 0;
}

// the line drawn again from byte I on, the rest of the screen cleared
// after it, and the cursor put back at ed_p
static void ed_redraw(int i) {
    int to;
    to = ed_at(i);
    // at the margin, ESC [ J would take the character there
    if (to == ed_cur && ed_edge) { ed_put(ED_CR); ed_put(10); ed_edge = 0; }
    else ed_goto(to);
    ed_put(ED_ESC); ed_put('['); ed_put('J');
    ed_text(i, ed_n);
    ed_goto(ed_at(ed_p));
}

// the terminal's columns: a pty's size, or the console's (SYS_WINSZ)
static void ed_size() {
    struct winsize w;
    ed_cols = uioctl(STDIN, TIOCGWINSZ, &w) == 0 ? w.ws_col : 0;
    if (ed_cols < 2) ed_cols = 80;
}

// the whole line: the prompt drawn again at the screen's top (Ctrl-L)
static void ed_redraw_all() {
    ed_size();
    ed_put(ED_ESC); ed_put('['); ed_put('H');
    ed_put(ED_ESC); ed_put('['); ed_put('2'); ed_put('J');
    ed_puts(pr_text);
    ed_cur = ed_plen;
    ed_edge = ed_plen > 0 && ed_plen % ed_cols == 0;
    ed_text(0, ed_n);
    ed_goto(ed_at(ed_p));
}

// bytes I to J out of the line, the cursor at I
static void ed_cut(int i, int j) {
    int k;
    k = i;
    while (j < ed_n) { ed_b[k] = ed_b[j]; ++k; ++j; }
    ed_n = k;
    ed_p = i;
}

// the character before byte I, and after it: where each starts
static int ed_back(int i) {
    if (i > 0) --i;
    while (i > 0 && (ed_b[i] & 192) == 128) --i;
    return i;
}
static int ed_fwd(int i) {
    if (i < ed_n) ++i;
    while (i < ed_n && (ed_b[i] & 192) == 128) ++i;
    return i;
}
static int ed_wordback(int i) {
    while (i > 0 && ed_b[i - 1] == ' ') --i;
    while (i > 0 && ed_b[i - 1] != ' ') --i;
    return i;
}
static int ed_wordfwd(int i) {
    while (i < ed_n && ed_b[i] == ' ') ++i;
    while (i < ed_n && ed_b[i] != ' ') ++i;
    return i;
}

static void ed_move(int p) { ed_p = p; ed_goto(ed_at(p)); }

static void ed_insert(int c) {
    int k;
    if (ed_n >= ED_MAX - 1) return;
    k = ed_n;
    while (k > ed_p) { ed_b[k] = ed_b[k - 1]; --k; }
    ed_b[ed_p] = c;
    ++ed_n;
    ++ed_p;
    if (ed_p == ed_n) ed_text(ed_p - 1, ed_p);
    else ed_redraw(ed_p - 1);
}

static void ed_backspace() {
    int i;
    if (!ed_p) return;
    i = ed_back(ed_p);
    // at the line's end, the cell before on the cursor's row: as the pty echoed it
    if (ed_p == ed_n && !ed_edge && ed_cur % ed_cols) {
        ed_cut(i, ed_p);
        ed_put(8); ed_put(' '); ed_put(8);
        --ed_cur;
        return;
    }
    ed_cut(i, ed_p);
    ed_redraw(ed_p);
}

// the line shown made S, N bytes, the cursor at its end
static void ed_show(char *s, int n) {
    int k;
    k = 0;
    while (k < n) { ed_b[k] = s[k]; ++k; }
    ed_n = n;
    ed_p = n;
    ed_redraw(0);
}

// D -1 an older line, 1 a newer one
static void ed_hist(int d) {
    int k;
    k = ed_hi + d;
    if (k < 0 || k > ed_nh) return;
    if (ed_hi == ed_nh) {
        ed_nkeep = 0;
        while (ed_nkeep < ed_n) { ed_keep[ed_nkeep] = ed_b[ed_nkeep]; ++ed_nkeep; }
    }
    ed_hi = k;
    if (k == ed_nh) ed_show(ed_keep, ed_nkeep);
    else ed_show(ed_h[k], ustrlen(ed_h[k]));
}

// the line entered onto the history: not an empty one, nor the last again
static void ed_remember() {
    char *h;
    int k;
    if (!ed_n) return;
    ed_b[ed_n] = 0;
    if (ed_nh && !ustrcmp(ed_h[ed_nh - 1], ed_b)) return;
    if (!(h = (char *)ualloc(ed_n + 1))) return;
    ustrcpy(h, ed_b);
    if (ed_nh == ED_HIST) {
        free(ed_h[0]);
        k = 1;
        while (k < ED_HIST) { ed_h[k - 1] = ed_h[k]; ++k; }
        --ed_nh;
    }
    ed_h[ed_nh] = h;
    ++ed_nh;
}

// ---- Tab: the word before the cursor completed ----
//
// The word starts after the last space, ; | & ( ) < or > before the
// cursor that no backslash quotes. In a command's place -- only spaces
// back to the line's start or one of ; | & ( -- and with no / in it, it
// is a command: the builtins and the files in PATH's directories.
// Anywhere else, or with a /, it is a file: the names in its directory
// (the working one where it names none), those starting with a dot only
// when it does. One name: the rest of it, then a space, or the / of a
// directory. More: as much as they all share; with nothing to add, they
// are listed under the line, in columns down, and the prompt and the line
// are drawn again below them. None: a bell. A space or one of the
// shell's own characters in a name goes in after a backslash.
static int cm_n, cm_np;
static int cm_off[CM_MAX];
static char *cm_bi = "break cd continue echo eval exit export false help jobs kill local mv pwd read return rm set shift test true umask unset wait";

static int cm_sep(int c) {
    return c == ' ' || c == ';' || c == '|' || c == '&' || c == '(' || c == ')' || c == '<' || c == '>';
}
static int cm_special(int c) {
    return cm_sep(c) || c == 9 || c == 34 || c == 39 || c == 92 || c == '$' || c == '*' || c == '?' || c == '`' || c == '#' || c == '[';
}

// whether S starts with P's N bytes
static int cm_starts(char *s, char *p, int n) {
    int k;
    k = 0;
    while (k < n) { if (s[k] != p[k]) return 0; ++k; }
    return 1;
}

// S's N bytes a name that matched, / after a DIR's; each name once
static void cm_add(char *s, int n, int dir) {
    int k, at;
    if (cm_n == CM_MAX || cm_np + n + 2 > CM_POOL) return;
    at = cm_np;
    k = 0;
    while (k < n) { cm_pool[at + k] = s[k]; ++k; }
    if (dir) { cm_pool[at + k] = '/'; ++k; }
    cm_pool[at + k] = 0;
    k = 0;
    while (k < cm_n) { if (!ustrcmp(cm_pool + cm_off[k], cm_pool + at)) return; ++k; }
    cm_off[cm_n] = at;
    ++cm_n;
    cm_np = at + ustrlen(cm_pool + at) + 1;
}

// DIR's names that start with P's N bytes: files only for a command (CMD)
static void cm_dir(char *dir, char *p, int n, int cmd) {
    char nm[NAME_MAX];
    int i, r;
    i = 0;
    while ((r = udirent(dir, i, nm)) >= 0) {
        ++i;
        if (nm[0] == '.' && (n == 0 || p[0] != '.')) continue;
        if (!ustrcmp(nm, ".") || !ustrcmp(nm, "..")) continue;
        if (cmd && r == 1) continue;
        if (cm_starts(nm, p, n)) cm_add(nm, ustrlen(nm), r == 1);
    }
}

// the matches listed under the line, sorted, in columns down; then the
// prompt and the line again
static void cm_list() {
    int k, j, n, width, cols, rows, r, c;
    char *a;
    k = 1;
    while (k < cm_n) {
        j = k;
        while (j > 0 && ustrcmp(cm_pool + cm_off[j - 1], cm_pool + cm_off[j]) > 0) {
            n = cm_off[j]; cm_off[j] = cm_off[j - 1]; cm_off[j - 1] = n;
            --j;
        }
        ++k;
    }
    width = 0;
    k = 0;
    while (k < cm_n) { n = ustrlen(cm_pool + cm_off[k]); if (n > width) width = n; ++k; }
    width = width + 2;
    cols = ed_cols / width;
    if (cols < 1) cols = 1;
    rows = (cm_n + cols - 1) / cols;
    ed_goto(ed_at(ed_n));
    ed_put(ED_CR); ed_put(10);
    r = 0;
    while (r < rows) {
        c = 0;
        while (c < cols) {
            k = c * rows + r;
            if (k < cm_n) {
                a = cm_pool + cm_off[k];
                ed_puts(a);
                // to the next column, if a name is there
                if (k + rows < cm_n) { n = ustrlen(a); while (n < width) { ed_put(' '); ++n; } }
            }
            ++c;
        }
        ed_put(ED_CR); ed_put(10);
        ++r;
    }
    ed_puts(pr_text);
    ed_cur = ed_plen;
    ed_edge = ed_plen > 0 && ed_plen % ed_cols == 0;
    ed_text(0, ed_n);
    ed_goto(ed_at(ed_p));
}

static void ed_complete() {
    char w[PATHW], dir[PATHW];
    int ws, i, n, k, cmd, sl, wl, pl, l, c;
    char *p, *d, *a;
    if (!cm_pool) return;
    // the word: after the last separator before the cursor, a backslash's
    // character taken as it is
    ws = 0;
    i = 0;
    while (i < ed_p) {
        if (ed_b[i] == 92 && i + 1 < ed_p) { i = i + 2; continue; }
        if (cm_sep(ed_b[i])) ws = i + 1;
        ++i;
    }
    k = ws;
    while (k > 0 && ed_b[k - 1] == ' ') --k;
    cmd = k == 0 || ed_b[k - 1] == ';' || ed_b[k - 1] == '|' || ed_b[k - 1] == '&' || ed_b[k - 1] == '(';
    wl = 0;
    sl = 0 - 1;
    i = ws;
    while (i < ed_p && wl < PATHW - 1) {
        if (ed_b[i] == 92 && i + 1 < ed_p) ++i;
        if (ed_b[i] == '/') sl = wl;
        w[wl] = ed_b[i];
        ++wl;
        ++i;
    }
    w[wl] = 0;
    cm_n = 0;
    cm_np = 0;
    if (sl >= 0) {
        // DIR/PREFIX, "/" for /PREFIX
        k = 0;
        while (k < sl) { dir[k] = w[k]; ++k; }
        if (sl == 0) { dir[0] = '/'; k = 1; }
        dir[k] = 0;
        p = w + sl + 1;
        pl = wl - sl - 1;
        cm_dir(dir, p, pl, 0);
    } else if (cmd) {
        p = w;
        pl = wl;
        a = cm_bi;
        while (*a) {
            n = 0;
            while (a[n] && a[n] != ' ') ++n;
            if (n >= pl && cm_starts(a, p, pl)) cm_add(a, n, 0);
            a = a + n;
            if (*a == ' ') ++a;
        }
        if (!(d = v_get("PATH", 4))) d = sh_pathdef;
        while (*d) {
            n = 0;
            while (d[n] && d[n] != ':') ++n;
            if (n && n < PATHW) {
                k = 0;
                while (k < n) { dir[k] = d[k]; ++k; }
                dir[n] = 0;
                cm_dir(dir, p, pl, 1);
            }
            d = d + n;
            if (*d == ':') ++d;
        }
    } else {
        p = w;
        pl = wl;
        if (ugetcwd(dir, PATHW) <= 0) ustrcpy(dir, ".");
        cm_dir(dir, p, pl, 0);
    }
    if (!cm_n) { ed_put(7); return; }
    // as much as every name shares, past what is typed
    a = cm_pool + cm_off[0];
    l = ustrlen(a);
    k = 1;
    while (k < cm_n) {
        d = cm_pool + cm_off[k];
        i = pl;
        while (i < l && d[i] == a[i]) ++i;
        l = i;
        ++k;
    }
    if (l == pl && cm_n > 1) { cm_list(); return; }
    i = pl;
    while (i < l) {
        c = a[i] & 255;
        if (cm_special(c)) ed_insert(92);
        ed_insert(c);
        ++i;
    }
    if (cm_n == 1 && (l == 0 || a[l - 1] != '/')) ed_insert(' ');
}

// a key's byte: the shell's buffer first (bi_read's rd_getc may have
// left some there), then the pty, one byte a read, so that what is typed
// after Enter stays the pty's, for the program the line runs
static int ed_key() {
    if (rdpos < rdlen) { ++rdpos; return rdbuf[rdpos - 1] & 255; }
    if (uread(STDIN, ed_kb, 1) != 1) return 0 - 1;
    return ed_kb[0] & 255;
}

// ESC's key: CSI or SS3 and its final, or Alt and a key. 1 done, -1 the end of input
static int ed_esc() {
    int c, n1, n2, which;
    if ((c = ed_key()) < 0) return 0 - 1;
    if (c == 'b') { ed_move(ed_wordback(ed_p)); return 1; }
    if (c == 'f') { ed_move(ed_wordfwd(ed_p)); return 1; }
    // ESC E ... newline: an event the desktop's Terminal sent a program
    // drawing in it that ended before reading it (sh_loop's ESC E)
    if (c == 'E' && ed_con == 2) {
        c = ed_key();
        while (c >= 0 && c != 10) c = ed_key();
        return c < 0 ? 0 - 1 : 1;
    }
    if (c != '[' && c != 'O') return 1;
    n1 = 0;
    n2 = 0;
    which = 1;
    while (1) {
        if ((c = ed_key()) < 0) return 0 - 1;
        if (c >= '0' && c <= '9') {
            if (which == 1) n1 = n1 * 10 + c - '0';
            else n2 = n2 * 10 + c - '0';
        }
        else if (c == ';') which = 2;
        else break;
    }
    if (c == 'A') ed_hist(0 - 1);
    else if (c == 'B') ed_hist(1);
    else if (c == 'C') ed_move(n2 >= 3 ? ed_wordfwd(ed_p) : ed_fwd(ed_p));
    else if (c == 'D') ed_move(n2 >= 3 ? ed_wordback(ed_p) : ed_back(ed_p));
    else if (c == 'H') ed_move(0);
    else if (c == 'F') ed_move(ed_n);
    else if (c == '~') {
        if (n1 == 1 || n1 == 7) ed_move(0);
        else if (n1 == 4 || n1 == 8) ed_move(ed_n);
        else if (n1 == 3 && ed_p < ed_n) { ed_cut(ed_p, ed_fwd(ed_p)); ed_redraw(ed_p); }
    }
    return 1;
}

// A line of the pty's onto rb at LEN, as sh_getline: the new length, -1
// at the end of input with nothing typed, -3 for Ctrl-C
static int ed_line(int len) {
    int c, r, k;
    // (no raw keys from the console's host: its line, as before)
    if (!ed_raw(1)) { ed_raw(0); return sh_getline(len); }
    ed_size();
    ed_n = 0;
    ed_p = 0;
    ed_hi = ed_nh;
    ed_plen = ed_cells(pr_text, 0, ustrlen(pr_text));
    ed_cur = ed_plen;
    ed_edge = ed_plen > 0 && ed_plen % ed_cols == 0;
    r = 0 - 4;
    while (r == 0 - 4) {
        c = ed_key();
        if (c < 0) r = ed_n ? 0 : 0 - 1;
        else if (c == 10 || c == ED_CR) {
            ed_goto(ed_at(ed_n));
            ed_put(10);
            ed_remember();
            r = 0;
        }
        else if (c == 3) {
            ed_goto(ed_at(ed_n));
            ed_put('^'); ed_put('C'); ed_put(10);
            r = 0 - 3;
        }
        else if (c == 4) {
            if (!ed_n) r = 0 - 1;
            else if (ed_p < ed_n) { ed_cut(ed_p, ed_fwd(ed_p)); ed_redraw(ed_p); }
        }
        else if (c == ED_DEL || c == 8) ed_backspace();
        else if (c == ED_ESC) { if (ed_esc() < 0) r = ed_n ? 0 : 0 - 1; }
        else if (c == 1) ed_move(0);
        else if (c == 5) ed_move(ed_n);
        else if (c == 2) ed_move(ed_back(ed_p));
        else if (c == 6) ed_move(ed_fwd(ed_p));
        else if (c == 16) ed_hist(0 - 1);
        else if (c == 14) ed_hist(1);
        else if (c == 21) { if (ed_p) { ed_cut(0, ed_p); ed_redraw(0); } }
        else if (c == 11) { if (ed_p < ed_n) { ed_n = ed_p; ed_redraw(ed_p); } }
        else if (c == 23) { k = ed_wordback(ed_p); if (k < ed_p) { ed_cut(k, ed_p); ed_redraw(ed_p); } }
        else if (c == 12) ed_redraw_all();
        else if (c == 9) ed_complete();
        else if (c >= 32) ed_insert(c);
        ed_flush();
    }
    ed_raw(0);
    if (r < 0) return r;
    k = 0;
    while (k < ed_n) {
        if (!sh_toolong && rb_room(len + 2) == 0) { rb[len] = ed_b[k]; ++len; }
        else sh_toolong = 1;
        ++k;
    }
    rb[len] = 0;
    return len;
}

// The commands of fd 0 or the script, each run as soon as it is whole:
// a line, and the lines after it while a quote, an if, a here-document
// ... is open ("> " at a prompt).
static void sh_loop() {
    int n, n0, r, st, eof, lines, first, chld;
    lines = 0;
    while (!sh_exiting) {
        sh_reap();
        x_shrink();
        if (tr_any) sh_runtraps();
        if (sh_exiting) break;
        sh_prompt();
        n = 0;
        eof = 0;
        sh_toolong = 0;
        first = lines + 1;
        while (1) {
            // jobs that end while the prompt waits are reaped then
            // (sh_on_chld), only while the line is read, unless the
            // script's own trap has CHLD
            chld = interactive && njobs && !tr_act[17];
            if (chld) { __c4_signal(17, (int *)&sh_on_chld); sh_on_chld(0, 17, 0, 0, 0, 0, 0); }
            r = ed_on ? ed_line(n) : sh_getline(n);
            if (chld) __c4_signal(17, (int *)0);
            // Ctrl-C at the editor: the lines so far dropped, a new prompt
            if (r == 0 - 3) { r = 0 - 2; break; }
            if (r < 0) { eof = 1; break; }
            // ESC E: an event the desktop's Terminal sent a program drawing in
            // it (window.h) that ended before reading it. Not a command, and
            // whatever it carries is no quote.
            if (!n && r >= 2 && rb[0] == 27 && rb[1] == 'E') { r = 0 - 2; break; }
            n0 = n;
            n = r;
            if (sh_toolong || rb_room(n + 1) < 0) { sh_toolong = 1; break; }
            rb[n] = C_NL;
            ++n;
            rb[n] = 0;
            // set -v: each line as it is read, on stderr
            if (opt_v) write(STDERR, rb + n0, n - n0);
            ++lines;
            sh_synerr = 0;
            u_nextline = first;
            rs_cont = n0 > 0;
            st = sh_unit(rb, n, U_PROG, 0);
            rs_cont = 0;
            if (st != SH_MORE) { n = 0; break; }
            if (interactive) {
                if (ps2_user && ps_expand("PS2") == 0) uprintf(inline_prompt ? "%s" : "%s\n", pr_text);
                else { ustrcpy(pr_text, "> "); uprintf(inline_prompt ? "%s" : ">\n", pr_text); }
            }
        }
        if (r == 0 - 2) continue;
        if (sh_toolong) {
            ufprintf(STDERR, "sh: a command longer than %d characters: not run\n", SRC_MAX - 1);
            sh_last = 2;
            if (eof) break;
            continue;
        }
        if (eof) {
            // the end of the input with a command not whole: what it is says so
            if (n) {
                sh_synerr = 0;
                u_nextline = first;
                sh_unit(rb, n, U_PROG, 1);
                if (sh_synerr) { sh_last = 2; if (!interactive) sh_status = 2; }
            }
            if (interactive) uprintf("\n");
            break;
        }
        // a script's syntax error ends it, as sh's does
        if (sh_synerr) { sh_last = 2; if (!interactive) { sh_status = 2; break; } }
    }
}

// The value of KEY (a "KEY N" or "KEY: N" line) in the file PATH, 0 where
// there is none
static int sh_numof(char *path, char *key) {
    char b[4096], *p;
    int n, k;
    if ((n = uslurp(path, b, 4095)) <= 0) return 0;
    b[n] = 0;
    k = ustrlen(key);
    p = b;
    while (*p) {
        if (!ustrncmp(p, key, k)) return uatoi(p + k);
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return 0;
}

// Does the running kernel have fewer system calls than the installed base's
// programs know? base's record says how many they know (calls:, pkg.c's
// hold_back) and /proc/version how many the kernel has: a kernel from before
// 2026-12-17 does not say, and has fewer. So the new kernel is not running
// yet, though pkg said nothing: a pkg from before 2026-12-17 upgraded it, or
// this machine's kernel comes from elsewhere (a guest's, from the control
// machine). No record (a live disk): nothing to say
static int sh_kernel_behind() {
    int want;
    want = sh_numof(sizeof(int) == 8 ? "/usr/lib/pkg/records/base-64.pkg" : "/usr/lib/pkg/records/base-32.pkg", "calls: ");
    return want && sh_numof("/proc/version", "calls ") < want;
}

// U7: a desktop boot with `login on` cannot pass "desktop &" to the login
// shell (Busybox's login execs it), so init leaves a marker (/tmp/c4ix-desktop,
// root's, 0644; /tmp is never kept, so it is this boot's) and the shell starts
// the desktop itself -- but only for a ROOT login on the CONSOLE (3.9, decision
// 5): not a non-root user, and not an SSH or su pty. It then does what init's
// own --desktop boot does (init.c): persist, the desktop behind, top in front.
static void sh_desktop_login() {
    int st[ST_WORDS];
    int notop, fd, n;
    char buf[16];
    if (!interactive) return;
    if (ugeteuid() != 0) return;                   // a root login only
    if (uptykind(0) != 0) return;                  // the console, not a pty (SSH/su is 1 or 2)
    // The marker init leaves is a real root-owned file. /tmp is world-
    // writable, so a user could drop a symbolic link of this name to a
    // root-owned file and have the root login follow it. Open it with
    // O_NOFOLLOW -- the kernel refuses a trailing symbolic link with ELOOP
    // in one atomic step, with no lstat-then-open race -- then judge the
    // marker by the opened descriptor's own stat (ufstat), never a name
    // looked up a second time.
    if ((fd = uopen("/tmp/c4ix-desktop", O_RD | O_NOFOLLOW)) < 0) return;   // no marker, or a link
    if (ufstat(fd, st, ST_WORDS) < 0 || st[ST_TYPE] != 2 ||
        st[ST_UID] != 0 || (st[ST_MODE] & 18)) { uclose(fd); return; }   // root's real file, not others' to write (0022)
    notop = 0;
    n = uread(fd, buf, 15);
    uclose(fd);
    if (n > 0) { buf[n] = 0; if (ustarts(buf, "notop")) notop = 1; }
    sh_text("persist -d 60 &", "-desktop");
    sh_text("desktop &", "-desktop");
    if (!notop) sh_text("top", "-desktop");
}

// the big tables, zeroed data, which the image's file does not hold (a
// shell's .c4r is no bigger for them): 0
static char *st_args[ARG_MAX];
static char *st_sv_name[SV_MAX];
static char *st_sv_old[SV_MAX];
static int st_sv_flg[SV_MAX];
static int st_pl_stk[STAGE_MAX];
static int st_pid_stk[STAGE_MAX];
static int st_pid_stg[STAGE_MAX];

static int sh_tables() {
    int i;
    // in the shell's own data, not the heap: from the heap, in one block
    // or in seven, they left a boot's free memory in two pieces
    // (test-c4ix-free, 2026-12-27)
    sh_args = st_args;
    sv_name = st_sv_name;
    sv_old = st_sv_old;
    sv_flg = st_sv_flg;
    pl_stk = st_pl_stk;
    pid_stk = st_pid_stk;
    pid_stg = st_pid_stg;
    i = 0;
    while (i < ARG_MAX) { sh_args[i] = 0; ++i; }
    pl_rd = 0 - 1;
    return 0;
}

// fd 0 a terminal: a pty's slave (an ssh login), the console, or a pipe
// with a window size (the desktop's Terminal sets one before it starts the
// shell). A pipe or a file of commands is none: sh < FILE and cmd | sh are
// not interactive, as POSIX has it (no banner, no prompt, a script's
// rules), unless -i says so
static int sh_fd0_tty() {
    return uptykind(STDIN) == 1 || uwinsize(STDIN) >= 0;
}

int main(int argc, char **argv) {
    int i, note[4];
    sh_stack_top = (int)&i;

    script_fd = STDIN;
    interactive = 1;
    sh_zero = argv[0];
    ifs_def[0] = ' '; ifs_def[1] = C_TAB; ifs_def[2] = C_NL; ifs_def[3] = 0;
    if (rb_room(256) < 0 || sh_tables() < 0) { ufprintf(STDERR, "sh: out of memory\n"); return 1; }
    sh_args_parse(argc, argv);
    if (sa_bad) return 2;
    v_import(sh_keeps_path(argc, argv));
    sh_setvar("OPTIND", 6, "1");
    sh_defaults();
    if (argv[0][0] == '-') v_login();
    // -c CMD [NAME [ARG...]]: the status is the last command's, or exit's.
    // An SSH server runs `ssh host CMD` so, with argv[0] the shell's name
    // (Dropbear's execchild).
    if (sa_c) {
        if (sa_k >= argc) { ufprintf(STDERR, "sh: -c: a command is wanted\n"); return 2; }
        interactive = sa_i;
        if (sa_k + 1 < argc) sh_zero = argv[sa_k + 1];
        if (sa_k + 2 < argc) { sh_pos = argv + sa_k + 2; sh_npos = argc - sa_k - 2; }
        if (interactive) sh_startfiles(argc, argv);
        sh_text(argv[sa_k], "-c");
        i = sh_exittrap(sh_exiting ? sh_status : sh_last);
        tmp_reap();
        return i;
    }
    if (sa_p) inline_prompt = 1;
    else inline_prompt = sh_prompt_inline();
    if (sa_s) {
        // -s ARG...: fd 0's commands, the ARGs $1... (interactive as fd 0's
        // commands alone are)
        interactive = sa_i || sa_p || sh_fd0_tty();
        sh_pos = argv + sa_k;
        sh_npos = argc - sa_k;
    }
    else if (sa_k < argc) {
        i = sa_k;
        interactive = sa_i;
        if ((script_fd = uopen(argv[i], O_RD)) < 0) {
            ufprintf(STDERR, "sh: can't open '%s'\n", argv[i]);
            return 127;
        }
        // the script is the shell's to read, not what it starts: a server
        // the script started held it open, and an open file cannot be
        // removed (vfs.c), so `sshd off` could not take /etc/rc's line out
        ucloexec(script_fd, 1);
        // out of the way of the descriptors a script names for itself
        // (autoconf's: 3 to 7, (exec 3>&0) among them), as bash keeps its at 255
        script_fd = sh_highfd(script_fd);
        sh_zero = argv[i];
        sh_pos = argv + i + 1;
        sh_npos = argc - i - 1;
    }
    // fd 0's commands: interactive with -i, the Terminal's -p, or where
    // fd 0 is a terminal (sh_fd0_tty)
    else interactive = sa_i || sa_p || sh_fd0_tty();
    if (interactive) {
        ed_init();
        __c4_signal(2, (int *)&sh_on_int);
        uprintf("c4ix-sh -- 'help' for builtins, 'exit' or end-of-file to leave\n");
        // pkg put a new kernel in /boot, and this boot's is the one before
        // (pkg.c, NOTE). Not looked for on native c4m: x5-c4m.txt counts the calls
        if (inline_prompt && ustat("/var/log/restart-needed", note) >= 0)
            uprintf("A new kernel is installed: it runs once this machine is restarted (reboot).\n");
        else if (inline_prompt && sh_kernel_behind())
            uprintf("The kernel running is older than this system's programs, which may need a newer one:\n"
                    "restart this machine (reboot) to run the one installed, or pkg upgrade if none is.\n");
    }
    i = 0;
    while (i < sa_nrun && !sh_exiting) {
        sh_prompt();
        if (interactive) uprintf("%s\n", sa_run[i]);
        sh_text(sa_run[i], "--run");
        ++i;
    }
    sh_startfiles(argc, argv);
    sh_desktop_login();
    sh_loop();
    // a script that ends without exit: the last command's status
    if (!sh_exiting && !sh_synerr) sh_status = sh_last;
    sh_status = sh_exittrap(sh_status);
    tmp_reap();
    if (script_fd != STDIN) uclose(script_fd);
    return sh_status;
}
