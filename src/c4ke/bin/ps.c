// C4 library: ps.c
//           : process listing library
// Renders a (mostly) aligned process listing.
// See top.c for a program that uses this (eshell does too.)
// Can also run by itself - prints a process list and quits.
//
#include <c4.h>
#include <c4m.h>
#include <u0.h>

enum {
	// STATE is first for faster lookup:
	// used *t instead of t[TASK_STATE], saves two multiplications
	TASK_STATE,
	TASK_WAITSTATE,
	TASK_ID,
	TASK_PARENT,
	TASK_CMD,
	TASK_CMDLEN,
	TASK_PRIORITY,
	TASK_PRIVS,
	TASK_NICE,
	TASK_USAGE_T,
	TASK_USAGE_C,
	TASK_TIMEMS,
	TASK_CYCLES,
	TASK_CYCLES_HI,
	TASK_TRAPS,
	TASK_STACK,
	TASK_MEM_ALLOC,
	TASK_LAST_TIMEMS,
	TASK_LAST_CYCLES,
	TASK_LAST_TRAPS,
	TASK_DIFF_TIMEMS,
	TASK_DIFF_CYCLES,
	TASK_DIFF_TRAPS,
	TASK__Sz
};

// TODO: add column for privelege mode (- for none, U for user, K for kernel)
// TODO: remove this TODO, this is done...so why don't we have a column for it?
enum {
	COL_PID,
	COL_PARENT,
	COL_CMD,
	COL_PRIORITY,
	COL_NICE,
	COL_STATE,
	COL_USAGE_T,
	COL_USAGE_C,
	COL_TIMEINT,
	COL_TIMETOTAL,
	COL_CYCLESINT,
	COL_CYCLESTOTAL,
	COL_TRAPSINT,
	COL_TRAPSTOTAL,
	COL__Sz
};

enum { __PS_RECALC_COLUMN_FREQUENCY = 2 }; // Only update columns every n displays
int __ps_recalc_column_counter;

static int *__ps_tasks, *__ps_cols, *__ps_kti;
static int __ps_tasks_max, __ps_cols_max;
static int __ps_interval_time;

static int __ps_silent; // suppress output?

int ps_count_running;
int c4_plain;

static char *prio_table;

static char *readable_int_table;
static int   readable_int_max;
static void __attribute__((constructor)) print_int_constructor () {
	readable_int_table = " kMGTPEZYRQ";
	readable_int_max   = 11;
}
static void print_int_readable (int n) {
	int  table_pos;
	int  x, rem;
	char c;
	table_pos = rem = 0;
	while(table_pos < readable_int_max && (x = n / 1000) > 0) {
		rem = n % 1000;
		n = x;
		++table_pos;
	}
	if (readable_int_table[table_pos] != ' ') {
		printf("%4ld.%03d %c", n, rem, readable_int_table[table_pos]);
	} else {
		printf("       %3ld", n);
	}
}

// Seven columns, never more. print_int_readable spends ten on every
// number and the columns it feeds are three characters of data behind
// twelve of title -- which is how the default listing came to be 170
// wide on a console that is 80.
static void print_int_compact (int n) {
	int table_pos, x, rem;
	table_pos = rem = 0;
	if (n < 0) { printf("      -"); return; }
	while (table_pos < readable_int_max && (x = n / 1000) > 0) {
		rem = n % 1000;
		n = x;
		++table_pos;
	}
	if (readable_int_table[table_pos] != ' ')
		printf("%4ld.%1d%c", n, rem / 100, readable_int_table[table_pos]);
	else
		printf("%7ld", n);
}

// A cycle count that outgrew one word.
//
// The kernel keeps it as hi * 1000000000 + lo (c4ke.c's
// kernel_add_cycles) because the VM's counter is 32 bits and a real
// build passes 2^31 several times over -- which used to print as a
// negative number. Nothing here is wider than an int: the high word is
// already in billions, so it is scaled through G, T and P directly.
static void print_cycles_compact (int hi, int lo) {
	int table_pos, x, rem;
	if (!hi) { print_int_compact(lo); return; }
	// hi counts billions, which is 'G' -- three steps up the table.
	table_pos = 3;
	rem = lo / 100000000;                 // first decimal of the billions
	while (table_pos < readable_int_max && (x = hi / 1000) > 0) {
		rem = (hi % 1000) / 100;
		hi = x;
		++table_pos;
	}
	printf("%4ld.%1d%c", hi, rem, readable_int_table[table_pos]);
}

