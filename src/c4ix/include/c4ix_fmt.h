//
// printf's formatter, the one C4IX has. The kernel's kprintf and klog
// (console.c), its printf for a program behind protected mode (sys.c's
// sys_vprintf, c4m's PRTF trapped), and libc4ix's uprintf and ufprintf all
// format here: a program prints the same whichever of the two it reached,
// and the kernel's own lines follow the same rules. Until 2026-12-24 there
// were three copies, two of them line for line with the same bug (the
// review of 2026-12-17). test-c4ix-fmt holds a program's two paths to each
// other and to tests/fmt.txt.
//
// Code, not declarations: a file includes it once, having defined
//
//   static void fmt_put(int to, int c)     one character, out to TO
//   static int  fmt_slen(int to, char *s, int max)
//                                    %s's string's length, MAX at most, or
//                                    -1 where TO may not read it
//
// TO is the includer's: the console or a task's descriptor in the kernel,
// nothing in libc4ix.
//
// Flags '-' and '0' ('+', ' ' and '#' accepted and ignored), a width or
// '*', a precision or '.*', the length modifiers l, ll, h and z (every
// integer here is one word), and d i u x X c s p %. %u, %x and %p take the
// word unsigned, with no unsigned type. %p is glibc's, as c4m's PRTF prints
// it: %#x of the pointer, or (nil). An unrecognised conversion prints
// verbatim and CONSUMES NOTHING, so the arguments after it still land where
// they should. A width or a precision is FMT_WIDE at most. Under -mlp64
// (plan-lp64; libc4ix's LP64 copy) an int is 32 bits: a conversion without
// l or z takes its word's low 32, %d's signed, %u's and %x's not.

enum { FMT_WIDE = 4096 };

// N of C, out to TO; returns how many, none for N <= 0
static int fmt_pad(int to, int c, int n) {
    int k;
    k = 0;
    while (k < n) { fmt_put(to, c); ++k; }
    return k;
}

// a width's or a precision's digits at *PF, none past FE
static int fmt_wide(char **pf, char *fe) {
    char *f;
    int v;
    f = *pf;
    v = 0;
    while (f < fe && *f >= '0' && *f <= '9') { if (v < FMT_WIDE) v = v * 10 + (*f - '0'); ++f; }
    *pf = f;
    return v > FMT_WIDE ? FMT_WIDE : v;
}

// The digits of the word V, unsigned, in BASE 16 or 10, most significant
// first, into BUF (a 64-bit word's twenty decimal digits fit); returns how
// many. Hex masks off what the shift brings in at the top. A decimal word
// with its top bit set gives its last digit first: (v >> 1, top bit
// cleared) / 5 is its unsigned value / 10, which is positive, and
// v - q * 10 wraps back to the digit.
static int fmt_digits(char *buf, long v, int base) {
    char tmp[24];
    char *ds;
    int n, i; long q;

    ds = "0123456789abcdef";
    n = 0;
    if (!v) { tmp[0] = '0'; n = 1; }
    if (base == 16) {
        q = ~(15L << (sizeof(long) * 8 - 4));
        while (v) { tmp[n] = ds[v & 15]; ++n; v = (v >> 4) & q; }
    } else {
        if (v < 0) {
            q = ((v >> 1) & ~(1L << (sizeof(long) * 8 - 1))) / 5;
            tmp[n] = ds[v - q * 10]; ++n;
            v = q;
        }
        while (v) { tmp[n] = ds[v - (v / 10) * 10]; ++n; v = v / 10; }
    }
    i = 0;
    while (n) { --n; buf[i] = tmp[n]; ++i; }
    return i;
}

