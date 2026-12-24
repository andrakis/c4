// C4IX userland: fmt. A self-checking test of the two printf paths
// that a C4IX program can reach.
//
// There are two, and they must agree:
//
//   uprintf()  formats in userland (libc4ix's uformat) and writes the
//              result through one write(fd) syscall.
//   printf()   is the PRTF opcode. Behind protected mode that traps,
//              and the KERNEL formats it (sys.c's sys_vprintf) before
//              putting it on the same fd.
//
// Both format with include/c4ix_fmt.h since 2026-12-24 (they were two
// copies of one parser); what still differs is how each gathers its
// arguments and puts out what it made.
//
// A program's output must not depend on which one it used, so this
// prints every case twice -- "u|" through the first, "p|" through the
// second -- and the test extracts the two sets and compares them. Any
// drift between the paths shows up as a diff rather than as a
// mysteriously misaligned column three releases later.
//
// The cases are the ones C4KE's ps and top actually use, which is why
// they exist at all: %*s that takes its width from an argument, %3ld
// with a length modifier, %03d, a negative %*d width meaning
// left-justify (ps.c computes one), and %% after a width.

#include "c4ix_user.h"

// Also the proof that constructors and destructors run IN THE TASK.
// Both used to be the loader's business: constructors ran in the
// spawning task's context, and destructors did not run at all. A
// constructor that asks who it is has to be told the truth, so it
// runs here now -- and having somewhere to run it that still has the
// image mapped is what finally made destructors possible.
static int ctor_pid;

static void __attribute__((constructor)) fmt_ctor() {
    ctor_pid = getpid();
}

static void __attribute__((destructor)) fmt_dtor() {
    uprintf("fmt: destructor ran, pid %d\n", getpid());
}

int main(int argc, char **argv) {
    int n;

    // If this printed the parent's id, the constructor ran in the
    // wrong context -- which is exactly what used to happen.
    uprintf("fmt: constructor saw pid %d, main sees %d\n", ctor_pid, getpid());

    uprintf("u|[%*s]\n", 6, "ab");
    printf("p|[%*s]\n", 6, "ab");

    uprintf("u|[%3ld]\n", 42);
    printf("p|[%3ld]\n", 42);

    uprintf("u|[%03d]\n", 7);
    printf("p|[%03d]\n", 7);

    uprintf("u|[%-4d]\n", 5);
    printf("p|[%-4d]\n", 5);

    uprintf("u|[%4ld.%03d]\n", 12, 7);
    printf("p|[%4ld.%03d]\n", 12, 7);

    uprintf("u|[%2d]\n", 123);
    printf("p|[%2d]\n", 123);

    uprintf("u|[%3d%%]\n", 50);
    printf("p|[%3d%%]\n", 50);

    // a negative width arrives as an argument and means left-justify
    uprintf("u|[%*d]\n", -6, 42);
    printf("p|[%*d]\n", -6, 42);

    uprintf("u|[%05d]\n", -42);
    printf("p|[%05d]\n", -42);

    uprintf("u|[%.5d]\n", 42);
    printf("p|[%.5d]\n", 42);

    // a precision past any number's digits: it once ran off the end of both
    // formatters' buffers, the kernel's stack for one
    uprintf("u|[%.90d]\n", -42);
    printf("p|[%.90d]\n", -42);

    uprintf("u|[%-100.85x]\n", 42);
    printf("p|[%-100.85x]\n", 42);

    uprintf("u|[%.3s]\n", "abcdef");
    printf("p|[%.3s]\n", "abcdef");

    uprintf("u|[%8.3s]\n", "abcdef");
    printf("p|[%8.3s]\n", "abcdef");

    uprintf("u|[%x][%X]\n", 255, 255);
    printf("p|[%x][%X]\n", 255, 255);

    uprintf("u|[%c][%3c]\n", 'x', 'y');
    printf("p|[%c][%3c]\n", 'x', 'y');

    uprintf("u|[%s][%8s][%-8s]\n", "hi", "hi", "hi");
    printf("p|[%s][%8s][%-8s]\n", "hi", "hi", "hi");

    // %p as glibc prints it, which is what c4m's PRTF hands it to:
    // %#x of the pointer -- unsigned, so an address above 0x80000000
    // on a 32-bit machine -- or (nil). load-c4r.c's stack traces use it.
    uprintf("u|[%p][%12p][%-12p]\n", (char *)0xabcd0000, (char *)0x1234, (char *)0x1234);
    printf("p|[%p][%12p][%-12p]\n", (char *)0xabcd0000, (char *)0x1234, (char *)0x1234);

    uprintf("u|[%012p][%.10p][%p][%7p]\n", (char *)0x1234, (char *)0x1234, (char *)0, (char *)0);
    printf("p|[%012p][%.10p][%p][%7p]\n", (char *)0x1234, (char *)0x1234, (char *)0, (char *)0);

    // An unknown conversion prints verbatim and consumes NOTHING, so
    // the argument after it still lands where it should.
    uprintf("u|[%q][%d]\n", 9);
    printf("p|[%q][%d]\n", 9);

    // %u is the word unsigned, as c4m's PRTF hands it to the host's printf:
    // a 32-bit word with its top bit set is no negative number. (These two
    // print the same on a 64-bit word.)
    uprintf("u|[%u][%u][%5u][%-5u]\n", 0x80000000, 0xfffffffe, 42, 7);
    printf("p|[%u][%u][%5u][%-5u]\n", 0x80000000, 0xfffffffe, 42, 7);

    // what printf returns: the characters written, a %% one of them
    // (uprintf's said one fewer until 2026-12-24)
    n = uprintf("v|%%\n");
    uprintf("u|[%d]\n", n);
    n = printf("v|%%\n");
    printf("p|[%d]\n", n);

    return 0;
}
