// c4lc_cnull.c -- c4lc-design 14.54 (plan-perl P3): `c ? p : NULL` and
// `c ? p : 0` have p's type (C 6.5.15p6), as `c ? NULL : p` always had --
// perl's OpSIBLING(o), `(0 + (o)->op_moresib ? (o)->op_sibparent : NULL)`,
// is the first, and a member of it was "not a struct"; and *fp of a
// function pointer is fp (perl's `if (*tab->Pushed && ...)` was a "bad
// dereference"). Written out, without macros, as this test's c4lc runs no
// preprocessor. gcc's golden, the same at 32 and 64 bits.
struct op { struct op *sib; unsigned more : 1; unsigned type : 9; };
// (a pointer-returning one: under ILP64 an int-returning function pointer
// without float parameters is typed int, and *fp of it is still refused)
struct tab { char *(*Pushed)(char *); };
static char *same(char *s) { return s; }
int main() {
    struct op a, b;
    struct tab t;
    int c, arr[3], *ip;
    char *hi;
    a.sib = &b; a.more = 1; a.type = 7;
    b.sib = (void *)0; b.more = 0; b.type = 9;
    printf("sib %d %d\n", (0 + (&a)->more ? (&a)->sib : ((void *)0))->type,
        (0 + (&b)->more ? (&b)->sib : ((void *)0)) == (void *)0);
    c = 1;
    printf("cond %d %d\n", (c ? &a : (void *)0)->type, (c ? &b : 0)->type);
    arr[0] = 1; arr[1] = 2; arr[2] = 3;
    ip = arr;
    printf("scaled %d %d\n", *((c ? ip : 0) + 1), *((c ? ip : (void *)0) + 2));
    hi = "hi";
    t.Pushed = same;
    printf("fn %d %d\n", *t.Pushed != 0, *t.Pushed && (*t.Pushed)(hi) == hi);
    t.Pushed = 0;
    printf("null fn %d\n", *t.Pushed ? 1 : 0);
    return 0;
}
