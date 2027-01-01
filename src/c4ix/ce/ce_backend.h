// ce_backend.h -- the code engine's store as cedb sees it (docs/codeengine.md,
// "The backend interface"): a build's tables, each record a row of u32
// fields with its position as its id, each table in a fixed order. cedb's
// requests -- filters, sorts, pages, searches, decoding -- are written once
// above this, so another database is one more file beside ce_ces1.c that
// fills in a struct ce_be, and test-ce-db runs against it (cedb -b NAME).

#ifdef CE_HOST
#include "ce-host.h"          // built on a host to work on it (tools/ce/cedb-host.sh)
#else
#include "c4ix_user.h"
#endif

// the tables, and each one's fields in order (CES1's files, ces1.mjs's TABLES)
enum { CE_IMAGES, CE_FILES, CE_IMGFILES, CE_FUNCS, CE_SYMS, CE_ROWS, CE_REFS, CE_PATCHES, CE_LOCALS,
       CE_ROWSLINE, CE_REFSTO, CE_NAMES, CE_NTABLES };
enum { IM_ID, IM_PATH, IM_SIZE, IM_CRC, IM_BITS, IM_CODE, IM_DATA, IM_MEMSZ, IM_ENTRY, IM_FUNC0, IM_NFUNC,
       IM_ROW0, IM_NROW, IM_SYM0, IM_NSYM, IM_REF0, IM_NREF, IM_PATCH0, IM_NPATCH, IM_NFILES, IM_N };
enum { FI_ID, FI_PATH, FI_SIZE, FI_CRC, FI_FLAGS, FI_TEXT, FI_TEXTLEN, FI_LINE0, FI_NLINES, FI_N };
enum { IF_IMAGE, IF_FILE, IF_N };
enum { FN_ID, FN_IMAGE, FN_START, FN_WORDS, FN_NAME, FN_FILE, FN_LINE, FN_ENDLINE, FN_FLAGS, FN_NTH, FN_N };
enum { SY_ID, SY_IMAGE, SY_NAME, SY_CLS, SY_ATTRS, SY_TYPE, SY_VALUE, SY_VALUEHI, SY_N };
enum { RW_IMAGE, RW_OFF, RW_FILE, RW_LINE, RW_N };
enum { RF_IMAGE, RF_FROM, RF_FROMSYM, RF_AT, RF_KIND, RF_TARGET, RF_DELTA, RF_N };
enum { PT_IMAGE, PT_ADDR, PT_TYPE, PT_VAL, PT_N };
enum { NM_NAME, NM_WHAT, NM_N };
enum { CE_MAXFIELDS = 20 };
// refs' kinds, files' and functions' flags, names' kinds (docs/codeengine.md)
enum { R_CALL = 1, R_TAKEN = 2, R_GLOBAL = 3, R_STRING = 4, R_EXTERN = 5, R_DATA = 6, R_CODE = 7,
       R_DFUNC = 8, R_DDATA = 9, R_DEXTERN = 10,
       R_STUB = 11 };
enum { FF_TEXT = 1, FN_MADE = 1, NK_IMAGE = 1, NK_FILE = 2, NK_FUNC = 3, NK_GLOBAL = 4 };
// patch types (load-c4r.c): an operand that is a code address
enum { P_CODE = -1 };

// A field is read as the u32 it is stored as, sign-extended from 32 bits
// at either word size: NONE (0xffffffff) is -1 here, and two fields
// compare as u32s with ce_ucmp.
#define CE_NONE (0 - 1)

struct ce_be {
    char *name;
    // the store at DB: 0, or -1 with a line in ce_err
    int (*open)(char *db);
    // the live builds' ids, ascending, from the manifest read again: how many
    int (*builds)(int *ids, int max);
    // a build's build.txt ("key: value" lines) into BUF, NUL-ended: its length, or -1
    int (*info)(int build, char *buf, int max);
    // the build every call below reads: 0, or -1 (no such build, or it cannot be read; ce_err)
    int (*use)(int build);
    // a table's records
    int (*count)(int table);
    // record I's fields into OUT: 0, or -1
    int (*rec)(int table, int i, int *out);
    // string S (a name's or path's handle) into BUF, NUL-ended, at most MAX - 1 bytes: its length
    int (*str)(int s, char *buf, int max);
    // N bytes of the files' text from OFF, into BUF: how many
    int (*text)(int off, char *buf, int n);
    // a line's start (lines.idx)
    int (*line)(int i);
    // N bytes of image IMAGE from byte OFF, into BUF: how many
    int (*image)(int image, int off, char *buf, int n);
    void (*close)();
};

extern struct ce_be ce_ces1;
extern struct ce_be ce_pgx;               // cepg.c: PostgreSQL's (cedb -b pg)
extern char ce_err[256];
// cedb.c's: moved on whenever a backend finds a build changed under it (one
// dropped and loaded again with the same id), so that what cedb keeps
// between requests (CMP's sides) is worked out again
extern int ce_gen;

// cedb.c's: unsigned order of two fields as read
int ce_ucmp(int a, int b);

// c4rx.c: a function's code decoded, and its instructions as text
// (libjs/c4r.js's insnText). Instruction K: its offset, opcode, operand,
// and flags (X_ARG an operand, X_WORD a word that is not code); then what
// its operand names, from the store: the reference's kind, target and
// delta, or (kind 0) a label's target (X_LABEL), or nothing.
enum { X_ARG = 1, X_WORD = 2, X_LABEL = 4 };
struct c4rx {
    int n, cap;
    int *off, *op, *arg, *flag, *kind, *target, *delta;
    int *arghi;                           // a 64-bit image's operand's high 32 bits (its low are arg)
    int nlab; int *lab;                   // the labels' targets, ascending (L1, L2, ...)
    int fr[FN_N], im[IM_N];               // the function's and its image's records
    int W, dataoff;                       // the image's word in bytes, where its data starts in the file
};
int c4rx_decode(struct ce_be *be, int func, struct c4rx *x, int names);
// 0, or a backend's way to function FUNC's references (of image record IM),
// called before c4rx_decode reads them: cedb -b pg's one query, which puts
// them where its CE_REFS records come from. 0, or -1 (they cannot be read)
extern int (*c4rx_prep)(struct ce_be *be, int func, int *im);
void c4rx_free(struct c4rx *x);
int c4rx_text(struct ce_be *be, struct c4rx *x, int k, char *out, int max);
char *c4rx_opname(int op, char *out);
