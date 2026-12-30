// c4lc_lp64c.c -- c4lc's builtins under -mlp64 (plan-lp64 L6, c4lc-design
// 14.46): malloc, realloc, memset, memcpy and __builtin_alloca give a
// pointer, whole and typed as one, as gcc's do, and the builtins that give a
// machine word (__c4_opcode's answer) a long. Before L6 they were int under
// -mlp64, 4 bytes: sizeof said so, and arithmetic on the result was an int's,
// cut to 32 bits (an address past 4 GB, as a 64-bit host's heap is, lost its
// top half). Each line is a truth, so one golden serves gcc -m64, gcc -m32 and
// c4lc in both models at both word sizes.
#ifndef __c4_word__
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#endif

char *keep;
char name[8];

int main() {
	char *p = malloc(64);
	char *q;
	long a = (long)p;
	int ok = 1;
	// the types: a pointer's size, not an int's
	printf("sizeof malloc %d\n", sizeof(malloc(1)) == sizeof(char *));
	printf("sizeof realloc %d\n", sizeof(realloc(p, 8)) == sizeof(char *));
	printf("sizeof memcpy %d\n", sizeof(memcpy(p, p, 1)) == sizeof(char *));
	printf("sizeof memset %d\n", sizeof(memset(p, 0, 1)) == sizeof(char *));
	printf("sizeof memcmp %d\n", sizeof(memcmp(p, p, 1)) == sizeof(int));
	// arithmetic on the result: a char pointer's, the whole address kept
	printf("memcpy+1 %d\n", (char *)memcpy(p, "ab", 3) + 1 == p + 1);
	printf("memset+2 %d\n", (long)((char *)memset(p, 'x', 2) + 2) == a + 2);
	printf("memcpy-p %d\n", (long)memcpy(p + 5, "cd", 3) - a == 5);
	q = memset(p + 7, 'y', 1);
	printf("memset q %d\n", q == p + 7);
	printf("bytes %c%c%c%c\n", p[0], p[1], p[5], p[7]);
	// a result kept in a global and read back
	keep = malloc(32);
	keep[0] = 'k';
	printf("keep %d\n", keep[0] == 'k');
	// arithmetic on the result itself (void *'s, as gcc's): an int's, cut
	// to 32 bits, lost the top half of an address past 2 GB
	q = malloc(16);
	printf("memset+4 %d\n", memset(q, 0, 16) + 4 == q + 4);
	printf("memcpy+3 %d\n", memcpy(q, "abc", 4) + 3 == q + 3);
	free(q);
	free(keep);
	free(p);
#ifdef __c4_word__
	// __c4_opcode's answer is a whole word: here MALC's (opcode 34), an
	// address
	q = (char *)__c4_opcode(16, 34);
	if (sizeof(__c4_opcode(16, 34)) != sizeof(long)) ok = 0;
	if (q == 0) ok = 0;
	q[0] = 'o';
	if (q[0] != 'o') ok = 0;
#endif
	printf("opcode %d\n", ok);
	// a char pointer's difference is a long, so (int) of it is no pointer
	// cast (plan-lp64 L6: c4lc warned of one), and it is signed
	q = name + 3;
	printf("chardiff %d %d %d\n", (int)(q - name) == 3, (int)(name - q) == -3, name - q < 0);
	return 0;
}
