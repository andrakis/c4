// libc: stdio.h. libc.h has the interface.
//
// A FILE is a descriptor and a buffer. Output collects in the buffer and
// goes out a write() at a time: when it fills, at a newline on a line-
// buffered stream (stdout when it is a terminal... and C4IX's consoles
// and pipes are all terminals as far as this library can tell, so stdout
// is line-buffered), at fflush and fclose, and at exit: every FILE open
// then, as C has it (fflush(0) too). stderr is not buffered at all. Input reads a buffer's worth at a time.
//
// fseek and ftell move a FILE over lseek, dropping what it had read ahead
// or writing out what it had waiting; fread takes what the buffer holds
// and reads the rest straight into the caller's memory. A FILE that both
// reads and writes ("r+" and the rest) has one buffer for both: writing
// drops what was read ahead, putting the descriptor back where the reader
// is, and reading writes out what waits. fflush writes only what was
// written, never what was read.
//
// scanf, sscanf and fscanf read C's conversions: d i u o x X p n c s and
// [set], with a width, * to read without storing and h hh l ll lengths,
// and f e g a, whose number fp.c reads (strtod).
//
// printf is the whole of C's integer and string formatting: flags
// - + space 0 #, a width and a precision (either may be *), the length
// modifiers hh h l ll z j t (all one word here), and the conversions
// d i u o x X c s p n %, and f F e E g G, whose digits are fp.c's: the
// exact ones, rounded once, as glibc prints them. stdio.c never says
// double itself -- the value goes to fp.c as its two words -- so that
// this unit does not need c4lc's float helpers.

#include "sys.h"
#include "libc.h"

FILE *stdin;
FILE *stdout;
FILE *stderr;
// for a -fpic library (libc.h, __C4IX_SHLIB)
FILE **__c4ix_stdin() { return &stdin; }
FILE **__c4ix_stdout() { return &stdout; }
FILE **__c4ix_stderr() { return &stderr; }

static void file_add(FILE *f);
static FILE *file_new(int fd, int flags) {
    FILE *f;
    if (!(f = (FILE *)malloc(sizeof(FILE)))) return 0;
    f->fd = fd;
    f->flags = flags;
    f->buf = 0;
    f->pos = 0;
    f->len = 0;
    f->ungot = -1;
    // its lock: malloc's memory is not zeroed without the MMU
    f->lk = 0; f->lkown = 0; f->lkdep = 0;
    file_add(f);
    return f;
}

// stdin, stdout and stderr exist before main does, and before a program's
// own constructors: libc's run at priority 100, which gcc keeps for the
// implementation, and a program's at 101 and up (docs/c4lc-design.md 13.3).
// A shared libc.c4s's run first anyway (C4IX's loader); this is for static
// links (the bare machine, C4DOS)
void __attribute__((constructor (100))) __stdio_init() {
    stdin = file_new(0, __F_READ);
    stdout = file_new(1, __F_WRITE | __F_LINE);
    stderr = file_new(2, __F_WRITE | __F_UNBUF);
}

static int file_buf(FILE *f) {
    if (f->buf) return 1;
    if (!(f->buf = malloc(BUFSIZ))) { f->flags = f->flags | __F_ERR; return 0; }
    f->flags = f->flags | __F_OWNBUF;
    return 1;
}


// ---- threads (docs/c4ix-threads.md) ----
//
// A FILE's calls are one thread's at a time: a recursive lock in each,
// whose owner is the thread's block (the first thread's is 1), so that a
// call inside another -- vfprintf's fputc, fclose's fflush -- takes it
// again. Nothing is locked until the program makes a thread.
long *__c4ix_tb();
int __c4ix_threads();
void umutex_lock(long *m);
void umutex_unlock(long *m);
static long stdio_me() { long *tb; tb = __c4ix_tb(); return tb ? (long)tb : 1; }
static void stdio_lock(FILE *f) {
    long me;
    if (!__c4ix_threads()) return;
    me = stdio_me();
    if (f->lkown == me) { ++f->lkdep; return; }
    umutex_lock(&f->lk);
    f->lkown = me;
    f->lkdep = 1;
}
static void stdio_unlock(FILE *f) {
    if (!__c4ix_threads() || f->lkown != stdio_me()) return;
    if (--f->lkdep == 0) { f->lkown = 0; umutex_unlock(&f->lk); }
}

// Every FILE open, for fflush(0) and exit, which C has write out what each
// holds. Before, only stdout's and stderr's went: a program that never
// closed what it wrote -- Busybox sed's `w FILE`, which gnulib's headers
// are made by (GNU m4's build: plan-buildtools.md T1) -- lost its last
// buffer, the file cut at a multiple of BUFSIZ. The list has its own lock
// once there are threads
static FILE **file_all;
static int file_n, file_cap, file_lk;
static void file_add(FILE *f) {
    FILE **n;
    if (__c4ix_threads()) umutex_lock(&file_lk);
    if (file_n == file_cap) {
        n = (FILE **)realloc((char *)file_all, (file_cap ? file_cap * 2 : 16) * sizeof(FILE *));
        if (n) { file_all = n; file_cap = file_cap ? file_cap * 2 : 16; }
    }
    if (file_n < file_cap) file_all[file_n++] = f;
    if (__c4ix_threads()) umutex_unlock(&file_lk);
}
static void file_drop(FILE *f) {
    int i;
    if (__c4ix_threads()) umutex_lock(&file_lk);
    i = 0;
    while (i < file_n && file_all[i] != f) ++i;
    if (i < file_n) file_all[i] = file_all[--file_n];
    if (__c4ix_threads()) umutex_unlock(&file_lk);
}
static int fflush__u(FILE *f);
// what every FILE has written and not sent: fflush(0). Not what one read
// ahead, which POSIX leaves alone there (glibc's too). Each under its lock
static int flush_all() {
    FILE *f;
    int i, r;
    r = 0;
    i = 0;
    while (1) {
        if (__c4ix_threads()) umutex_lock(&file_lk);
        f = i < file_n ? file_all[i] : 0;
        if (__c4ix_threads()) umutex_unlock(&file_lk);
        if (!f) break;
        stdio_lock(f);
        if (fflush__u(f) == EOF) r = EOF;
        stdio_unlock(f);
        ++i;
    }
    return r;
}


static int fflush__u(FILE *f) {
    int n, w;
    if (!f) return flush_all();
    if (!(f->flags & __F_DIRTY)) return 0;
    f->flags = f->flags & ~__F_DIRTY;
    if (f->pos == 0) return 0;
    n = 0;
    while (n < f->pos) {
        w = write(f->fd, f->buf + n, f->pos - n);
        if (w <= 0) { f->flags = f->flags | __F_ERR; f->pos = 0; errno = EIO; return EOF; }
        n = n + w;
    }
    f->pos = 0;
    return 0;
}

