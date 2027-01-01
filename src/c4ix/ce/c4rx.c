// c4rx.c -- one function's code, decoded from its image in the store, and
// each instruction as text as libjs/c4r.js's insnText writes it (the
// static explorer's listing). Code is not stored decoded (docs/codeengine.md):
// the function's words are read from the image kept whole in the build, and
// decoded from the function's start as c4r.js's analyse decodes them, an
// operand cut off at the function's end a .word, the <filler> before the
// first code all .words.
//
// What an operand names comes from the store, not from the image again:
// the function's references (refs.rec, which the importer took from
// analyse), a branch's label from the patch on its operand (patch.rec),
// a string literal's text from the image's data. So the listing names
// what the store says, and test-ce-db checks that it is what c4r.js says.
//
// It works through the backend interface alone, so any backend's store
// decodes the same.

#include "ce_backend.h"
#include "ce_ops.h"

static int rd32(char *b) {
    int v;
    v = (b[0] & 255) | ((b[1] & 255) << 8) | ((b[2] & 255) << 16) | ((b[3] & 255) << 24);
    if (b[3] & 128) v = v | (-1 << 31);
    return v;
}

int (*c4rx_prep)(struct ce_be *be, int func, int *im);

static int hasop(int op) { return op < 0 || (op < CE_NOPS && ce_opmask[op] == '1'); }

// a word's high 32 bits: a 64-bit image's own, a 32-bit image's LO's sign
static int hiword(char *b, int W, int lo) { return W == 8 ? rd32(b + 4) : (lo < 0 ? -1 : 0); }
// instruction K's operand, the whole word (an IMM of a 64-bit constant)
static long long word64(struct c4rx *x, int k) {
    long long lo;
    lo = x->arg[k];
    if (lo < 0) lo = lo + (long long)65536 * 65536;
    return (long long)x->arghi[k] * 65536 * 65536 + lo;
}

// a signed number as text; its end
static char *sdec(char *o, long long v) {
    char d[24];
    int n;
    long long x;
    x = v;
    n = 0;
    // a negative's digits from it as it is: -2^63 has no positive
    if (x < 0) {
        *o++ = '-';
        d[n++] = '0' - (int)(x % 10); x = x / 10;
        while (x) { d[n++] = '0' - (int)(x % 10); x = x / 10; }
    } else {
        d[n++] = '0' + (int)(x % 10); x = x / 10;
        while (x) { d[n++] = '0' + (int)(x % 10); x = x / 10; }
    }
    while (n) *o++ = d[--n];
    *o = 0;
    return o;
}
// a field as the u32 it is, in hex as c4r.js's hex() ("0x1f"); its end
static char *uhex(char *o, int v) {
    char *hx;
    int k, d, any;
    hx = "0123456789abcdef";
    *o++ = '0'; *o++ = 'x';
    any = 0;
    k = 7;
    while (k >= 0) {
        d = (v >> (4 * k)) & 15;
        if (d || any || k == 0) { *o++ = hx[d]; any = 1; }
        --k;
    }
    *o = 0;
    return o;
}

char *c4rx_opname(int op, char *out) {
    int k;
    if (op >= 0 && op < CE_NOPS) {
        memcpy(out, ce_opnames + op * 5, 4);
        out[4] = 0;
        k = 3;
        while (k >= 0 && out[k] == ' ') { out[k] = 0; --k; }
    } else { out[0] = '?'; sdec(out + 1, op); }
    return out;
}

// the first record in LO..HI-1 of TABLE whose FIELD is not below KEY (as
// u32s), the table sorted by it there
static int lower(struct ce_be *be, int table, int lo, int hi, int field, int key) {
    int m, r[CE_MAXFIELDS];
    while (lo < hi) {
        m = lo + (hi - lo) / 2;
        be->rec(table, m, r);
        if (ce_ucmp(r[field], key) < 0) lo = m + 1; else hi = m;
    }
    return lo;
}

void c4rx_free(struct c4rx *x) {
    if (x->cap) {
        free((char *)x->off); free((char *)x->op); free((char *)x->arg); free((char *)x->flag);
        free((char *)x->kind); free((char *)x->target); free((char *)x->delta); free((char *)x->lab); free((char *)x->arghi);
    }
    x->cap = 0; x->n = 0; x->nlab = 0;
}

static int *ints(int n) { return (int *)malloc((n + 1) * sizeof(int)); }