// The same, in print_int_readable's ten columns, for the wide listing.
static void print_cycles_readable (int hi, int lo) {
	int table_pos, x, rem;
	if (!hi) { print_int_readable(lo); return; }
	table_pos = 3;                        // hi counts billions: 'G'
	rem = lo / 1000000;                   // three decimals of the billions
	while (table_pos < readable_int_max && (x = hi / 1000) > 0) {
		rem = hi % 1000;
		hi = x;
		++table_pos;
	}
	printf("%4ld.%03d %c", hi, rem, readable_int_table[table_pos]);
}


// 0 is the narrow listing that fits a real console; -w restores the one
// that was here first, which has four more columns and needs 170.
// Zeroed in a constructor rather than left to the loader: this file is
// #included into top.c and init.c as well as built on its own, and a
// global that is only sometimes zero is the kind of bug that shows up
// as one program's flag being set by another.
int ps_wide;
static int __attribute__((constructor)) ps_wide_init () { ps_wide = 0; return 0; }

// The narrow listing. Widths are fixed rather than measured: a column
// that changes width between refreshes makes `top` unreadable, and the
// compact number printer already handles anything that does not fit.
//
//   S  state, one letter    P  privilege, K or U
//   T% wall-clock share     C% cycle share
//
static void ps_print_narrow (int task_count, int mem_total) {
	int *t;
	int  i;

	printf("  PID PPID S P  NI  T%%  C%%     TIME  CYCLES     MEM  CMD\n");
	ps_count_running = 0;
	t = __ps_tasks;
	i = 0;
	while (++i < task_count) {
		if (*t) {
			printf("%5d%5d ", t[TASK_ID], t[TASK_PARENT]);
			if (*t & STATE_WAITING && t[TASK_WAITSTATE] == WSTATE_SYSCALL) printf("S");
			else kern_print_task_state(*t);
			printf(" %c%4d%3d%%%3d%%", prio_table[t[TASK_PRIVS]], t[TASK_NICE],
			       t[TASK_USAGE_T], t[TASK_USAGE_C]);
			printf("%9ld", t[TASK_TIMEMS]);
			print_cycles_compact(t[TASK_CYCLES_HI], t[TASK_CYCLES]);
			print_int_compact(t[TASK_MEM_ALLOC]);
			printf("  %s\n", (char *)t[TASK_CMD]);
			++ps_count_running;
		}
		t = t + TASK__Sz;
	}
	printf("total memory ");
	print_int_compact(mem_total);
	printf("\n");
}

// A * M / D (M a power of ten: 100, for a percentage) without a product
// larger than A or D times ten: A / D, then its decimals a digit at a time.
// At 32 bits A * 100 overflowed once A passed 21 million: a task's cycles in
// an interval do, and ps said "-21% kernel". D is halved (A with it) while
// over 200 million, so that the remainder times ten stays under 2^31; the
// answer is then 64-bit ps's to within one.
static int ps_muldiv (int a, int m, int d) {
	int q, r;
	if (d <= 0) return 0;
	while (d > 200000000) { a = a / 2; d = d / 2; }
	q = a / d;
	r = a % d;
	while (m > 1) {
		r = r * 10;
		q = q * 10 + r / d;
		r = r % d;
		m = m / 10;
	}
	return q;
}