static int fputc__u(int c, FILE *f) {
    char one[2];
    if (!(f->flags & __F_WRITE)) { f->flags = f->flags | __F_ERR; errno = EBADF; return EOF; }
    if (f->flags & __F_UNBUF) {
        one[0] = c;
        if (write(f->fd, one, 1) != 1) { f->flags = f->flags | __F_ERR; return EOF; }
        return c & 255;
    }
    if (!file_buf(f)) return EOF;
    if (!(f->flags & __F_DIRTY)) {
        // what was read ahead goes: the descriptor goes back to the reader
        if (f->len > f->pos || f->ungot >= 0)
            lseek(f->fd, -(f->len - f->pos + (f->ungot >= 0)), SEEK_CUR);
        f->pos = 0;
        f->len = 0;
        f->ungot = -1;
        f->flags = (f->flags & ~__F_EOF) | __F_DIRTY;
    }
    f->buf[f->pos++] = c;
    if (f->pos == BUFSIZ || ((f->flags & __F_LINE) && c == 10)) {
        if (fflush(f) == EOF) return EOF;
    }
    return c & 255;
}

int putc(int c, FILE *f) { return fputc(c, f); }
int putchar(int c) { return fputc(c, stdout); }

// N bytes at S into F, its lock held. Buffered, a run goes into the
// buffer at once, as fputc__u would have put it a byte at a time: the
// first byte of a run through fputc__u itself (the buffer made, what was
// read ahead given back), and a flush where fputc__u flushes -- the
// buffer full, or a newline on a line-buffered stream. (A byte at a time
// through fputc took the lock twice a byte: a fifth of btop's time.)
static int file_write(FILE *f, char *s, int n) {
    int i, k, j;
    if ((f->flags & __F_UNBUF) && n > 0) {
        if (write(f->fd, s, n) != n) { f->flags = f->flags | __F_ERR; return EOF; }
        return n;
    }
    i = 0;
    while (i < n) {
        if (!(f->flags & __F_DIRTY) || !f->buf) {
            if (fputc__u(s[i], f) == EOF) return EOF;
            ++i;
            continue;
        }
        k = BUFSIZ - f->pos;
        if (k > n - i) k = n - i;
        if (f->flags & __F_LINE) {
            j = 0;
            while (j < k && s[i + j] != 10) ++j;
            if (j < k) k = j + 1;
        }
        memcpy(f->buf + f->pos, s + i, k);
        f->pos = f->pos + k;
        i = i + k;
        if (f->pos == BUFSIZ || ((f->flags & __F_LINE) && s[i - 1] == 10)) {
            if (fflush(f) == EOF) return EOF;
        }
    }
    return n;
}

static int fputs__u(char *s, FILE *f) { return file_write(f, s, strlen(s)) == EOF ? EOF : 1; }

static int puts__u(char *s) {
    if (file_write(stdout, s, strlen(s)) == EOF) return EOF;
    return fputc(10, stdout) == EOF ? EOF : 1;
}

static int fwrite__u(char *p, int size, int n, FILE *f) {
    if (size <= 0 || n <= 0) return 0;
    if (file_write(f, p, size * n) == EOF) return 0;
    return n;
}

static int fgetc__u(FILE *f) {
    int c;
    if (f->ungot >= 0) { c = f->ungot; f->ungot = -1; return c; }
    if (!(f->flags & __F_READ)) { f->flags = f->flags | __F_ERR; errno = EBADF; return EOF; }
    if (f->flags & __F_EOF) return EOF;
    // reading the terminal: what was written to it first goes out first
    if (f == stdin) fflush(stdout);
    if ((f->flags & __F_DIRTY) && fflush(f) == EOF) return EOF;
    if (f->pos >= f->len) {
        if (!file_buf(f)) return EOF;
        f->len = read(f->fd, f->buf, BUFSIZ);
        f->pos = 0;
        if (f->len <= 0) {
            if (f->len < 0) f->flags = f->flags | __F_ERR;
            f->flags = f->flags | __F_EOF;
            f->len = 0;
            return EOF;
        }
    }
    return f->buf[f->pos++] & 255;
}

int getc(FILE *f) { return fgetc(f); }
int getchar() { return fgetc(stdin); }

static int ungetc__u(int c, FILE *f) {
    if (c == EOF || f->ungot >= 0) return EOF;
    f->ungot = c & 255;
    f->flags = f->flags & ~__F_EOF;
    return c & 255;
}

static char *fgets__u(char *s, int n, FILE *f) {
    char *q, *end, *p, *pe;
    int c;
    if (n <= 0) return 0;
    q = s;
    end = s + n - 1;
    while (q < end) {
        c = fgetc(f);
        if (c == EOF) break;
        *q++ = c;
        if (c == 10) break;
        // then the line as far as the buffer has it, without a call for each byte
        if (f->pos < f->len) {
            p = f->buf + f->pos;
            pe = f->len - f->pos < end - q ? f->buf + f->len : p + (end - q);
            c = 0;
            while (p < pe && c != 10) c = *q++ = *p++;
            f->pos = p - f->buf;
            if (c == 10) break;
        }
    }
    *q = 0;
    return q > s ? s : 0;
}

// a line of any length into *LINE (grown as needed), to DELIM and with
// it (getline's is the newline); its length, or -1
static int getdelim__u(char **line, int *cap, int delim, FILE *f) {
    int n, c;
    char *nb;
    if (!line || !cap) { errno = EINVAL; return -1; }
    if (!*line || *cap <= 0) { *cap = 128; if (!(*line = malloc(*cap))) return -1; }
    delim = delim & 255;
    n = 0;
    while ((c = fgetc(f)) != EOF) {
        if (n + 2 > *cap) {
            if (!(nb = realloc(*line, *cap * 2))) return -1;
            *line = nb;
            *cap = *cap * 2;
        }
        (*line)[n++] = c;
        if (c == delim) break;
    }
    (*line)[n] = 0;
    return n ? n : -1;
}

static int fread__u(char *p, int size, int n, FILE *f) {
    int total, got, k, c;
    if (size <= 0 || n <= 0) return 0;
    if ((f->flags & __F_DIRTY) && fflush(f) == EOF) return 0;
    total = size * n;
    got = 0;
    if (f->ungot >= 0 && got < total) { p[got++] = f->ungot; f->ungot = -1; }
    while (got < total) {
        // what the buffer holds, then a large read straight into p, or
        // the buffer filled again by fgetc for a small one
        if (f->pos < f->len) {
            k = f->len - f->pos;
            if (k > total - got) k = total - got;
            memcpy(p + got, f->buf + f->pos, k);
            f->pos = f->pos + k;
            got = got + k;
            continue;
        }
        if (!(f->flags & __F_READ) || (f->flags & __F_EOF)) break;
        if (total - got >= BUFSIZ && f != stdin) {
            k = read(f->fd, p + got, total - got);
            if (k <= 0) { f->flags = f->flags | (k < 0 ? __F_ERR | __F_EOF : __F_EOF); break; }
            got = got + k;
            continue;
        }
        if ((c = fgetc(f)) == EOF) break;
        p[got++] = c;
    }
    return got / size;
}

