// lp64_hello.c -- plan-lp64 L3's LP64 hello: a program of c4lc -mlp64
// against a stub library of its own model (src/tests/lp64_stub.c), which
// prints for it. The two units agree on int's size, a struct's layout and
// a global int's bytes only when they are one model, which is what
// c4rlink and C4IX's loader hold them to. Its lines are gcc -m64
// -fwrapv's, src/c4sp/tests/expected/lp64-hello.txt (src/tests/
// lp64link.sh on the bare machines, src/c4pc/tests/test-c4ix-lp64.sh in
// C4IX).

struct pair { int a; int b; long c; };

void stub_puts(char *s);
void stub_int(char *what, long v);
long stub_pair(struct pair *p);
extern int stub_calls;

int main(int argc, char **argv) {
    struct pair p;
    long n;
    stub_puts("hello from the stub library");
    stub_int("sizeof(int)", sizeof(int));
    stub_int("sizeof(long)", sizeof(long));
    stub_int("sizeof(void *)", sizeof(void *));
    stub_int("sizeof(struct pair)", sizeof(struct pair));
    p.a = 2147483647;
    p.a = p.a + 1;           // C's 32-bit int wraps (gcc -fwrapv's)
    p.b = 0 - 2;
    p.c = 5000000000;
    n = stub_pair(&p);
    stub_int("the library's sizeof(struct pair)", n);
    stub_int("calls", stub_calls);
    return 0;
}
