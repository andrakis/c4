/* soft.h -- a request the hypervisor cannot meet fails, and the PC goes on
 * (pc/hv.c; docs/c4pc-hypervisor.md "Failing softly", 2027-01-01).
 *
 * The user: "a `vm up` that couldn't be satisfied should have returned an
 * error and kept everything else running." c4pc's own way out of what it
 * cannot do -- xmalloc, xrealloc or xmalloc_arena with no memory, an MMU
 * fault nothing catches, all plat_fatal -- stopped every processor. Now
 * each piece of the hypervisor's work runs in a soft section of its
 * processor's, and plat_fatal inside one jumps back to it instead:
 *   SOFT_CMD    an hv command (vm, hvweb, a guest's kernel): it answers -2,
 *               and the hypervisor's books are put back as they were where
 *               the command only touches them (command_a)
 *   SOFT_START  a guest's start: what it attached is detached, what it took
 *               given back, and the start answers -2 (start)
 *   SOFT_SLICE  a guest's turn on a processor: that guest is stopped
 *               (status 70), the rest run on. A CPU exception in c4pc while
 *               it runs a guest's turn is caught here too (pc.c isr)
 * A section's blocks (pc/libc.c malloc, malloc_high; free takes them off)
 * are kept in its log, for its undo, up to SOFT_LOG; past that the rest of
 * a failed section's are left where they are (a leak, never a block freed
 * that something still points at). A section that ends well keeps what it
 * took: the blocks are the hypervisor's then, not its parent's to undo.
 * Outside every section -- VM 0's own machine, c4pc's boot -- plat_fatal
 * stops the PC as before: the control machine is the PC's, and without it
 * nothing can be asked of the hypervisor at all. */
#ifndef SOFT_H
#define SOFT_H
#include "../clib.h"
enum { SOFT_CMD = 1, SOFT_START = 2, SOFT_SLICE = 3 };
enum { SOFT_LOG = 512 };
typedef struct soft {
  c4_jmp_buf jb;
  int kind, id;                        /* SOFT_*; the command's number, or the guest's id */
  int lock;                            /* the device lock's depth at its start (eng_lock_mark) */
  int log_on, over, dead;              /* its blocks kept; too many to keep; failed already */
  const char *why;                     /* what failed (plat_fatal's message) */
  struct soft *prev;
  u32 n; void *log[SOFT_LOG];
} soft;
void soft_push(soft *s, int kind, int id, int log_on);
void soft_pop(soft *s);                /* ended well: its blocks are kept */
void soft_undo(soft *s);               /* failed: its logged blocks given back, then it is left */
void soft_fail(const char *why);       /* plat_fatal's: to the innermost live section, or back (none) */
int soft_fail_slice(const char *why);  /* pc.c's isr: to the innermost SOFT_SLICE, or 0 */
void soft_took(void *p), soft_gave(void *p);   /* pc/libc.c: a block taken, given back */
int soft_inject(void);                 /* pc/libc.c: 1 if this allocation is to fail (vm trace fail, a test) */
/* a section, entered: 0 at once, 1 when something in it failed (S's why says what) */
#define SOFT_TRY(s, kind, id, log_on) (soft_push((s), (kind), (id), (log_on)), c4_setjmp((s)->jb))
#endif