int time_refresh;
void ps_real () {
	int *t, i, l, c, x;
	char *s;
	char *ps_blank;
	int *ti;
	int *col;
	int task_count, total_usage_t, total_usage_c;
	int cpu_usage_t, cpu_usage_c, cpu_usage_k, cpu_usage_i;
	int cpu_total_c;
	int tasks_loaded, tasks_running, tasks_waiting, tasks_zombie, tasks_free;
	int mem_total;

	// TODO: why do we need a + 1 here?
	//       without it we miss printing a process, but not sure why
	tasks_loaded = task_count = __ps_kti[KTI_USED] + 1;

	// load up task information and count time and cycles for totals
	ti = (int *)__ps_kti[KTI_LIST];
	t  = __ps_tasks;
	i = total_usage_t = total_usage_c = cpu_total_c =
	  tasks_running = tasks_waiting = tasks_zombie = 0;
	tasks_free = __ps_kti[KTI_COUNT] - tasks_loaded;
	mem_total = 0;
	while (++i < task_count) {
		// Only count tasks that are present towards usage,
		// and only copy data from them if they are present.
		if ((*t = x = ti[KTE_TASK_STATE])) {
			// TODO: reorganise these such that we can do ++*target = ++*source
			t[TASK_WAITSTATE]   = ti[KTE_TASK_WAITSTATE];
			t[TASK_ID]          = ti[KTE_TASK_ID];
			t[TASK_PARENT]      = ti[KTE_TASK_PARENT];
			t[TASK_CMD]         = ti[KTE_TASK_NAME];
			t[TASK_CMDLEN]      = ti[KTE_TASK_NAMELEN];
			//t[TASK_PRIORITY]    = ti[KTE_TASK_PRIORITY];
			t[TASK_PRIVS]       = ti[KTE_TASK_PRIVS];
			t[TASK_NICE]        = ti[KTE_TASK_NICE];
			t[TASK_LAST_TIMEMS] = t[TASK_TIMEMS];
			t[TASK_TIMEMS]      = ti[KTE_TASK_TIMEMS];
			t[TASK_LAST_CYCLES] = t[TASK_CYCLES];
			t[TASK_CYCLES]      = ti[KTE_TASK_CYCLES];
			t[TASK_CYCLES_HI]   = ti[KTE_TASK_CYCLES_HI];
			t[TASK_LAST_TRAPS]  = t[TASK_TRAPS];
			t[TASK_TRAPS]       = ti[KTE_TASK_TRAPS];
			t[TASK_STACK]       = ti[KTE_TASK_STACK];
			mem_total = mem_total + (t[TASK_MEM_ALLOC] = ti[KTE_TASK_ALLOC]);
			t[TASK_DIFF_TIMEMS] = t[TASK_TIMEMS] - t[TASK_LAST_TIMEMS];
			t[TASK_DIFF_CYCLES] = t[TASK_CYCLES] - t[TASK_LAST_CYCLES];
			t[TASK_DIFF_TRAPS]  = t[TASK_TRAPS]  - t[TASK_LAST_TRAPS];
			total_usage_t = total_usage_t + t[TASK_DIFF_TIMEMS];
			total_usage_c = total_usage_c + t[TASK_DIFF_CYCLES];
			cpu_total_c   = cpu_total_c   + t[TASK_DIFF_CYCLES];
			if (x & STATE_WAITING) ++tasks_waiting;
			else if (x & STATE_RUNNING) ++tasks_running;
			else if (x & STATE_ZOMBIE) ++tasks_zombie;
		}
		t = t + TASK__Sz;
		ti = ti + KTE__Sz;
	}
	//printf("ps: task information copied\n");
	//printf("ps: counted rel cycles: %d\n", rel_cycles);
	//printf("ps: total usage %d\n", total_usage);

	// Count up columns for pretty printing
	t = __ps_tasks;
	ti = (int *)__ps_kti[KTI_LIST];
	i = 0;
	// Set default column sizes for columns that resize
	__ps_cols[COL_PID] = 4; // Use at least 4 for column
	__ps_cols[COL_PARENT] = 4;
	__ps_cols[COL_CMD] = 4;
	__ps_cols[COL_TIMEINT] = 4;
	__ps_cols[COL_TIMETOTAL] = 4;
	__ps_cols[COL_CYCLESTOTAL] = 4;
	__ps_cols[COL_TRAPSINT] = 5;
	__ps_cols[COL_TRAPSTOTAL] = 5;
	col = __ps_cols + COL__Sz;
	// These checks fix a very hard to diagnose floating point exception.
	// C4 does not use floating point.
	//if (total_usage_t == 0) total_usage_t = 1;
	++total_usage_t;
	//if (total_usage_c == 0) total_usage_c = 1;
	++total_usage_c;
	cpu_usage_t = cpu_usage_c = cpu_usage_k = cpu_usage_i = 0;
	// Calculate columns and column lengths
	while (++i < task_count) {
		// printf("ps: task %d of %d\n", i - 1, task_count);
		if (*t) {
			//c = 0;
			//if ((s = (char *)t[TASK_CMD])) {
			//	// Either print until first space
			//	// while(*s && *s != ' ') { c++; ++s; }
			//	// Or print the entire thing:
			//	while(*s++) { c++; }
			//}
			col[COL_CMD]         = t[TASK_CMDLEN];
			// printf("ps:   counted CMD as %d ('%s')\n", c, (char *)t[TASK_CMD]);
			col[COL_PID]         = itoa_len(t[TASK_ID]);
			col[COL_PARENT]      = itoa_len(t[TASK_PARENT]);
			// printf("ps:   counted PID as %d\n", col[COL_PID]);
			//col[COL_STATE] = kern_getlen_task_state(t[TASK_STATE]);
			//col[COL_STATE]       = kern_getlen_task_state(t[TASK_STATE]);
			//col[COL_PRIORITY]    = itoa_len(t[TASK_PRIORITY]);
			//col[COL_NICE]        = itoa_len(t[TASK_NICE]);
			// printf("ps:   counted STATE as %d\n", col[COL_STATE]);
			//col[COL_TIMEMS] = itoa_len(t[TASK_TIMEMS]);
			t[TASK_USAGE_T]      = ps_muldiv(t[TASK_DIFF_TIMEMS], 100, total_usage_t);
			t[TASK_USAGE_C]      = ps_muldiv(t[TASK_DIFF_CYCLES], 100, total_usage_c);
			//col[COL_USAGE_T]     = itoa_len(t[TASK_USAGE_T]);
			//col[COL_USAGE_C]     = itoa_len(t[TASK_USAGE_C]);
			col[COL_TIMEINT]     = itoa_len(t[TASK_DIFF_TIMEMS]);
			col[COL_TIMETOTAL]   = itoa_len(t[TASK_TIMEMS]);
			// printf("ps:   counted TIMEMS as %d (%d value)\n", col[COL_TIMEMS], t[TASK_TIMEMS]);
			//col[COL_CYCLESINT]   = itoa_len(t[TASK_DIFF_CYCLES]);
			//col[COL_CYCLESTOTAL] = itoa_len(t[TASK_CYCLES]);
			// col[COL_TRAPSINT]    = itoa_len(t[TASK_DIFF_TRAPS]);
			//col[COL_TRAPSTOTAL]  = itoa_len(t[TASK_TRAPS]);
			// printf("ps:   counted CYCLES as %d (%d value)\n", col[COL_CYCLES], t[TASK_CYCLES]);
			//col[COL_CYCLES_REL] = itoa_len((t[TASK_CYCLES] * 100) / rel_cycles);
			// printf("ps:   counted CYCLES_REL as %d\n", col[COL_CYCLES_REL]);
			//col[COL_CYCLES_ALL] = itoa_len((t[TASK_CYCLES] * 100) / all_cycles);
			// printf("ps:   counted CYCLES_ALL as %d\n", col[COL_CYCLES_ALL]);
			if (col[COL_PID] > __ps_cols[COL_PID]) __ps_cols[COL_PID] = col[COL_PID];
			if (col[COL_PARENT] > __ps_cols[COL_PARENT]) __ps_cols[COL_PARENT] = col[COL_PARENT];
			if (col[COL_CMD] > __ps_cols[COL_CMD]) __ps_cols[COL_CMD] = col[COL_CMD];
			//if (col[COL_STATE] > __ps_cols[COL_STATE]) __ps_cols[COL_STATE] = col[COL_STATE];
			//if (col[COL_PRIORITY] > __ps_cols[COL_PRIORITY]) __ps_cols[COL_PRIORITY] = col[COL_PRIORITY];
			//if (col[COL_NICE] > __ps_cols[COL_NICE]) __ps_cols[COL_NICE] = col[COL_NICE];
			//if (col[COL_USAGE_T] > __ps_cols[COL_USAGE_T]) __ps_cols[COL_USAGE_T] = col[COL_USAGE_T];
			//if (col[COL_USAGE_C] > __ps_cols[COL_USAGE_C]) __ps_cols[COL_USAGE_C] = col[COL_USAGE_C];
			// if (col[COL_TIMEMS] > __ps_cols[COL_TIMEMS]) __ps_cols[COL_TIMEMS] = col[COL_TIMEMS];
			if (col[COL_TIMEINT] > __ps_cols[COL_TIMEINT]) __ps_cols[COL_TIMEINT] = col[COL_TIMEINT];
			//if (col[COL_TIMETOTAL] > __ps_cols[COL_TIMETOTAL]) __ps_cols[COL_TIMETOTAL] = col[COL_TIMETOTAL];
			//if (col[COL_CYCLESINT] > __ps_cols[COL_CYCLESINT]) __ps_cols[COL_CYCLESINT] = col[COL_CYCLESINT];
			//if (col[COL_CYCLESTOTAL] > __ps_cols[COL_CYCLESTOTAL]) __ps_cols[COL_CYCLESTOTAL] = col[COL_CYCLESTOTAL];
			// if (col[COL_TRAPSINT] > __ps_cols[COL_TRAPSINT]) __ps_cols[COL_TRAPSINT] = col[COL_TRAPSINT];
			// if (col[COL_TRAPSTOTAL] > __ps_cols[COL_TRAPSTOTAL]) __ps_cols[COL_TRAPSTOTAL] = col[COL_TRAPSTOTAL];
			// if (col[COL_CYCLES_REL] > __ps_cols[COL_CYCLES_REL]) __ps_cols[COL_CYCLES_REL] = col[COL_CYCLES_REL];
			// if (col[COL_CYCLES_ALL] > __ps_cols[COL_CYCLES_ALL]) __ps_cols[COL_CYCLES_ALL] = col[COL_CYCLES_ALL];
			// printf("ps:   finished\n");
			// off by 1
			if (i == 1) {
				// kernel task
				cpu_usage_k = t[TASK_DIFF_CYCLES];
				//cpu_usage_t = cpu_usage_t + (t[TASK_DIFF_TIMEMS] * 100);
				//cpu_usage_c = cpu_usage_c + (t[TASK_DIFF_CYCLES] * 100);
			} else if (i == 2) {
				// idle
				cpu_usage_i = t[TASK_DIFF_TIMEMS];
				//cpu_usage_t = cpu_usage_t + (t[TASK_DIFF_TIMEMS] * 100);
				//cpu_usage_c = cpu_usage_c + (t[TASK_DIFF_CYCLES] * 100);
			} else if (*t) { // only consider tasks present
				// summed as they are, the hundredfold after (ps_muldiv)
				cpu_usage_t = cpu_usage_t + t[TASK_DIFF_TIMEMS];
				cpu_usage_c = cpu_usage_c + t[TASK_DIFF_CYCLES];
			}
		} else {
			col[COL_CMD] = 0;
		}
		t = t + TASK__Sz;
		col = col + COL__Sz;
	}
	// printf("ps: column sizes calculated\n");

	cpu_usage_t = ps_muldiv(cpu_usage_t, 100, total_usage_t);
	cpu_usage_c = ps_muldiv(cpu_usage_c, 100, total_usage_c);
	cpu_usage_k = ps_muldiv(cpu_usage_k, 100, total_usage_c);
	//cpu_usage_i = (cpu_usage_i * 100) / total_usage_t;

	//if (0) {
	//printf("ps: columns constructed:\n");
	//printf("        PID=%d CMD=%d STATE=%d TIMEMS=%d CYCLES=%d\n",
	//       __ps_cols[COL_PID], __ps_cols[COL_CMD], __ps_cols[COL_STATE], __ps_cols[COL_TIMEMS], __ps_cols[COL_CYCLES]);
	//printf("        CYCLES_REL=%d CYCLES_ALL=%d\n",
	//       __ps_cols[COL_CYCLES_REL], __ps_cols[COL_CYCLES_ALL]);
	//}

	// If silent mode, return after updating interval time
	if (__ps_silent) {
		__ps_interval_time = time_refresh;
		return;
	}

	// printf("ps: got __ps_kti @ 0x%x, count = %d\n", __ps_kti, __ps_kti[KTI_COUNT]);
	// Print task counts
	printf("\nTasks: %3d total, %d running, %d waiting, %d zombie, %d free\n",
	       tasks_loaded - 1, tasks_running, tasks_waiting, tasks_zombie, tasks_free);
	// Print usage
	if (!ps_wide) {
		printf("Usage: %3d%% cpu, %d%% kernel, %dms idle, ",
		       c4_plain ? cpu_usage_c : cpu_usage_t, cpu_usage_k, cpu_usage_i);
		if (__ps_interval_time == 0) print_int_compact(cpu_total_c);
		else {
			l = time_refresh - __ps_interval_time;
			if (l) print_int_compact(ps_muldiv(cpu_total_c, 100, l / 10));
			else   printf("%7d", l);
		}
		printf(" cyc/s\n");
		__ps_interval_time = time_refresh;
		ps_print_narrow(task_count, mem_total);
		return;
	}
	if (c4_plain)
		printf("Usage: %3d%% (%d%% kernel cycles, %dms idle time, ",
		       cpu_usage_c, cpu_usage_k, cpu_usage_i);
	else
		printf("Usage: %3d%% (%d%% kernel cycles, %dms idle time, ",
		       cpu_usage_t, cpu_usage_k, cpu_usage_i);
	if (__ps_interval_time == 0) {
		print_int_readable(cpu_total_c);
		printf(" cycles/s, interval time unknown (first run))\n");
	} else {
		l = time_refresh - __ps_interval_time;
		if (l) {
			// We get overflows on 32bit systems if we just use l as is, but we don't want
			// to lose too much precision on the calculation.
			print_int_readable(ps_muldiv(cpu_total_c, 100, l / 10));
		} else {
			printf("%d", l);
		}
		printf(" cycles/s, interval time %ldms)\n", l);
	}
	__ps_interval_time = time_refresh;
	// Print header
	// Print columns
	// Don't ask why these and the numbers in the loop below work.
	// I've tried to make it nicer but it eludes me.
	printf("  PID%*sPARENT%*s", __ps_cols[COL_PID] - 3, " ", __ps_cols[COL_PARENT] - 3, " ");
	printf(" CMD%*sSTATE ", __ps_cols[COL_CMD], " ");
	// TODO: PRIO replaced by PRIV
	printf(" PRIV  NI   T%%    C%%  ");
	printf("time/INTER%*s", __ps_cols[COL_TIMEINT] - 3, " ");
	printf("cycles/INTER%*s", __ps_cols[COL_CYCLESINT] - 6, " ");
	printf("traps/INTER%*s", 3, " ");
	printf("time/TOTAL%*s", __ps_cols[COL_TIMETOTAL] - 4, " ");
	printf("cycles/TOTAL%*s", __ps_cols[COL_CYCLESTOTAL] - 5, " ");
	printf("traps/TOTAL%*s", 2, " ");
	printf("   STACK     MEM (");
	print_int_readable(mem_total);
	printf(" total )\n");
	//printf("TIME (ms)%*s", __ps_cols[COL_TIMEMS], " ");
	//printf("CYCLES%*s", __ps_cols[COL_CYCLES], " ");
	//printf("CYCLES REL %%%*sCYCLES ALL %%\n", __ps_cols[COL_CYCLES_REL], " ");

	// Print columns and update running process counter
	ps_count_running = 0;
	col = __ps_cols + COL__Sz;
	t = __ps_tasks;
	i = 0;
	// TODO: rearrange columns so that we can use *ps_cols - *col; ++ps_cols; ++col;
	//       looks worse than *ps_cols++ - *col++ but results in less code as postincrements
	//       result in more code.
	while (++i < task_count) {
		if (*t) {
			// PID and PARENT
			printf(" %*d %*d", __ps_cols[COL_PID], t[TASK_ID], __ps_cols[COL_PARENT], t[TASK_PARENT]);
			// CMD
			printf("%*s%s %*s", __ps_cols[COL_PARENT], " ", (char *)t[TASK_CMD],
			       2 + __ps_cols[COL_CMD] - col[COL_CMD], " ");
			// State
			if (*t & STATE_WAITING && t[TASK_WAITSTATE] == WSTATE_SYSCALL)
				printf("S");
			else
				kern_print_task_state(*t);
			// TASK_PRIVS was TASK_PRIO
			printf("      %c    %2d  %3d%%  %3d%% ", prio_table[t[TASK_PRIVS]], t[TASK_NICE],
			       t[TASK_USAGE_T], t[TASK_USAGE_C]);
			printf(" %d%*s", t[TASK_DIFF_TIMEMS], 6 + __ps_cols[COL_TIMEINT] - col[COL_TIMEINT], " ");
			print_int_readable(t[TASK_DIFF_CYCLES]);
			printf("      ");
			print_int_readable(t[TASK_DIFF_TRAPS]);
			printf("   %ld%*s    ", t[TASK_TIMEMS], 5 + __ps_cols[COL_TIMETOTAL] - col[COL_TIMETOTAL], " ");
			print_cycles_readable(t[TASK_CYCLES_HI], t[TASK_CYCLES]);
			printf("  ");
			print_int_readable(t[TASK_TRAPS]);
			print_int_readable(t[TASK_STACK]);
			printf("    ");
			print_int_readable(t[TASK_MEM_ALLOC]);
			printf("\n");
            ++ps_count_running;
		}
		t = t + TASK__Sz;
		col = col + COL__Sz;
	}
}