// The descriptor's place, less what was read ahead, or plus what waits
// (an off_t: past 2 GB too; ftell's long says -1 there, EOVERFLOW)
static off_t ftell__u(FILE *f) {
    off_t at;
    if ((at = lseek(f->fd, 0, SEEK_CUR)) < 0) return -1;
    if (f->flags & __F_DIRTY) return at + f->pos;
    at = at - (f->len - f->pos);
    if (f->ungot >= 0) at = at - 1;
    return at;
}

static int fseek__u(FILE *f, off_t off, int whence) {
    if (fflush(f) == EOF) return -1;
    if (whence == SEEK_CUR) {
        off = off - (f->len - f->pos);
        if (f->ungot >= 0) off = off - 1;
    }
    if (lseek(f->fd, off, whence) < 0) return -1;
    f->pos = 0;
    f->len = 0;
    f->ungot = -1;
    f->flags = f->flags & ~__F_EOF;
    return 0;
}

static void rewind__u(FILE *f) {
    fseek(f, 0, SEEK_SET);
    f->flags = f->flags & ~__F_ERR;
}

// ---- scanf ----

// Where scanned text comes from: a FILE, or a string; and how much of it
// was taken (%n)
struct src {
    FILE *f;
    char *s;
    int n;
};

static int src_get(struct src *r) {
    int c;
    if (r->f) c = fgetc(r->f);
    else if (*r->s) c = *r->s++ & 255;
    else c = EOF;
    if (c != EOF) r->n = r->n + 1;
    return c;
}

static void src_unget(struct src *r, int c) {
    if (c == EOF) return;
    r->n = r->n - 1;
    if (r->f) ungetc(c, r->f);
    else r->s = r->s - 1;
}

// By number, as isspace is: libc is built without -conforming, where c4lc's
// escapes are c4cc's and '\f' is the letter f, so scanf split words at f and v.
static int scan_space(int c) { return c == ' ' || (c >= 9 && c <= 13); }

static int scan_digit(int c, int base) {
    int d;
    if (c >= '0' && c <= '9') d = c - '0';
    else if (c >= 'a' && c <= 'z') d = c - 'a' + 10;
    else if (c >= 'A' && c <= 'Z') d = c - 'A' + 10;
    else return -1;
    return d < base ? d : -1;
}

// fp.c: the float or double in TEXT, stored at DST; 0 if there is none
int __c4ix_scanfp(char *text, int *dst, int isdouble);

// size: 0 int, 1 short (h), 2 char (hh), 3 long long (ll)
static void scan_store(int *dst, int size, unsigned int v) {
    if (size == 1) *(short *)dst = v;
    else if (size == 2) *(char *)dst = v;
    else if (size == 3 && sizeof(int) == 8) *dst = v;   // ll: a word at 64 bits
    else if (size == 3) { dst[0] = v; dst[1] = (int)v < 0 ? -1 : 0; }
    else *dst = v;
}

// a long long's conversion (ll), and on a 64-bit machine a word's (none or
// l), stored whole from VV: a 32-bit machine's long long is two words, the
// low one first
static void scan_store64(int *dst, int size, long long vv) {
    if (sizeof(int) == 8) *dst = (int)vv;
    else { dst[0] = (int)vv; dst[1] = (int)(vv >> 16 >> 16); }
}

static int scan_core(struct src *r, char *fmt, va_list ap) {
    int done, c, skip, width, size, conv, base, neg, digits, d, k, inv, lo, hi;
    unsigned int v;
    long long vv;
    char *p, *q;
    char set[256];
    char text[80];
    done = 0;
    while (*fmt) {
        if (scan_space(*fmt & 255)) {
            while (scan_space(*fmt & 255)) ++fmt;
            while (scan_space(c = src_get(r))) ;
            src_unget(r, c);
            continue;
        }
        if (*fmt != '%' || fmt[1] == '%') {
            if (*fmt == '%') {
                ++fmt;
                while (scan_space(c = src_get(r))) ;
            } else c = src_get(r);
            if (c != (*fmt & 255)) {
                src_unget(r, c);
                return c == EOF && done == 0 ? EOF : done;
            }
            ++fmt;
            continue;
        }
        ++fmt;
        skip = 0;
        if (*fmt == '*') { skip = 1; ++fmt; }
        width = 0;
        while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt - '0'); ++fmt; }
        size = 0;
        if (*fmt == 'h') { ++fmt; size = 1; if (*fmt == 'h') { ++fmt; size = 2; } }
        else if (*fmt == 'l') { ++fmt; size = 4; if (*fmt == 'l') { ++fmt; size = 3; } }
        else if (*fmt == 'L' || *fmt == 'q') { ++fmt; size = 3; }
#ifdef __c4_lp64__
        // LP64: size_t, intmax_t and ptrdiff_t are a long's 8 bytes, as l
        else if (*fmt == 'z' || *fmt == 'j' || *fmt == 't') { ++fmt; size = 4; }
#else
        else if (*fmt == 'z' || *fmt == 'j' || *fmt == 't') ++fmt;