// Function FUNC decoded into X (c4rx_free it after); with NAMES, what each
// operand names too. 0, or -1 (no such function, or its code cannot be read).
int c4rx_decode(struct ce_be *be, int func, struct c4rx *x, int names) {
    int W, start, end, i, k, op, filler, lo, hi, j, t;
    int r[CE_MAXFIELDS];
    char *buf, nm[16];
    x->cap = 0; x->n = 0; x->nlab = 0;
    if (be->rec(CE_FUNCS, func, x->fr) < 0 || be->rec(CE_IMAGES, x->fr[FN_IMAGE], x->im) < 0) return -1;
    W = x->im[IM_BITS] / 8;
    x->W = W;
    // after "C4R", the version and the word size: MEMSZ (8 bytes at either
    // size), seven words of lengths, and the code segment's 'C'
    x->dataoff = 13 + 8 * W + x->im[IM_CODE] * W + W;
    start = x->fr[FN_START];
    end = start + x->fr[FN_WORDS];
    if (start < 0 || end > x->im[IM_CODE] || end < start) return -1;
    buf = (char *)malloc((end - start) * W + 8);
    if (!buf) return -1;
    if (be->image(x->fr[FN_IMAGE], 13 + 8 * W + start * W, buf, (end - start) * W) != (end - start) * W) { free(buf); return -1; }
    k = end - start;
    x->cap = k;
    x->off = ints(k); x->op = ints(k); x->arg = ints(k); x->flag = ints(k);
    x->kind = ints(k); x->target = ints(k); x->delta = ints(k); x->lab = ints(k); x->arghi = ints(k);
    be->str(x->fr[FN_NAME], nm, 16);
    filler = (x->fr[FN_FLAGS] & FN_MADE) && start == 0 && !ustrcmp(nm, "<filler>");
    i = start;
    while (i < end) {
        // an opcode is a word's low 32 bits; an operand is the whole word
        // (c4r.js keeps 32 bits of it, so it shows a 64-bit constant wrong)
        op = rd32(buf + (i - start) * W);
        k = x->n;
        x->off[k] = i; x->op[k] = op; x->arg[k] = 0; x->arghi[k] = 0; x->flag[k] = 0;
        x->kind[k] = 0; x->target[k] = 0; x->delta[k] = 0;
        ++x->n;
        if (filler) { x->flag[k] = X_ARG | X_WORD; x->arg[k] = op; x->arghi[k] = hiword(buf + (i - start) * W, W, op); ++i; continue; }
        if (!hasop(op)) { ++i; continue; }
        if (i + 1 >= end) { x->flag[k] = X_ARG | X_WORD; x->arg[k] = op; x->arghi[k] = hiword(buf + (i - start) * W, W, op); break; }
        x->arg[k] = rd32(buf + (i + 1 - start) * W);
        x->arghi[k] = hiword(buf + (i + 1 - start) * W, W, x->arg[k]);
        x->flag[k] = X_ARG;
        i = i + 2;
    }
    free(buf);
    if (!names || filler) return 0;
    if (c4rx_prep && c4rx_prep(be, func, x->im) < 0) return -1;

    // the function's references, in the order of the instructions they are on
    lo = lower(be, CE_REFS, x->im[IM_REF0], x->im[IM_REF0] + x->im[IM_NREF], RF_FROM, func);
    hi = x->im[IM_REF0] + x->im[IM_NREF];
    j = 0;
    while (lo < hi) {
        be->rec(CE_REFS, lo, r);
        if (r[RF_FROM] != func) break;
        while (j < x->n && x->off[j] < r[RF_AT]) ++j;
        if (j < x->n && x->off[j] == r[RF_AT]) { x->kind[j] = r[RF_KIND]; x->target[j] = r[RF_TARGET]; x->delta[j] = r[RF_DELTA]; }
        ++lo;
    }
    // a branch with no reference goes to a label in its own function: the
    // code address its operand is patched with
    k = 0;
    while (k < x->n) {
        op = x->op[k];
        if (x->flag[k] == X_ARG && !x->kind[k] && (op == CE_OP_JMP || op == CE_OP_BZ || op == CE_OP_BNZ)) {
            lo = lower(be, CE_PATCHES, x->im[IM_PATCH0], x->im[IM_PATCH0] + x->im[IM_NPATCH], PT_ADDR, x->off[k] + 1);
            hi = x->im[IM_PATCH0] + x->im[IM_NPATCH];
            while (lo < hi) {
                be->rec(CE_PATCHES, lo, r);
                if (r[PT_ADDR] != x->off[k] + 1) break;
                if (r[PT_TYPE] == P_CODE) { x->flag[k] = X_ARG | X_LABEL; x->target[k] = r[PT_VAL]; }
                ++lo;
            }
            if (x->flag[k] & X_LABEL) {
                // into the labels, ascending, each once
                t = x->target[k];
                j = 0;
                while (j < x->nlab && x->lab[j] < t) ++j;
                if (j == x->nlab || x->lab[j] != t) {
                    i = x->nlab;
                    while (i > j) { x->lab[i] = x->lab[i - 1]; --i; }
                    x->lab[j] = t;
                    ++x->nlab;
                }
            }
        }
        ++k;
    }
    return 0;
}

