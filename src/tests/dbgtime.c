// dbgtime.c -- the debugger's time while paused (plan-debugger D6,
// libjs/tests/test-dbg-time.mjs). A bare program: it arms the PIT at
// 10 ms with a handler that counts its ticks, and reads the real-time
// clock (RTC_MS) and TIME on each side of mark(), where the test stops
// it for 5 s. Paused, the machine's clocks stand still: across mark()
// RTC_MS moves on less than 100 ms, and the PIT's next tick is not
// already due. Then it counts the ticks of the next 300 ms on the RTC.

#include <stdio.h>

enum { RTC_MS = 0x19c, PIT_MS = 0x1a0, I_PIT = 0x800, CF_HANDLER = 1 };

int ticks;

// the PIT's: a cycle handler, called as C4KE's ih_cycle is
void tick(int type, int ins, int mode, int a, int *bp, int *sp, int *returnpc) { ticks = ticks + 1; }

void mark() { }

int rtc() { return *(int *)RTC_MS; }

int main() {
	int r0, r1, t0, t1, k0, k1, w;
	if (!(__c4_info() & I_PIT)) { printf("dbgtime: no PIT\n"); return 1; }
	__c4_configure(CF_HANDLER, (int *)&tick);
	*(int *)PIT_MS = 10;
	while (ticks < 5) ;
	r0 = rtc(); t0 = __time(); k0 = ticks;
	mark();
	r1 = rtc(); t1 = __time(); k1 = ticks;
	w = r1 + 300;
	while (rtc() < w) ;
	*(int *)PIT_MS = 0;
	printf("dbgtime: rtc %d time %d ticks %d, then %d in 300 ms\n", r1 - r0, t1 - t0, k1 - k0, ticks - k1);
	return 0;
}
