// bigimage -- a program whose image is past C4IX's old 32 MB limit
// (loader.c C4R_BUF_MAX; test-c4ix-bigimage.sh): 40 MB of initialised data,
// which the image carries whole. It reads a byte from each 4 KB of it and a
// few it knows, so all of it was loaded, and says so.
#include <stdio.h>

enum { BIG = 40000000 };
static char big[BIG] = { 1, 2, 3 };

int main() {
    int i;
    long s;
    s = 0;
    big[BIG - 1] = 4;
    for (i = 0; i < BIG; i = i + 4096) s = s + big[i];
    printf("big image: %ld %d %d %d\n", s, big[1], big[2], big[BIG - 1]);
    return 0;
}
