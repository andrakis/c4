// C4 Test: multiple functions with same name
// Keep the last one -- c4cc's behaviour. c4lc and c4fc refuse the unit,
// "redefinition of function test" (test-c4lc, test-c4sc-back, test-c4fc).

int test (int a) { return a + 1; }
int test (int a) { return a - 1; }

int main (int argc, char **argv) {
	printf("Should be 3: %d\n", test(4));
	return 0;
}