#endif
        conv = *fmt++;
        if (conv == 'n') {
#ifdef __c4_lp64__
            if (!skip) scan_store(va_arg(ap, int *), size == 4 ? 3 : size, r->n);   // %ln: 8 bytes
#else
            if (!skip) scan_store(va_arg(ap, int *), size == 4 ? 0 : size, r->n);
#endif
            continue;
        }
        if (conv != 'c' && conv != '[') {
            while (scan_space(c = src_get(r))) ;
            src_unget(r, c);
        }
        if (conv == 'c') {
            if (!width) width = 1;
            p = skip ? 0 : va_arg(ap, char *);
            k = 0;
            while (k < width && (c = src_get(r)) != EOF) { if (p) p[k] = c; ++k; }
            if (k < width) return done == 0 ? EOF : done;
            if (!skip) ++done;
            continue;
        }
        if (conv == 's' || conv == '[') {
            if (conv == '[') {
                inv = 0;
                if (*fmt == '^') { inv = 1; ++fmt; }
                k = 0;
                while (k < 256) { set[k] = inv; ++k; }
                if (*fmt == ']') { set[']'] = !inv; ++fmt; }
                while (*fmt && *fmt != ']') {
                    lo = *fmt & 255;
                    if (fmt[1] == '-' && fmt[2] && fmt[2] != ']') {
                        hi = fmt[2] & 255;
                        while (lo <= hi) { set[lo] = !inv; ++lo; }
                        fmt = fmt + 3;
                    } else { set[lo] = !inv; ++fmt; }
                }
                if (*fmt == ']') ++fmt;
            }
            p = skip ? 0 : va_arg(ap, char *);
            k = 0;
            while (!width || k < width) {
                c = src_get(r);
                if (c == EOF) break;
                if (conv == 's' ? scan_space(c) : !set[c]) { src_unget(r, c); break; }
                if (p) p[k] = c;
                ++k;
            }
            if (k == 0) return c == EOF && done == 0 ? EOF : done;
            if (p) p[k] = 0;
            if (!skip) ++done;
            continue;
        }
        if (conv == 'f' || conv == 'e' || conv == 'g' || conv == 'a' ||
            conv == 'E' || conv == 'G' || conv == 'F' || conv == 'A') {
            // the longest run that can be part of a number; strtod decides
            k = 0;
            if (!width || width > 78) width = 78;
            while (k < width) {
                c = src_get(r);
                if (c == EOF) break;
                if (!((c >= '0' && c <= '9') || c == '.' || c == '+' || c == '-' ||
                      c == 'e' || c == 'E' || c == 'x' || c == 'X' || c == 'p' || c == 'P' ||
                      (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F') ||
                      c == 'i' || c == 'n' || c == 't' || c == 'y' || c == 'I' || c == 'N' ||
                      c == 'T' || c == 'Y')) { src_unget(r, c); break; }
                text[k] = c;
                ++k;
            }
            text[k] = 0;
            if (k == 0) return c == EOF && done == 0 ? EOF : done;
            q = skip ? 0 : va_arg(ap, char *);
            if (!__c4ix_scanfp(text, (int *)(q ? q : text), size == 4 || size == 3)) return done;
            if (!skip) ++done;
            continue;
        }
        // the integers
        base = 10;
        if (conv == 'o') base = 8;
        else if (conv == 'x' || conv == 'X' || conv == 'p') base = 16;
        else if (conv == 'i') base = 0;
        else if (conv != 'd' && conv != 'u') return done;
        if (!width) width = 0x7fffffff;
        k = 0;
        neg = 0;
        v = 0;
        vv = 0;
        digits = 0;
        c = src_get(r);
        if ((c == '-' || c == '+') && k < width) { neg = c == '-'; ++k; c = src_get(r); }
        if ((base == 0 || base == 16) && c == '0' && k < width) {
            ++k;
            c = src_get(r);
            if ((c == 'x' || c == 'X') && k < width) { base = 16; ++k; c = src_get(r); }
            else {
                if (base == 0) base = 8;
                digits = 1;             // the 0 was a digit
            }
        } else if (base == 0) base = 10;
        while (k < width && (d = scan_digit(c, base)) >= 0) {
            v = v * base + d;
            vv = vv * base + d;
            ++digits;
            ++k;
            c = src_get(r);
        }
        src_unget(r, c);
        if (!digits) return c == EOF && done == 0 ? EOF : done;
        if (neg) { v = -v; vv = 0 - vv; }
        if (!skip) {
#ifdef __c4_lp64__
            // LP64: %d an int's 4 bytes, %ld and %lld 8, low ones first
            if (size == 3 || size == 4) scan_store64(va_arg(ap, int *), size, vv);
            else scan_store(va_arg(ap, int *), size, v);
#else
            if (size == 3 || (sizeof(int) == 8 && (size == 0 || size == 4))) scan_store64(va_arg(ap, int *), size, vv);
            else scan_store(va_arg(ap, int *), size == 4 ? 0 : size, v);
#endif
            ++done;
        }
    }
    return done;
}

static int vfscanf__u(FILE *f, char *fmt, va_list ap) {
    struct src r;
    r.f = f; r.s = 0; r.n = 0;
    return scan_core(&r, fmt, ap);
}

int vsscanf(char *s, char *fmt, va_list ap) {
    struct src r;
    r.f = 0; r.s = s; r.n = 0;
    return scan_core(&r, fmt, ap);
}

int vscanf(char *fmt, va_list ap) { return vfscanf(stdin, fmt, ap); }

int sscanf(char *s, char *fmt, ...) {
    va_list ap;
    va_list walk;
    int n;
    va_start(ap, fmt);
    walk = ap;
    n = vsscanf(s, fmt, walk);
    va_end(ap);
    return n;
}

int fscanf(FILE *f, char *fmt, ...) {
    va_list ap;
    va_list walk;
    int n;
    va_start(ap, fmt);
    walk = ap;
    n = vfscanf(f, fmt, walk);
    va_end(ap);
    return n;
}

int scanf(char *fmt, ...) {
    va_list ap;
    va_list walk;
    int n;
    va_start(ap, fmt);
    walk = ap;
    n = vfscanf(stdin, fmt, walk);
    va_end(ap);
    return n;
}

int feof(FILE *f) { return (f->flags & __F_EOF) != 0; }
int ferror(FILE *f) { return (f->flags & __F_ERR) != 0; }
int getw(FILE *f) {
    int w;
    return fread(&w, sizeof(int), 1, f) == 1 ? w : EOF;
}
int putw(int w, FILE *f) { return fwrite(&w, sizeof(int), 1, f) == 1 ? 0 : EOF; }

void clearerr(FILE *f) { f->flags = f->flags & ~(__F_EOF | __F_ERR); }
int fileno(FILE *f) { return f->fd; }

static int setvbuf__u(FILE *f, char *buf, int mode, int size) {
    f->flags = f->flags & ~(__F_LINE | __F_UNBUF);
    if (mode == _IONBF) f->flags = f->flags | __F_UNBUF;
    else if (mode == _IOLBF) f->flags = f->flags | __F_LINE;
    return 0;
}

// "r" "w" "a" "r+" "w+" "a+", with or without "b"
static int mode_flags(char *mode, int *fflags) {
    int o, plus;
    plus = strchr(mode, '+') != 0;
    if (mode[0] == 'r') { o = plus ? O_RDWR : O_RDONLY; *fflags = plus ? __F_READ | __F_WRITE : __F_READ; }
    else if (mode[0] == 'w') { o = (plus ? O_RDWR : O_WRONLY) | O_CREAT | O_TRUNC; *fflags = plus ? __F_READ | __F_WRITE : __F_WRITE; }
    else if (mode[0] == 'a') { o = (plus ? O_RDWR : O_WRONLY) | O_CREAT | O_APPEND; *fflags = plus ? __F_READ | __F_WRITE : __F_WRITE; }
    else { errno = EINVAL; return -1; }
    return o;
}

