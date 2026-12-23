// dbgwatch.c -- the debugger's watchpoints and catches (plan-debugger D5,
// libjs/tests/test-dbg-watch.mjs). A bare program: what it does is
// argv[1]'s first letter.
//
//   w  writes `target` three ways -- a store (SI), memcpy (MCPY), and
//      read() from a file on the drive (READ, the disk's DMA) -- then a
//      store to the ROM, a DBG, and a loop that bumps `counter` five times
//   j  calls through a function pointer left 0: a wild jump
//   t  traps into a handler that makes its frame return to the TLEV
//      itself: a TLEV that restores its own address
//   g  guards the boot stack (STACK_GUARD) and then writes a local on it

#include <stdio.h>

int target;
int counter;
int (*nowhere)();

// the trap handler: its frame's saved pc (bp + 8) made the TLEV's own
// address (TLEV_ADDR, 0x10), so the TLEV that ends it comes back to itself
int wedge(int a, int b) {
	int here;
	*(&here + 3) = 0x10;
	return 0;
}

void bump(int i) { counter = counter + i; }

int main(int argc, char **argv) {
	int v, fd, i, mode;
	mode = argc > 1 ? argv[1][0] : 'w';
	if (mode == 'w') {
		target = 42;
		v = 7;
		memcpy(&target, &v, 4);
		fd = open("watch-data.txt", 0);
		if (fd < 0) { printf("dbgwatch: no watch-data.txt\n"); return 2; }
		read(fd, &target, 4);
		close(fd);
		*(int *)0x10 = 5;
		__c4_opcode(65);
		for (i = 1; i <= 5; i++) bump(i);
		printf("dbgwatch: target %x counter %d\n", target, counter);
		return 0;
	}
	if (mode == 'j') return nowhere();
	if (mode == 't') {
		install_trap_handler(wedge);
		__c4_trap(4, 0);
		return 1;
	}
	if (mode == 'g') {
		*(int *)0x1ec = 1;
		v = 3;
		printf("dbgwatch: the guard did not stop me\n");
		return 1;
	}
	return 3;
}
