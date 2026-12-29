// c4lc_lp64.c -- c4lc -mlp64's storage (plan-lp64 L2a, c4lc-design 14.45):
// on a 64-bit target int, unsigned, int32_t and float take 4 bytes in
// memory, long and pointers 8, and every function pointer is a pointer.
// Sizes, offsets, the bytes of a struct, strides, loads that extend and
// stores that leave their neighbours alone, initialized data, bit-fields,
// wide strings and calls through function-pointer tables. Two goldens:
// gcc -m64's (c4lc-lp64-64.txt, c4lc -mlp64 at 64 bits) and gcc -m32's
// (c4lc-lp64-32.txt, the 32-bit target, where -mlp64 changes nothing).
// No value here overflows 32 bits: int arithmetic itself is L2b's.
typedef void (*vfn)(void);
typedef int (*ifn)(int);
struct a { char c; int i; long l; unsigned u; float f; vfn fp; ifn ip; short s; };
struct b { int x[3]; char c; };
struct bf { unsigned a : 3; unsigned b : 5; int c : 20; char d; };
struct ui { unsigned u; int i; };
struct ops { ifn twice; ifn neg; };

int calls;
void hit(void) { calls = calls + 1; }
int twice(int x) { return 2 * x; }
int neg(int x) { return 0 - x; }

int gi[5] = { 1, -2, 3, -4, 5 };
unsigned gu[3] = { 4000000000u, 7, 65536 };
struct ui gs[2] = { { 4000000000u, -5 }, { 6, -7 } };
struct ops gops = { twice, neg };
ifn gtab[3] = { twice, neg, twice };
int *wp;

#define OFF(T, m) ((long)&((T *)0)->m)

void bytes(char *what, char *p, int n) {
    int k;
    printf("%s", what);
    for (k = 0; k < n; k++) printf(" %d", p[k] & 255);
    printf("\n");
}

int main() {
    struct a sa; struct b sb; struct bf f; char buf[16]; int x; int *px;
    unsigned u; long l; int i; int k; struct ops *po; float fl[3];
    printf("sizes %d %d %d %d %d %d\n", (int)sizeof(int), (int)sizeof(unsigned), (int)sizeof(long),
        (int)sizeof(float), (int)sizeof(vfn), (int)sizeof(char *));
    printf("structs %d %d %d %d %d\n", (int)sizeof(struct a), (int)sizeof(struct b), (int)sizeof(struct bf),
        (int)sizeof(struct ui), (int)sizeof(struct ops));
    printf("offsets %d %d %d %d", (int)OFF(struct a, i), (int)OFF(struct a, l), (int)OFF(struct a, u),
        (int)OFF(struct a, f));
    printf(" %d %d %d\n", (int)OFF(struct a, fp), (int)OFF(struct a, ip), (int)OFF(struct a, s));
    // the bytes of a struct, as gcc lays it out
    memset((char *)&sa, 0, sizeof(struct a));
    sa.c = 'x'; sa.i = -2; sa.l = 3; sa.u = 4000000000u; sa.s = -3;
    bytes("sa", (char *)&sa, (int)OFF(struct a, f));
    bytes("sa.s", (char *)&sa.s, 2);
    // strides
    printf("stride %d %d\n", (int)((char *)&gi[1] - (char *)&gi[0]), (int)((char *)&sb.x[2] - (char *)&sb.x[0]));
    // a store leaves its neighbours alone; loads extend
    for (k = 0; k < 16; k++) buf[k] = 0x55;
    *(int *)(buf + 1) = -2;
    *(unsigned *)(buf + 7) = 0x12345678u;
    bytes("buf", buf, 16);
    l = *(int *)(buf + 1);
    printf("ext %ld", l);
    l = *(unsigned *)(buf + 1);
    printf(" %ld\n", l);
    u = 0xFFFFFFFFu; l = u;
    printf("uns %ld %u\n", l, u);
    // initialized data
    printf("gi %d %d %d %d %d\n", gi[0], gi[1], gi[2], gi[3], gi[4]);
    printf("gu %u %u %u\n", gu[0], gu[1], gu[2]);
    printf("gs %u %d %u %d\n", gs[0].u, gs[0].i, gs[1].u, gs[1].i);
    // a local whose address is taken
    x = 3; px = &x; *px = 7;
    printf("local %d\n", x);
    x = x + 1;
    printf("local %d %d\n", x, *px);
    // bit-fields
    memset((char *)&f, 0, sizeof(struct bf));
    f.a = 5; f.b = 17; f.c = -1000; f.d = 9;
    printf("bf %d %d %d %d\n", f.a, f.b, f.c, f.d);
    bytes("bf", (char *)&f, (int)sizeof(struct bf));
    // function pointers: a struct, a table, a local
    po = &gops;
    printf("fns %d %d %d %d\n", po->twice(21), po->neg(4), gtab[2](8), gtab[1](gtab[0](3)));
    sa.fp = hit; sa.fp(); sa.fp();
    sa.ip = neg;
    printf("calls %d %d\n", calls, sa.ip(9));
    // floats in memory
    fl[0] = 1.5f; fl[1] = -2.25f; fl[2] = fl[0] + fl[1];
    printf("float %d %d %d %d\n", (int)(fl[0] * 100), (int)(fl[1] * 100), (int)(fl[2] * 100),
        (int)((char *)&fl[1] - (char *)&fl[0]));
    // a wide string's characters
    wp = (int *)L"ab";
    printf("wide %d %d %d %d %d\n", wp[0], wp[1], wp[2], ((char *)wp)[4], ((char *)wp)[1]);
    // an int array walked by pointer
    i = 0; px = gi;
    for (k = 0; k < 5; k++) { i = i + *px; px = px + 1; }
    printf("sum %d %d\n", i, (int)(px - gi));
    return 0;
}
