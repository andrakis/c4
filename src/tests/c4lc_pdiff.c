// c4lc_pdiff.c -- the difference of two char pointers (c4lc-design 14.47).
// It is C's ptrdiff_t, a long, as the difference of any other two pointers
// of one type is. c4lc and c4fc gave it the pointers' own type, so against
// an unsigned int it ordered, divided and shifted as an address would, not
// as a signed count. Two goldens, gcc -m32's and -m64's (c4lc-pdiff-32.txt,
// -64.txt). In c4fc's subset too.
char buf[16];
unsigned char ubuf[16];

long id_l(long x) { return x; }

int main() {
    char *p; char *q; unsigned char *up; unsigned char *uq; void *vp; void *vq;
    unsigned u; long d; int i; unsigned long ul;
    p = buf + 2; q = buf + 9; up = ubuf + 3; uq = ubuf + 11;
    vp = (void *)p; vq = (void *)q;
    u = 1;
    printf("size %d\n", (int)(sizeof(p - q) == sizeof(long)));
    d = p - q;
    printf("d %ld\n", d);
    printf("lt %d %d\n", (p - q) < u, (p - q) < 1u);
    printf("gt %d\n", (p - q) > 0u);
    printf("div %ld %ld\n", (long)((p - q) / 2), (long)((q - p) / 2));
    printf("mod %ld\n", (long)((p - q) % 3));
    printf("shr %ld\n", (long)((p - q) >> 1));
    printf("mulu %ld\n", (long)((q - p) * u));
    ul = (unsigned long)(p - q);
    printf("ul %d\n", (int)(ul > 1000u));
    printf("uchar %ld %d\n", (long)(up - uq), (up - uq) < 0);
    printf("void %ld\n", (long)((char *)vq - (char *)vp));
    printf("arg %ld\n", id_l(p - q));
    i = p - q;
    printf("int %d\n", i);
    printf("tern %ld\n", (long)(u ? p - q : 0u));
    printf("plus %ld\n", (long)((p - q) + u));
    printf("cmp %d\n", (q - p) == 7);
    return 0;
}