FILE *fopen(char *path, char *mode) {
    int o, fd, ff;
    FILE *f;
    if ((o = mode_flags(mode, &ff)) < 0) return 0;
    if ((fd = open(path, o, 438)) < 0) return 0;
    if (!(f = file_new(fd, ff))) { close(fd); errno = ENOMEM; return 0; }
    return f;
}

// F's descriptor on PATH's file instead, so that stdout's is still 1 (PATH 0:
// the same file, another mode); closed, and 0, when PATH does not open
FILE *freopen(char *path, char *mode, FILE *f) {
    int o, fd, ff;
    if ((o = mode_flags(mode, &ff)) < 0) return 0;
    fflush(f);
    if (path) {
        if ((fd = open(path, o, 438)) < 0) { o = errno; fclose(f); errno = o; return 0; }
        if (fd != f->fd) {
            o = dup2(fd, f->fd);
            close(fd);
            if (o < 0) return 0;
        }
    }
    f->flags = ff | (f->flags & (__F_OWNBUF | __F_LINE | __F_UNBUF));
    f->pos = 0;
    f->len = 0;
    f->ungot = -1;
    return f;
}

FILE *fdopen(int fd, char *mode) {
    int ff;
    if (mode_flags(mode, &ff) < 0) return 0;
    return file_new(fd, ff);
}

static int fclose__u(FILE *f) {
    int r;
    if (!f) return EOF;
    file_drop(f);
    r = fflush(f);
    if (close(f->fd) < 0) r = EOF;
    if (f->flags & __F_OWNBUF) free(f->buf);
    if (f != stdin && f != stdout && f != stderr) free((char *)f);
    return r;
}

// ---- printf ----

// Where formatted output goes: a FILE, or a buffer of CAP bytes.
struct sink {
    FILE *f;
    char *s;
    int cap;
    int n;              // characters produced, whether or not they fit
};

static void sink_put(struct sink *k, int c) {
    if (k->f) fputc(c, k->f);
    else if (k->n < k->cap - 1) k->s[k->n] = c;
    ++k->n;
}

static void sink_pad(struct sink *k, int c, int n) { while (n > 0) { sink_put(k, c); --n; } }

// fp.c
int __c4ix_fmtfpw(char *o, unsigned int hi, unsigned int lo, int conv, int prec, int alt, int plus, int space);
extern int __c4ix_fpspecial;

static char *conv_digits = "0123456789abcdef";
static char *conv_DIGITS = "0123456789ABCDEF";

// one integer conversion
// hi is the high word of a 32-bit target's long long (%lld), else 0:
// while it is not 0 the number is divided in 16-bit pieces, as a word
// holds at most 32 bits there
static void fmt_int(struct sink *k, unsigned int hi, unsigned int v, int neg, int base, int upper, int left, int zero,
                    int plus, int space, int alt, int width, int prec) {
    char tmp[40];
    char *dig;
    int n, len, pad, signch, prefix;
    unsigned int r, q1, t;
    dig = upper ? conv_DIGITS : conv_digits;
    n = 0;
    while (hi) {
        r = hi % base; hi = hi / base;
        t = (r << 16) | (v >> 16); q1 = t / base; r = t % base;
        t = (r << 16) | (v & 0xFFFF);
        v = (q1 << 16) | (t / base);
        tmp[n++] = dig[t % base];
    }
    while (v) { tmp[n++] = dig[v % base]; v = v / base; }
    if (prec < 0) prec = 1;
    len = n > prec ? n : prec;
    signch = neg ? '-' : plus ? '+' : space ? ' ' : 0;
    prefix = 0;
    if (alt && base == 16 && n > 0) prefix = 2;
    if (alt && base == 8 && len <= n) { len = n + 1; }
    pad = width - len - prefix - (signch ? 1 : 0);
    if (!left && !(zero && prec == 1)) sink_pad(k, ' ', pad);
    if (signch) sink_put(k, signch);
    if (prefix) { sink_put(k, '0'); sink_put(k, upper ? 'X' : 'x'); }
    if (!left && zero && prec == 1) sink_pad(k, '0', pad);
    sink_pad(k, '0', len - n);
    while (n > 0) { --n; sink_put(k, tmp[n]); }
    if (left) sink_pad(k, ' ', pad);
}

// one floating-point conversion: fp.c writes the sign and the number,
// and the padding is done here -- zeros go after the sign, and never
// pad an inf or a nan. The longest is %.1000f of 1e308: 1311 bytes.
static char fmt_fpbuf[1400];
static void fmt_fp(struct sink *k, unsigned int hi, unsigned int lo, int conv, int left, int zero,
                   int plus, int space, int alt, int width, int prec) {
    int n, i;
    if (prec > 1000) prec = 1000;
    n = __c4ix_fmtfpw(fmt_fpbuf, hi, lo, conv, prec, alt, plus, space);
    if (__c4ix_fpspecial) zero = 0;
    i = 0;
    if (!left && !zero) sink_pad(k, ' ', width - n);
    if (fmt_fpbuf[0] == '-' || fmt_fpbuf[0] == '+' || fmt_fpbuf[0] == ' ') { sink_put(k, fmt_fpbuf[0]); i = 1; }
    if (!left && zero) sink_pad(k, '0', width - n);
    while (i < n) { sink_put(k, fmt_fpbuf[i]); ++i; }
    if (left) sink_pad(k, ' ', width - n);
}

// POSIX's %N$s, the Nth argument: where it is needs the size of those before
// it, a double or a long long being two words on a 32-bit machine, and each
// one's conversion in FMT says it.
// a position at S, "12$": the number, and how many characters; 0, none
static int pos_at(char *s, int *len) {
    int n, i;
    n = 0;
    i = 0;
    while (s[i] >= '0' && s[i] <= '9') { n = n * 10 + (s[i] - '0'); ++i; }
    if (!i || s[i] != '$') return 0;
    *len = i + 1;
    return n;
}
static va_list pos_arg(char *fmt, va_list ap, int want) {
    char *s;
    int i, len, ll, w;
    if (sizeof(long) == 8) return ap + want - 1;     // a 64-bit machine's: a word each
    i = 1;
    while (i < want) {
        w = 1;
        s = fmt;
        while (*s) {
            if (*s++ != '%') continue;
            if (*s == '%') { ++s; continue; }
            if (pos_at(s, &len) != i) continue;
            s = s + len;
            ll = 0;
            while (*s && !isalpha(*s)) ++s;
            while (*s == 'h' || *s == 'l' || *s == 'z' || *s == 'j' || *s == 't' || *s == 'L' || *s == 'q') {
                if (*s == 'q' || (*s == 'l' && s[1] == 'l')) ll = 1;
                ++s;
            }
            if (ll || strchr("feEgGF", *s)) w = 2;
            break;
        }
        ap = ap + w;
        ++i;
    }
    return ap;
}