void ps_do_real () {
	ps_real();
}

void ps_do_real_pure () {
	__c4_invoke((int *)&ps_real);
}

void ps () {
	time_refresh = __time();
	kern_tasks_export_update(__ps_kti);
	// Disable cycle interrupt so that printing is not interrupted
	kern_request_exclusive();
	ps_do_real();
	kern_release_exclusive();
}

int ps_init () {
	int i, *code;

	if (!(__ps_kti = kern_tasks_export())) {
        printf("ps: failed to export tasks\n");
        return -1;
    }

	__ps_tasks_max = __ps_kti[KTI_COUNT];
	__ps_cols_max  = 32;
	c4_plain = __c4_info() & C4I_C4;

	// TODO: memory corruption?
	if (!(__ps_tasks = malloc((i = __ps_tasks_max * TASK__Sz * sizeof(int) * 2)))) {
		//printf("ps: memory allocation failure\n");
		return -1;
	}
	// printf("ps: allocated %d bytes for tasks\n", i);
	memset(__ps_tasks, 0, i);
	if (!(__ps_cols = malloc((i = __ps_cols_max * COL__Sz * (sizeof(int) * 4))))) {
		//printf("ps: malloc for columns failed\n");
		return -1;
	}
	// printf("ps: allocated %d bytes for cols\n", i);
	memset(__ps_cols, 0, i);
	__ps_interval_time = 0;
    // printf("ps: tasks max=%ld, cols max=%ld, kti = 0x%lx\n", __ps_tasks_max, __ps_cols_max, __ps_kti);

	// Set static column sizes (these never change)
	__ps_cols[COL_STATE] = 1;
	__ps_cols[COL_PRIORITY] = 3;
	__ps_cols[COL_NICE] = 3;
	__ps_cols[COL_USAGE_T] = 3;
	__ps_cols[COL_USAGE_C] = 3;
	__ps_cols[COL_CYCLESINT] = 4;
	__ps_cols[COL_TRAPSTOTAL] = 4;

	prio_table = "-UK"; // NONE, USER, KERN

	// TODO: fixes the unknown interval display, but prevents cycles/s working on first run
	// Grab an initial listing
	//__ps_silent = 1;
	//ps();
	//__ps_silent = 0;

	// Patch ps_do_real
	if (1) {
	code = (int *)&ps_do_real;
	*code++ = __opcode("JMP");
	if (1 && __c4_info() & C4I_C4) {
		// Enable the pure function
		*code = (int)&ps_do_real_pure;
	} else {
		// Use the normal function
		*code = (int)&ps_real;
	}
	}

	return 0;
}

void ps_uninit () {
	free(__ps_tasks);
	free(__ps_cols);
	kern_tasks_export_free(__ps_kti);
}


#ifndef PS_NOMAIN
int main (int argc, char **argv) {
	int i;
	i = 1;
	while (i < argc) {
		if (argv[i][0] == '-' && argv[i][1] == 'w') ps_wide = 1;
		++i;
	}
	if (ps_init()) return -1;
	ps();
	ps_uninit();
	return 0;
}
#endif
