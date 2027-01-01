// guestclock -- test-c4pc-guestclock's bare program (host.c --clock):
// a busy loop of N rounds (default 20000000), then a 1 s nap, each timed
// by the machine's clock (TIME) and its cycle count:
//
//   GC run ms M cycles C
//   GC slept ms S
//
// On the cycle clock M is C over the cycles a ms (-hz), and S is 1000;
// on the real clock both are this host's ms.
int main(int argc, char **argv) {
	int n, i, t0, t1, c0, c1, x;
	char *p;
	n = 20000000;
	if (argc > 1) { n = 0; p = argv[1]; while (*p >= '0' && *p <= '9') { n = n * 10 + (*p - '0'); ++p; } }
	t0 = __time(); c0 = __c4_cycles();
	x = 0; i = 0;
	while (i < n) { x = x + (i & 7); ++i; }
	t1 = __time(); c1 = __c4_cycles();
	printf("GC run ms %d cycles %d\n", t1 - t0, c1 - c0);
	t0 = __time();
	__c4_usleep(1000000);
	t1 = __time();
	printf("GC slept ms %d\n", t1 - t0);
	return x < 0;
}