// the NUL-ended printable string at data offset OFF of the function's
// image, as c4r.js's cString finds it and JSON.stringify writes it; the end
static char *cstring(struct ce_be *be, struct c4rx *x, int off, char *o, char *lim) {
    char b[204];
    int n, k, c;
    n = x->im[IM_DATA] - off;
    if (n > 201) n = 201;
    if (off < 0 || n <= 0) n = 0;
    else n = be->image(x->fr[FN_IMAGE], x->dataoff + off, b, n);
    *o++ = '"';
    k = 0;
    while (k < n && o + 8 < lim) {
        c = b[k] & 255;
        if (c == 0) break;
        if (c == '"' || c == '\\') { *o++ = '\\'; *o++ = c; }
        else if (c == 9) { *o++ = '\\'; *o++ = 't'; }
        else if (c == 10) { *o++ = '\\'; *o++ = 'n'; }
        else if (c == 13) { *o++ = '\\'; *o++ = 'r'; }
        else if (c < 32) { *o++ = '\\'; *o++ = 'u'; *o++ = '0'; *o++ = '0'; *o++ = "0123456789abcdef"[c >> 4]; *o++ = "0123456789abcdef"[c & 15]; }
        else *o++ = c;
        ++k;
        if (k >= 200) { *o++ = '.'; *o++ = '.'; *o++ = '.'; break; }
    }
    *o++ = '"';
    *o = 0;
    return o;
}

static char *cat(char *o, char *s, char *lim) { while (*s && o < lim) *o++ = *s++; *o = 0; return o; }

// a function's or a symbol's name, or a string's, by its record
static char *name(struct ce_be *be, int table, int id, char *o, char *lim) {
    int r[CE_MAXFIELDS], s, n;
    if (table >= 0) { if (be->rec(table, id, r) < 0) return o; s = r[table == CE_FUNCS ? FN_NAME : SY_NAME]; }
    else s = id;
    n = be->str(s, o, lim - o);
    return o + n;
}

// instruction K of X as text, as insnText writes it ("IMM  &main",
// "JSR  printf", "BZ   L2"), into OUT: its length
int c4rx_text(struct ce_be *be, struct c4rx *x, int k, char *out, int max) {
    char *o, *lim, nm[16];
    int op, f, kind, t, d, j;
    o = out;
    lim = out + max - 1;
    op = x->op[k]; f = x->flag[k]; kind = x->kind[k]; t = x->target[k]; d = x->delta[k];
    if (f & X_WORD) { o = cat(o, ".word ", lim); o = sdec(o, word64(x, k)); return o - out; }
    o = cat(o, c4rx_opname(op, nm), lim);
    if (!(f & X_ARG)) return o - out;
    while (o - out < 5) *o++ = ' ';
    *o = 0;
    if (kind == R_CALL) o = name(be, CE_FUNCS, t, o, lim);
    else if (kind == R_TAKEN) { o = cat(o, "&", lim); o = name(be, CE_FUNCS, t, o, lim); }
    else if (kind == R_CODE) {
        if (t == CE_NONE) o = uhex(o, d);
        else { o = name(be, CE_FUNCS, t, o, lim); o = cat(o, "+", lim); o = sdec(o, d); }
    } else if (kind == R_GLOBAL) {
        o = cat(o, op == CE_OP_JSRI ? "*" : "&", lim);
        o = name(be, CE_SYMS, t, o, lim);
        if (d) { o = cat(o, "+", lim); o = sdec(o, d); }
    } else if (kind == R_STRING) o = cstring(be, x, t, o, lim);
    else if (kind == R_DATA) { o = cat(o, "data+", lim); o = sdec(o, t); }
    else if (kind == R_EXTERN) {
        o = name(be, -1, t, o, lim);
        if (d) { o = cat(o, "+", lim); o = sdec(o, d); }
    } else if (f & X_LABEL) {
        j = 0;
        while (j < x->nlab && x->lab[j] != t) ++j;
        if (j < x->nlab) { o = cat(o, "L", lim); o = sdec(o, j + 1); }
        else o = uhex(o, t);
    } else if (op == CE_OP_LEA || op == CE_OP_LDL || op == CE_OP_STL || op == CE_OP_PSHL || op == CE_OP_LEAP || op == CE_OP_JSRS) {
        o = cat(o, x->arg[k] >= 0 ? "[bp+" : "[bp", lim);
        o = sdec(o, x->arg[k]);
        o = cat(o, "]", lim);
    } else o = sdec(o, word64(x, k));
    return o - out;
}