// FMT, up to FE, out to TO, its conversions taking ARGC words from ARGV in
// turn (0 past them); returns the characters written
static int fmt_format(int to, char *fmt, char *fe, long *argv, int argc) {
    char num[24];
    char *s;
    int n, c; long v; int used, width, prec, left, zero, len, neg, pre, i, base, lead;
#ifdef __c4_lp64__
    int lw;
#endif

    n = 0;
    used = 0;
    while (fmt < fe) {
        c = *fmt; ++fmt;
        if (c != '%') { fmt_put(to, c); ++n; continue; }
        if (fmt >= fe) { fmt_put(to, '%'); ++n; break; }

        // flags
        left = 0; zero = 0;
        while (fmt < fe) {
            c = *fmt;
            if (c == '-') left = 1;
            else if (c == '0') zero = 1;
            else if (c != '+' && c != ' ' && c != '#') break;
            ++fmt;
        }

        // a width, perhaps from an argument: a negative one means
        // left-justify, which is how C4KE's ps asks for it
        if (fmt < fe && *fmt == '*') {
            ++fmt;
            width = (used < argc) ? argv[used] : 0; ++used;
            if (width < 0) { left = 1; width = -width; }
            if (width < 0 || width > FMT_WIDE) width = FMT_WIDE;
        } else width = fmt_wide(&fmt, fe);

        // a precision: the fewest digits of a number, the most characters
        // of a string
        prec = -1;
        if (fmt < fe && *fmt == '.') {
            ++fmt;
            if (fmt < fe && *fmt == '*') {
                ++fmt;
                prec = (used < argc) ? argv[used] : 0; ++used;
                if (prec < 0) prec = -1;
                if (prec > FMT_WIDE) prec = FMT_WIDE;
            } else prec = fmt_wide(&fmt, fe);
        }

        // length modifiers: every integer here is one word
#ifdef __c4_lp64__
        lw = 0;
        while (fmt < fe && (*fmt == 'l' || *fmt == 'h' || *fmt == 'z')) { if (*fmt != 'h') lw = 1; ++fmt; }
#else
        while (fmt < fe && (*fmt == 'l' || *fmt == 'h' || *fmt == 'z')) ++fmt;
#endif

        if (fmt >= fe) { fmt_put(to, '%'); ++n; break; }
        c = *fmt; ++fmt;

        if (c == '%') {
            n = n + fmt_pad(to, ' ', left ? 0 : width - 1);
            fmt_put(to, '%'); ++n;
            n = n + fmt_pad(to, ' ', left ? width - 1 : 0);
            continue;
        }
        if (c != 'd' && c != 'i' && c != 'u' && c != 'x' && c != 'X'
            && c != 'c' && c != 's' && c != 'p') {
            fmt_put(to, '%'); fmt_put(to, c); n = n + 2;
            continue;
        }

        v = (used < argc) ? argv[used] : 0; ++used;
#ifdef __c4_lp64__
        if (!lw && c != 's' && c != 'p') v = (c == 'd' || c == 'i' || c == 'c') ? (long)(int)v : (long)(unsigned int)v;
#endif

        if (c == 'c') {
            n = n + fmt_pad(to, ' ', left ? 0 : width - 1);
            fmt_put(to, v); ++n;
            n = n + fmt_pad(to, ' ', left ? width - 1 : 0);
            continue;
        }

        // a null %p is a string, and its precision means nothing
        if (c == 's' || (c == 'p' && !v)) {
            s = (c == 's') ? (char *)v : "(nil)";
            if (!s) s = "(null)";
            if (c == 'p') prec = -1;
            // (the two strings here are anyone's to read)
            if (c == 'p' || !v) { len = 0; while (s[len] && (prec < 0 || len < prec)) ++len; }
            else if ((len = fmt_slen(to, s, prec < 0 ? 0x7fffffff : prec)) < 0) { s = "(efault)"; len = 8; }
            n = n + fmt_pad(to, ' ', left ? 0 : width - len);
            i = 0;
            while (i < len) { fmt_put(to, s[i]); ++i; }
            n = n + len;
            n = n + fmt_pad(to, ' ', left ? width - len : 0);
            continue;
        }

        // integers, and %p as %#x
        base = (c == 'x' || c == 'X' || c == 'p') ? 16 : 10;
        neg = 0;
        if ((c == 'd' || c == 'i') && v < 0) { neg = 1; v = -v; }
        pre = neg ? 1 : ((c == 'p') ? 2 : 0);    // the '-' or the 0x
        len = fmt_digits(num, v, base);
        if (c == 'X') {
            i = 0;
            while (i < len) {
                if (num[i] >= 'a' && num[i] <= 'f') num[i] = num[i] - 32;
                ++i;
            }
        }
        // an explicit precision is a least digit count, and it overrides
        // zero padding, as in C
        lead = prec > len ? prec - len : 0;
        if (prec >= 0) zero = 0;
        pre = pre + lead;
        i = len + pre;
        n = n + fmt_pad(to, ' ', (!left && !zero) ? width - i : 0);
        if (neg) { fmt_put(to, '-'); ++n; }
        if (c == 'p') { fmt_put(to, '0'); fmt_put(to, 'x'); n = n + 2; }
        n = n + fmt_pad(to, '0', (!left && zero) ? width - i : 0);
        n = n + fmt_pad(to, '0', lead);
        i = 0;
        while (i < len) { fmt_put(to, num[i]); ++i; }
        n = n + len;
        n = n + fmt_pad(to, ' ', left ? width - len - pre : 0);
    }
    return n;
}
