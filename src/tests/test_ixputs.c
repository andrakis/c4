// test_ixputs.c -- puts as an opcode (no libc) in a protected C4IX task
//
// PUTS traps to C4IX's kernel, which wrote the string without the newline
// that every other machine's puts ends with (sys.c's sys_puts). Part of
// test-c4ix, against src/c4ix/tests/puts.txt; c4m prints the same itself.
int main () {
	int r;
	puts("one");
	puts("");                          // an empty line is a line too
	r = puts("three");
	printf("end %d\n", r >= 0);
	return 0;
}