static int fmt_core(struct sink *k, char *fmt, va_list ap) {
    int left, zero, plus, space, alt, width, prec, c, v, n, ll, pos;
    unsigned int hi, lo;
    char *s, *fmt0;
    va_list ap0;
#ifdef __c4_lp64__
    long w;
#endif
    fmt0 = fmt;
    ap0 = ap;
    while ((c = *fmt++)) {
        if (c != '%') { sink_put(k, c); continue; }
        left = 0; zero = 0; plus = 0; space = 0; alt = 0; width = 0; prec = -1;
        if ((pos = *fmt > '0' && *fmt <= '9' ? pos_at(fmt, &n) : 0)) fmt = fmt + n;
        while (1) {
            c = *fmt;
            if (c == '-') left = 1;
            else if (c == '0') zero = 1;
            else if (c == '+') plus = 1;
            else if (c == ' ') space = 1;
            else if (c == '#') alt = 1;
            else break;
            ++fmt;
        }
        if (*fmt == '*') {
            ++fmt;
            if (pos && (v = pos_at(fmt, &n))) { width = *pos_arg(fmt0, ap0, v); fmt = fmt + n; }
            else width = va_arg(ap, int);
            if (width < 0) { left = 1; width = -width; } }
        else while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt - '0'); ++fmt; }
        if (*fmt == '.') {
            ++fmt;
            prec = 0;
            if (*fmt == '*') {
                ++fmt;
                if (pos && (v = pos_at(fmt, &n))) { prec = *pos_arg(fmt0, ap0, v); fmt = fmt + n; }
                else prec = va_arg(ap, int);
                if (prec < 0) prec = -1;
            }
            else while (*fmt >= '0' && *fmt <= '9') { prec = prec * 10 + (*fmt - '0'); ++fmt; }
        }
        // every length is one word on this machine, but a long long (ll,
        // q) on a 32-bit one: two words, the high one first, as c4lc
        // pushes it (c4lc-design 14.7)
        ll = 0;
        while (*fmt == 'h' || *fmt == 'l' || *fmt == 'z' || *fmt == 'j' || *fmt == 't' || *fmt == 'L' || *fmt == 'q') {
#ifdef __c4_lp64__
            // LP64 (plan-lp64): ll is 1 for any length but h and hh, the
            // word's conversion; without one, an int's, the word's low 32 bits
            if (*fmt != 'h') ll = 1;
#else
            // ll, q, and j (an intmax_t is a long long): two words at 32 bits
            if (*fmt == 'q' || *fmt == 'j' || (*fmt == 'l' && fmt[1] == 'l')) ll = sizeof(int) == 4;
#endif
            ++fmt;
        }
        c = *fmt++;
        if (pos) ap = pos_arg(fmt0, ap0, pos);
#ifdef __c4_lp64__
        if (c == 'd' || c == 'i' || c == 'u' || c == 'x' || c == 'X' || c == 'o') {
            w = va_arg(ap, long);
            if (!ll) w = (c == 'd' || c == 'i') ? (long)(int)w : (long)(unsigned int)w;
            n = 0;
            if ((c == 'd' || c == 'i') && w < 0) { n = 1; w = 0 - w; }
            hi = (unsigned int)(w >> 32);
            lo = (unsigned int)w;
            if (c == 'd' || c == 'i') fmt_int(k, hi, lo, n, 10, 0, left, zero, plus, space, 0, width, prec);
            else if (c == 'u') fmt_int(k, hi, lo, 0, 10, 0, left, zero, 0, 0, 0, width, prec);
            else if (c == 'o') fmt_int(k, hi, lo, 0, 8, 0, left, zero, 0, 0, alt, width, prec);
            else fmt_int(k, hi, lo, 0, 16, c == 'X', left, zero, 0, 0, alt, width, prec);
            continue;
        }
        if (c == 'p') {
            w = va_arg(ap, long);
            if (w) fmt_int(k, (unsigned int)(w >> 32), (unsigned int)w, 0, 16, 0, left, zero, 0, 0, 1, width, prec);
            else {
                s = "(nil)";
                if (!left) sink_pad(k, ' ', width - 5);
                while (*s) { sink_put(k, *s); ++s; }
                if (left) sink_pad(k, ' ', width - 5);
            }
            continue;
        }
        if (c == 'n') {
            if (ll) *va_arg(ap, long *) = k->n;
            else *va_arg(ap, int *) = k->n;
            continue;
        }
        if (c == 'f' || c == 'e' || c == 'g' || c == 'E' || c == 'G' || c == 'F') {
            // a double: its word's bits
            w = va_arg(ap, long);
            fmt_fp(k, (unsigned int)(w >> 32), (unsigned int)w, c, left, zero, plus, space, alt, width, prec);
            continue;
        }
