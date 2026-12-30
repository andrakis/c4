// stub-probe.c -- test-ce-stub's program (tools/ce/test-ce-stub.sh): calls
// to functions that do nothing, which c4rlink leaves out (stub_calls) and
// notes in the image's STUB chunk (docs/c4-explorer.md 2.7). The empty
// ones are in stub-probe-b.c, another object, as Doom's I_StartFrame is in
// its own unit.
int I_StartFrame();
int always_one();
static int seen;

int count()
{
	seen = seen + 1;
	return seen;
}

// nothing calls it, so c4rlink drops it, and the call in it with it
int unused()
{
	I_StartFrame();
	return 7;
}

int main()
{
	int x;
	I_StartFrame();
	x = always_one();
	count();
	I_StartFrame();
	printf("%d %d\n", x, count());
	return 0;
}
