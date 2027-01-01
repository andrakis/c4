/* hvt.h -- the hypervisor's trace (pc/hv.c; docs/c4pc-hypervisor.md "The
 * trace"): what c4pc is doing for `vm`, a line each, kept in a ring in
 * memory (hvt_ring: `vm trace` reads it, as the debugger or a dump can),
 * and at level 2 written straight to COM1 as well, polled, with no lock a
 * stopped processor could hold. A line is
 *     hvt SEQ MS cK EVENT ...
 * its number, the real clock's ms, the processor it was done on. What
 * stops the PC (a CPU exception, plat_fatal) puts its reason through it,
 * then the ring's last lines and the heap on COM1 (hvt_fatal); processor
 * 0's tick says once when the machines' loops have stood for 10 s
 * (hvt_tick), the one sign of a wait that never ends.
 *
 * Levels (hvt_level: --hv-trace N, `vm trace N`): 0 none; 1 the ring (the
 * default); 2 the ring and COM1; 3 also the commands hvweb, vmtop and `vm
 * list` poll (below 3 they are only counted). A line costs a few hundred
 * instructions, and only commands and a guest's life make them. */
#ifndef HVT_H
#define HVT_H
typedef struct { char b[240]; int n; } hvl;
extern volatile int hvt_level;
void hvt_begin(hvl *l, const char *ev);          /* "hvt SEQ MS cK EV" */
void hvt_s(hvl *l, const char *s);
void hvt_n(hvl *l, i64 v);
void hvt_x(hvl *l, uint64_t v);                  /* 0x... */
void hvt_mb(hvl *l, uint64_t bytes);             /* "N MB" (KB below 1 MB) */
void hvt_heap(hvl *l);                           /* "; heap: low free N MB, largest N MB, high ..." */
void hvt_end(hvl *l);
void hvt_say(const char *ev, const char *s);     /* a line: EV S */
void hvt_fatal(const char *why);                 /* the PC stopping: WHY, then the ring's last lines and the heap on COM1 */
void hvt_tick(void);                             /* processor 0's tick: the stall watch */
void hvt_beat(int k);                            /* processor K's loop went round */
void pc_com1_raw(const char *s, int n);          /* pc.c: to COM1, polled, no lock */
#endif