#endif
        hi = 0;
        if (ll && (c == 'd' || c == 'i' || c == 'u' || c == 'x' || c == 'X' || c == 'o')) hi = va_arg(ap, unsigned int);
        // a 64-bit machine's word, which every length is there: its two
        // halves (unsigned int is 32 bits at both word sizes), the
        // magnitude of a negative %d
        if (sizeof(int) == 8 && (c == 'd' || c == 'i' || c == 'u' || c == 'x' || c == 'X' || c == 'o')) {
            v = va_arg(ap, int);
            n = 0;
            if ((c == 'd' || c == 'i') && v < 0) { n = 1; v = 0 - v; }
            hi = (v >> 16 >> 16) & 0xFFFFFFFFL;
            lo = v & 0xFFFFFFFFL;
            if (c == 'd' || c == 'i') fmt_int(k, hi, lo, n, 10, 0, left, zero, plus, space, 0, width, prec);
            else if (c == 'u') fmt_int(k, hi, lo, 0, 10, 0, left, zero, 0, 0, 0, width, prec);
            else if (c == 'o') fmt_int(k, hi, lo, 0, 8, 0, left, zero, 0, 0, alt, width, prec);
            else fmt_int(k, hi, lo, 0, 16, c == 'X', left, zero, 0, 0, alt, width, prec);
            continue;
        }
        if (c == 'd' || c == 'i') {
            v = va_arg(ap, int);
            if (ll) {
                lo = v;
                if ((int)hi < 0) { hi = ~hi; lo = -lo; if (lo == 0) ++hi; fmt_int(k, hi, lo, 1, 10, 0, left, zero, plus, space, 0, width, prec); }
                else fmt_int(k, hi, lo, 0, 10, 0, left, zero, plus, space, 0, width, prec);
            }
            else if (v < 0) fmt_int(k, 0, -(unsigned int)v, 1, 10, 0, left, zero, plus, space, 0, width, prec);
            else fmt_int(k, 0, v, 0, 10, 0, left, zero, plus, space, 0, width, prec);
        } else if (c == 'u') fmt_int(k, hi, va_arg(ap, unsigned int), 0, 10, 0, left, zero, 0, 0, 0, width, prec);
        else if (c == 'x' || c == 'X') fmt_int(k, hi, va_arg(ap, unsigned int), 0, 16, c == 'X', left, zero, 0, 0, alt, width, prec);
        else if (c == 'o') fmt_int(k, hi, va_arg(ap, unsigned int), 0, 8, 0, left, zero, 0, 0, alt, width, prec);
        else if (c == 'p') {
            // glibc's: %#x of the pointer, or (nil) -- what c4m's PRTF prints
            v = va_arg(ap, int);
            if (v) fmt_int(k, 0, v, 0, 16, 0, left, zero, 0, 0, 1, width, prec);
            else {
                s = "(nil)";
                if (!left) sink_pad(k, ' ', width - 5);
                while (*s) { sink_put(k, *s); ++s; }
                if (left) sink_pad(k, ' ', width - 5);
            }
        }
        else if (c == 'c') {
            v = va_arg(ap, int);
            if (!left) sink_pad(k, ' ', width - 1);
            sink_put(k, v);
            if (left) sink_pad(k, ' ', width - 1);
        } else if (c == 's') {
            s = va_arg(ap, char *);
            if (!s) s = "(null)";
            n = prec >= 0 ? strnlen(s, prec) : strlen(s);
            if (!left) sink_pad(k, ' ', width - n);
            v = 0;
            while (v < n) { sink_put(k, s[v]); ++v; }
            if (left) sink_pad(k, ' ', width - n);
        } else if (c == 'n') *va_arg(ap, int *) = k->n;
        else if (c == '%') sink_put(k, '%');
        else if (c == 'f' || c == 'e' || c == 'g' || c == 'E' || c == 'G' || c == 'F') {
            // a double: two words on a 32-bit machine, the high one first
            if (sizeof(int) == 4) { hi = va_arg(ap, unsigned int); lo = va_arg(ap, unsigned int); }
            else { v = va_arg(ap, int); hi = (unsigned int)(v >> 32); lo = (unsigned int)v; }
            fmt_fp(k, hi, lo, c, left, zero, plus, space, alt, width, prec);
        }
        else if (c == 0) { --fmt; break; }
        else { sink_put(k, '%'); sink_put(k, c); }
    }
    return k->n;
}

static int vfprintf__u(FILE *f, char *fmt, va_list ap) {
    struct sink k;
    k.f = f; k.s = 0; k.cap = 0; k.n = 0;
    fmt_core(&k, fmt, ap);
    return ferror(f) ? -1 : k.n;
}

int vsnprintf(char *s, int n, char *fmt, va_list ap) {
    struct sink k;
    k.f = 0; k.s = s; k.cap = n; k.n = 0;
    fmt_core(&k, fmt, ap);
    if (n > 0) s[k.n < n - 1 ? k.n : n - 1] = 0;
    return k.n;
}

int vsprintf(char *s, char *fmt, va_list ap) { return vsnprintf(s, INT_MAX, fmt, ap); }
int vprintf(char *fmt, va_list ap) { return vfprintf(stdout, fmt, ap); }

int printf(char *fmt, ...) {
    va_list ap;
    va_list walk;
    int n;
    va_start(ap, fmt);
    walk = ap;
    n = vfprintf(stdout, fmt, walk);
    va_end(ap);
    return n;
}

int fprintf(FILE *f, char *fmt, ...) {
    va_list ap;
    va_list walk;
    int n;
    va_start(ap, fmt);
    walk = ap;
    n = vfprintf(f, fmt, walk);
    va_end(ap);
    return n;
}

int sprintf(char *s, char *fmt, ...) {
    va_list ap;
    va_list walk;
    int n;
    va_start(ap, fmt);
    walk = ap;
    n = vsnprintf(s, INT_MAX, fmt, walk);
    va_end(ap);
    return n;
}

// a new block holding what FMT makes: its length, or -1
int vasprintf(char **out, char *fmt, va_list ap) {
    char one[4];
    int n;
    n = vsnprintf(one, 1, fmt, ap);
    if (n < 0 || !(*out = malloc(n + 1))) { *out = 0; return -1; }
    return vsnprintf(*out, n + 1, fmt, ap);
}

int asprintf(char **out, char *fmt, ...) {
    va_list ap;
    va_list walk;
    int n;
    va_start(ap, fmt);
    walk = ap;
    n = vasprintf(out, fmt, walk);
    va_end(ap);
    return n;
}

int snprintf(char *s, int cap, char *fmt, ...) {
    va_list ap;
    va_list walk;
    int n;
    va_start(ap, fmt);
    walk = ap;
    n = vsnprintf(s, cap, fmt, walk);
    va_end(ap);
    return n;
}

int dprintf(int fd, char *fmt, ...) {
    va_list ap;
    va_list walk;
    char buf[512];
    int n;
    va_start(ap, fmt);
    walk = ap;
    n = vsnprintf(buf, 512, fmt, walk);
    va_end(ap);
    write(fd, buf, n < 511 ? n : 511);
    return n;
}

void perror(char *s) {
    if (s && *s) fprintf(stderr, "%s: %s\n", s, strerror(errno));
    else fprintf(stderr, "%s\n", strerror(errno));
}

// ---- the FILE calls, each under its FILE's lock (threads, above) ----

// fflush of a FILE being read (POSIX 2008, as glibc does): the descriptor
// goes back to where the reader is, and what was read ahead goes, so that
// a child given the descriptor reads on from there (m4's syscmd, gnulib's
// fflush and freadseek). A pipe or a terminal, which can't go back
// (ESPIPE), keeps what was read ahead
static int fflush_in(FILE *f) {
    int ahead;
    if ((f->flags & __F_DIRTY) || !(f->flags & __F_READ)) return 0;
    ahead = f->len - f->pos + (f->ungot >= 0);
    if (ahead <= 0) return 0;
    if (lseek(f->fd, -ahead, SEEK_CUR) < 0) return errno == ESPIPE ? 0 : EOF;
    f->pos = 0;
    f->len = 0;
    f->ungot = -1;
    return 0;
}

int fflush(FILE *f) {
    int r;
    if (!f) return flush_all();        // every FILE: each locked in its own call
    stdio_lock(f);
    r = fflush__u(f);
    if (r == 0) r = fflush_in(f);
    stdio_unlock(f);
    return r;
}

// ---- stdio_ext.h: a look into a FILE (glibc's, Solaris's and musl's) ----
//
// gnulib's closeout, fpending, freading, fpurge, fseterr, freadahead,
// freadptr and freadseek call these when the libc has them. Without them
// gnulib reaches into the FILE of each libc it knows, and on this one stops
// at "#error Please port gnulib ... to your platform" (m4, bison, flex).
// Unlocked, as glibc's are
size_t __fpending(FILE *f) { return (f->flags & __F_DIRTY) ? f->pos : 0; }   // bytes written, not yet out
size_t __fbufsize(FILE *f) { return f->buf ? BUFSIZ : 0; }
int __freadable(FILE *f) { return (f->flags & __F_READ) != 0; }
int __fwritable(FILE *f) { return (f->flags & __F_WRITE) != 0; }
// opened only to read, or read from last
int __freading(FILE *f) {
    if (!(f->flags & __F_READ)) return 0;
    if (!(f->flags & __F_WRITE)) return 1;
    return !(f->flags & __F_DIRTY) && (f->len > 0 || f->ungot >= 0 || (f->flags & __F_EOF));
}
// opened only to write, or written to last
int __fwriting(FILE *f) {
    if (!(f->flags & __F_WRITE)) return 0;
    return !(f->flags & __F_READ) || (f->flags & __F_DIRTY) != 0;
}
int __flbf(FILE *f) { return (f->flags & __F_LINE) != 0; }
// what is buffered, either way, thrown away
void __fpurge(FILE *f) {
    f->pos = 0;
    f->len = 0;
    f->ungot = -1;
    f->flags = f->flags & ~(__F_DIRTY | __F_EOF);
}
int fpurge(FILE *f) { __fpurge(f); return 0; }     // the BSDs' name
void __fseterr(FILE *f) { f->flags = f->flags | __F_ERR; }
void _flushlbf() { fflush(stdout); }               // the line-buffered FILEs: stdout's the one
int __fsetlocking(FILE *f, int type) { return 1; } // FSETLOCKING_INTERNAL, whatever is asked
// musl's: bytes read ahead and not yet taken; where they are, and taking some
size_t __freadahead(FILE *f) {
    if (f->flags & __F_DIRTY) return 0;
    return f->len - f->pos + (f->ungot >= 0);
}
char *__freadptr(FILE *f, size_t *sizep) {
    if ((f->flags & __F_DIRTY) || f->ungot >= 0 || f->pos >= f->len) return 0;
    *sizep = f->len - f->pos;
    return f->buf + f->pos;
}
void __freadptrinc(FILE *f, size_t inc) { f->pos = f->pos + inc; }

int fputc(int c, FILE *f) {
    int r;
    stdio_lock(f);
    r = fputc__u(c, f);
    stdio_unlock(f);
    return r;
}

int fputs(char *s, FILE *f) {
    int r;
    stdio_lock(f);
    r = fputs__u(s, f);
    stdio_unlock(f);
    return r;
}

int puts(char *s) {
    int r;
    stdio_lock(stdout);
    r = puts__u(s);
    stdio_unlock(stdout);
    return r;
}

int fwrite(char *p, int size, int n, FILE *f) {
    int r;
    stdio_lock(f);
    r = fwrite__u(p, size, n, f);
    stdio_unlock(f);
    return r;
}

int fgetc(FILE *f) {
    int r;
    stdio_lock(f);
    r = fgetc__u(f);
    stdio_unlock(f);
    return r;
}

int ungetc(int c, FILE *f) {
    int r;
    stdio_lock(f);
    r = ungetc__u(c, f);
    stdio_unlock(f);
    return r;
}

char *fgets(char *s, int n, FILE *f) {
    char *r;
    stdio_lock(f);
    r = fgets__u(s, n, f);
    stdio_unlock(f);
    return r;
}

int getdelim(char **line, int *cap, int delim, FILE *f) {
    int r;
    stdio_lock(f);
    r = getdelim__u(line, cap, delim, f);
    stdio_unlock(f);
    return r;
}
int getline(char **line, int *cap, FILE *f) { return getdelim(line, cap, 10, f); }

int fread(char *p, int size, int n, FILE *f) {
    int r;
    stdio_lock(f);
    r = fread__u(p, size, n, f);
    stdio_unlock(f);
    return r;
}

long ftell(FILE *f) {
    off_t r;
    stdio_lock(f);
    r = ftell__u(f);
    stdio_unlock(f);
    if (r > 0x7FFFFFFF && sizeof(long) == 4) { errno = EOVERFLOW; return -1; }
    return (long)r;
}

int fseek(FILE *f, long off, int whence) {
    int r;
    stdio_lock(f);
    r = fseek__u(f, off, whence);
    stdio_unlock(f);
    return r;
}
// the same with an off_t: 64 bits at either word (plan-2gb A4)
off_t ftello(FILE *f) {
    off_t r;
    stdio_lock(f);
    r = ftell__u(f);
    stdio_unlock(f);
    return r;
}
int fseeko(FILE *f, off_t off, int whence) {
    int r;
    stdio_lock(f);
    r = fseek__u(f, off, whence);
    stdio_unlock(f);
    return r;
}

// fgetpos and fsetpos: ftello's and fseeko's place, as an fpos_t (flex's
// tables writer goes back to a header's size by them)
int fgetpos(FILE *f, fpos_t *pos) {
    off_t at;
    if ((at = ftello(f)) < 0) return -1;
    pos->__pos = at;
    return 0;
}
int fsetpos(FILE *f, fpos_t *pos) { return fseeko(f, pos->__pos, SEEK_SET); }

void rewind(FILE *f) {
    stdio_lock(f);
    rewind__u(f);
    stdio_unlock(f);
}

int vfscanf(FILE *f, char *fmt, va_list ap) {
    int r;
    stdio_lock(f);
    r = vfscanf__u(f, fmt, ap);
    stdio_unlock(f);
    return r;
}

int setvbuf(FILE *f, char *buf, int mode, int size) {
    int r;
    stdio_lock(f);
    r = setvbuf__u(f, buf, mode, size);
    stdio_unlock(f);
    return r;
}

void setbuf(FILE *f, char *buf) {
    setvbuf(f, buf, buf ? _IOFBF : _IONBF, BUFSIZ);
}

int fclose(FILE *f) {
    int r;
    if (!f) return EOF;
    stdio_lock(f);
    r = fclose__u(f);
    // a FILE of fopen's is gone, and its lock with it
    if (f == stdin || f == stdout || f == stderr) stdio_unlock(f);
    return r;
}

int vfprintf(FILE *f, char *fmt, va_list ap) {
    int r;
    stdio_lock(f);
    r = vfprintf__u(f, fmt, ap);
    stdio_unlock(f);
    return r;
}
