# C4IX's MMU: paged virtual memory with protection in libjs

STATUS (2026-10-29): stages 1-10 built and committed on ix-mmu, measured
(section 12): translation, the user/kernel split, a space per task,
guard pages and read-only text (1-4); null reads, devices checked against
the task's tables, C4KE's text a page at a time (5); user addresses that
are not physical (6); swap, and the TLB kept right across CPUs (7); swap
kept by the host, which the kernel can read (8); a page at a time (9);
the TLB's shootdown by IPI (10); memory on demand, a clock over every
task's pages and the kernel's touches unpinned (11, 2026-10-30, on
c4ix-swap: section 11's "Memory on demand"). Fitted by the tests (cli.js --mmu,
createMachine's default, the browser checks' ?mmu=1) and while
developing; off by default in cli.js and the page since 2026-10-30, for
its cost (section 12). What is left is section 13.

STATUS (2026-11-21): all of it is merged into c4ix_and_toppings. Since
stage 11, section 11 has dated entries for which block a frame comes
from (2026-11-02), a table for a page coming back (11-03), load
control, compaction and the kernel at the heap's bottom (11-04), images,
stacks, arguments and small blocks that move, and the kernel's own
memory tidied (11-05), and a device's copy that reaches a page that is
out (`dmaSwapped`, 11-13). The MMU is still off by default for use.

STATUS (2027-01-02, plan-procspace P1-P6): every process has an address
space of its own, and hands out its own addresses. The model, in short
(each part in section 11 and its subsections):

- **Its space.** A process's directory and its books (`struct vspace`:
  each page's region, under leaves, mids, tops and a root), from the
  window's base above memory to its end: 512 GB at 64 bits where the
  machine walks three levels of tables (MMU_LEVELS, P5), else 2 GB at
  most; a 32-bit program's (plan-compat32) ends at 2 GB, its ints'
  reach. Threads share it; a vfork child uses its parent's until it execs.
- **The zone.** The window's first quarter, 64 MB to 1 GB, at the same
  addresses in every space: shared maps' objects, `-fpic` libraries' code,
  the slot pages, lent memory its owner gave up. Its pages' home is the
  zone's map, which is a kernel task's way into user addresses too.
- **Kernel mode** reaches the running task's addresses through its own
  directory (UDIR, written at each switch, P3), another task's by naming
  its space (`uspace_copy`) or by frame (mmap).
- **Loading.** What the kernel makes for a program it loads -- image,
  libraries' data, stack, arguments -- is made in the space the program
  will have (`mmu_load_into`); execve's new image has a new space, the old
  one freed at the CPU's next trap (P4).
- **fork** copies every region into the child's own space at the same
  addresses; a region and its copies count how many there are, and while
  there are more than one their pages neither go out nor move (P4).
  Most of it is copy-on-write (P7): the child maps the parent's frames,
  read-only, and a store takes a copy of its own.
- **Lending** (`umapfrom`, `umapfrom_pid`) maps another program's pages
  read-only at addresses of the borrower's own (P4, Q8b).
- **Swap, compaction and the devices** go by a page's home and a reverse
  map from frames to (space, address) (P3).

C4IX runs every task in one flat arena. Its protected mode (c4m's `mode`
register, `sys_pmviolation` in `src/c4ix/sys.c`) stops a user task from
running the host's IO opcodes, but not from storing anywhere: a wild
pointer in one program can write over the kernel or another program, and
the machine dies somewhere else, later. This document adds the other half
of protection: a memory management unit in libjs, page tables that C4IX
owns, and a page fault that kills only the task that took it.

The MMU exists only when the host fits it (`?mmu=1`, `cli.js --mmu`, the
Configuration dialog's Machine tab) and only does anything once C4IX turns
it on. Every other system -- C4KE, C4DOS, grin, bare programs -- never
sees it, and runs the interpreter loop it ran before, unchanged.

## 1. How libjs reaches memory today

`libjs/c4m.js` is a direct interpreter over one `Int32Array` (and a
`Uint8Array` view) of the arena. Registers are byte addresses into it.
The loop in `Machine.run` keeps `pc`, `sp`, `bp` and `a` in locals and
touches memory in these ways:

| what | opcodes | how |
|---|---|---|
| instruction fetch | every one, and the operand of LEA IMM JMP JSR BZ BNZ ENT ADJ LDL LDG PSHL PSHG LEAP IMMP STL JSRI JSRS | `i32[pc >> 2]`, no check |
| the stack | PSH, JSR, ENT, LEV, the binary operators (pop), POPA, _JMP, _ADJ, and the pushes of the fused opcodes | `i32[sp >> 2]`, no check |
| frame slots | LDL, STL, PSHL, JSRS | `i32[(bp >> 2) + n]`, no check |
| loads and stores through a pointer | LI LC SI SC LDG PSHG LIP ADDL JSRI | inline when aligned and at or above 0x1000, else `ld32`/`st32`/`ld8`/`st8` |
| block opcodes | MSET MCMP MCPY, READ (the disk controller writes the arena), PRTF and PUTS (read strings), FLT and FPU (arguments on the stack) | `sys()`, through `ld32` and typed-array methods |
| traps | `trap()` builds a 10-word frame below `sp`; TLEV reads it back | `i32[]` direct |

Below 0x1000 is the bus (`libjs/bus.js`): the null guard, the TLEV ROM
word, c4bb's device registers at 0x100, the opcode-name ROM at 0x200, the
display at 0x400, sound at 0x480, the CPU-local window at 0x800 with SMP.
Every access there takes the slow path already.

Hosts touch the arena too, by address: the disk controller writes what
READ reads, the display reads command rings and framebuffers and writes
its event ring, the sound card reads sample buffers, and the mailbox's
rings are the host's and the guest's at once.

So translation has to go in four places: the fetch, the stack and frame
accesses, the pointer loads and stores, and the block opcodes. Doing it in
the existing loop would put a table lookup and a compare on every one of
them for every guest, C4IX or not.

## 2. The decision that shapes the rest: the kernel runs untranslated

User mode is translated; kernel mode is not. That is MIPS's kseg0, or a
Linux kernel's direct map, taken to its simplest form: in kernel mode an
address is a physical address, and the kernel sees all of memory.

- The loop that runs in kernel mode is `Machine.run`'s loop as it is.
  C4IX's kernel, its trap handler, its scheduler and its kernel threads
  pay nothing. So does every other system, which never leaves mode 0.
- User mode gets a loop of its own (`runUser`, `libjs/mmu.js`), selected
  when the MMU is on and `mode` is 1. `Machine.run` looks once per call:
  `if (this.mmu && this.mmu.on) return this.mmu.run(...)`, then the MMU's
  dispatcher runs whichever loop the mode calls for until the budget is
  spent. The only places the mode changes are `trap()` and TLEV, and both
  are already on the loop's slow path (`sys()` and `boundary()`), so the
  switch between loops costs nothing per instruction.
- A pointer a task hands the kernel in a syscall is a pointer the kernel
  can use, as it always was. Through stage 5 C4IX mapped user memory at
  its own address (an identity map); since stage 6 user addresses are a
  window of their own, and kernel mode reaches them through the kernel's
  map (libjs's user window, section 11). Either way the kernel checks
  that the task may use the pointer (`uaccess`, section 8), as
  `copy_from_user` does. What a task can reach is decided by which pages
  its page table maps and how.

## 3. The page size: 4 KB

- The heap already aligns its regions to 4 KB (`boot.js`), and Linux and
  x86 use 4 KB, which keeps the explanations short.
- A 64 MB arena is 16,384 pages: a page table of 1,024 entries covers
  4 MB, so a task's image, stack and blocks touch a handful of them.
- Smaller pages would protect more finely but cost more table and more
  misses; bigger ones (64 KB) would make every guard page and every small
  task cost 64 KB, and would round user allocations, which C4IX makes by
  the thousand, up to a size that wastes the arena.

## 4. Page tables

Two levels, as on the i386: a virtual address is 10 bits of directory
index, 10 of table index and 12 of offset. Both levels are one 4 KB page
of 1,024 words, page-aligned, in VM memory. The kernel allocates, fills
and frees them (`src/c4ix/mmu.c`); the MMU only reads them, and sets the
accessed and dirty bits.

    PDE  31..12 the page table's physical page   0 P (present)
    PTE  31..12 the frame's physical page
         0 P  present            1 W  writable          2 U  user may use it
         3 X  user may execute   5 A  accessed (MMU)    6 D  dirty (MMU)
         9..11 left to the kernel (C4IX keeps its books elsewhere, below)

There is no NX bit to set: execution needs X, so data is not executable
unless the kernel says so. A PDE has no permission bits of its own; the
PTE decides. A page the MMU cannot use is one without P, without U, or,
for a store, without W, or for a fetch, without X.

The MMU's registers are a 64-byte window at 0x500, below the CPU-local
window and above the sound card; like the local window every CPU sees its
own. A guest finds the MMU by `__c4_info() & C4I_MMU` (0x80000) and never
pokes 0x500 otherwise, because on native c4m that address is memory.

    0x500 CTL     r: 1 if fitted, 3 if on.  w: 1 on, 0 off
    0x504 PTBR    r/w the page directory's physical address; a write
                  flushes this CPU's translations
    0x508 KSP     r/w the stack a trap from user mode switches to (0: none)
    0x50C FADDR   r   the last fault's virtual address
    0x510 FINFO   r   its kind: 1 read, 2 write, 4 fetch; 8 if the page was
                  present (a protection fault), 0 if it was not
    0x514 FPC     r   the pc of the instruction that faulted
    0x518 INVLPG  w   forget the translation of this virtual address
    0x51C FLUSH   w   forget every translation
    0x520 IOPM    r/w which of page 0's windows user mode may use (section 7)
    0x524 MISSES  r   translations filled since the last read (statistics)
    0x528 FAULTS  r   faults raised since boot
    0x52C MEMSIZE r   the arena's size, so the kernel knows what it maps
    0x53C WMODE   r/w the running task's word (plan-compat32): 32, its
                  words are 4 bytes and user mode is the 32-bit engine's
                  loop, on this MMU and its 8-byte tables; 0, the machine's
                  own. Only on a 64-bit machine that has the 32-bit engine
                  (c4pcw64.elf, c4pc-host64w): elsewhere a write of 32 does
                  not take, and it reads 0. A write flushes, as PTBR's
    0x5C0 DIRPAGES r/w the 64-bit tables' directory: 2, it is two pages in
                  one run, 1,024 entries of 2 MB, and the two levels reach
                  2 GB (C4IX's mmu_dir2: the window then goes above up to
                  1.75 GB of memory); else one page, 1 GB, as at reset.
                  Reads back 0x100 | the pages, a mark plain memory cannot
                  give. In a second window of its own, 0x5C0-0x5DF, after
                  the world's; a 64-bit machine's only. A write flushes
    0x5C4 LEVELS  r/w the 64-bit tables' levels (plan-bigva B2): 3, three of
                  512 entries, 9 + 9 + 9 + 12 bits, 512 GB (DIRPAGES does
                  not apply); else two, as at reset. Reads back 0x100 | the
                  levels. A write flushes. C4IX writes 3 at boot where it
                  takes (mmu_l3, plan-procspace P5), and a directory is one
                  page of 512 entries of 1 GB then
    0x5C8 VTOP    r/w with three levels, where user addresses end: a page
                  multiple, 0 (or past 512 GB) for the reach. Nothing at or
                  past it is mapped, for user mode, kernel mode (UDIR) or a
                  device. A write flushes
    0x5CC ASID    r/w the space the next PTBR is, 0-4095 (bits 0-11); with
                  bit 12 (ASID_FLUSH) that space's translations are dropped
                  first, as when the kernel gives the number to another
                  space. Once the kernel has written it, a PTBR write keeps
                  the translations past the arrays (section 5) of every
                  space, each under its own number; until then it drops
                  them, as before. Changing it clears the arrays, which are
                  no space's. INVLPG drops the running space's page, FLUSH
                  every space's. Reads back the running ASID

## 5. The TLB: a JS-side cache of translations

A page table walk is two loads and a handful of tests; doing it for every
access would be the whole cost. So each CPU keeps three `Int32Array`s, one
each for reading, writing and fetching, indexed by virtual page number.
An entry holds the physical address of the page, or -1 where the
translation is not cached or not allowed:

    v = x >>> 12; p = v < LIMIT ? rd[v] : -1;
    if (p >= 0 && (x & 3) === 0) a = i32[(p | (x & 4095)) >> 2];
    else -> slow path: page 0, an unaligned word, a fill, or a fault

The arrays cover the first 512 MB of virtual space (131,072 pages, 1.5 MB
a CPU): memory, and the user window above it (section 11); to 1 GB, or to
2 GB on a 64-bit machine past 768 MB of memory. On the 64-bit engine a
page above them is cached in a table of its own (plan-bigva B2): 4-way,
16,384 sets (65,536 pages), 1 MB a CPU, made on the first such page. Its
entries are tagged with a generation of the space's ASID (MMU_ASID), so a
switch keeps them; a flush of a space or of all of them hands out new
generations and touches no entry. It is seen only on the slow path, where
an access misses the arrays and the windows. On the 32-bit engines an
address above the arrays always walks, and C4IX makes none. A fill writes all three arrays from one PTE, so a page that is
read and written is walked once. Every fill is logged, so a flush puts
back -1 only where it wrote, not over all 131,072 entries: a context switch
costs the pages the outgoing task touched, typically tens.

The accessed bit is set on a fill, and the dirty bit on a fill for
writing (a page is not put in the write array until it is dirty, so its
first store sets D): what a swapper's clock needs (section 11), and
nothing on the hit path.

The arrays are what LI, LC, SI, SC and the fused global loads use. They
are cheap. What is not cheap, measured (section 12), is a compare on
every fetch and on every push and pop: c4 code is mostly those. So two
windows sit in front of the arrays, and the loop does not compare against
them on every access either:

- the **code window** is the page `pc` is in, and the next one when it
  follows in physical memory and may be run. The fetch reads through it
  without looking. The loop already stops at the top every so often, for
  the budget and the interrupt checks (`lim`); now it also stops when the
  instructions since the window was filled could have run off it -- each
  is 8 bytes at most -- and after every jump, call and return, which set
  `lim` to -1. A jump is maybe one instruction in six; a fetch is every
  one.
- the **stack window** is the run of pages around `sp` the task may read
  and write, contiguous in physical memory too. Pushes and pops do not
  look at it: each moves `sp` a word at most, so the same countdown covers
  them -- the top of the loop counts how many words there are between `sp`
  and either end, and ENT, ADJ, LEV and _ADJ, which move `sp` further,
  end the count. When `sp` is near an end the window grows by the next
  page, if that is the task's too. **If a word either side of `sp` is
  not writable, the instruction faults before it runs**: `sp` has left the
  stack (or run into the guard page), and the next push or pop would fault
  anyway. It faults too when the two words are on pages not next to each
  other in physical memory, which running again cannot mend: so the kernel
  keeps a stack one run, as it does code (section 11, the moves). That is
  the one place the MMU is not precise to the access; it
  is to the instruction, whose registers are as they were.
- Frame words (LDL, STL, PSHL, JSRS, LEV's two words) are at `bp` plus an
  operand anything could have written, so each is compared with the
  window, and goes through the arrays when it is outside.

A code window and an operand: an instruction whose opcode is the last word
of a page has its operand on the next. If that page is not mapped next to
this one in physical memory, the fetch faults (FINFO bit 4). The kernel's
loader never maps code that way: a region's pages are one run in memory
and one run of user addresses.

## 6. User and kernel; read-only and no-execute

`mode` is c4m's: 0 kernel, 1 protected. With the MMU on:

- Every trap enters kernel mode. On c4m and on libjs without an MMU,
  `__c4_trap` and DEBUG trap without leaving protected mode, which is why
  C4IX's user tasks yield through the syscall gate (`sched_yield`); with
  translation on, a handler running translated could not reach the
  kernel at all. The frame keeps the old mode, and TLEV restores it.
- A trap from user mode switches to the kernel stack in KSP before it
  builds its frame, as an x86 does through its TSS. Without that a task
  with a wild `sp` would have the trap frame written wherever `sp`
  pointed, into the kernel, by the trap that was meant to stop it.
- TLEV in user mode (a C4KE program's signal handler returning) cannot
  raise its privilege: it restores `pc`, `sp`, `bp` and `a` from the
  frame, but not the mode or the preemption interval.
- The opcodes that control the machine rather than the task -- CPUS,
  IPI, CWAK and C4CF -- trap as protected-mode violations from user mode,
  as ITH, SIGH and USLP already do.
- U, W and X are checked by the user loop's arrays, and user-mode block
  opcodes (MSET, MCMP, MCPY) translate a page at a time, so a `memcpy`
  into the kernel faults as a store would.
- What the MMU has to say about a page is P, U, W and X, and nothing
  else: read-only text and no-execute data are only the kernel mapping
  code without W and data without X (section 9).

## 7. Page 0

Page 0 is the bus, not memory, and a page table entry for it would have
to say one thing about the null guard, the ROM, c4bb's devices, the
display and the CPU-local window together. So page 0 is never translated:
user-mode accesses there take the slow path they always took, and the
**IOPM** register says what user mode may do there, as an x86's I/O
permission bitmap does:

    bit 0  read the ROM: the null guard, the TLEV word, the opcode names
           (the TLEV word, where trap frames return, runs whatever the
           IOPM says)
    bit 1  c4bb's device registers, 0x100-0x1FF
    bit 2  the display, 0x400-0x47F
    bit 3  the sound card, 0x480-0x4FF
    bit 4  read the CPU-local window (the shared libraries' data slots)
    bit 5  write it

At reset every bit is set, which is what user mode could do before there
was an MMU; a kernel takes away what it keeps. The MMU's own registers
are never user mode's, and nor is anything else in page 0. A user access
the IOPM refuses is a page fault like any other: a store through a null
pointer is now a fault and a kill, where libjs dropped it (and said so)
before.

C4IX gives every user task the display, the sound card and reading the
window. Not the ROM, since stage 5: a null pointer's read is a fault, as
its store is ("read of 0x00000004 (page 0, not allowed)"). The window is its own `struct cpu`, which a task
that could write it could make itself the kernel's idle task with.
c4bb's devices -- the drives, the heap's generations, RESET -- are for the
task that asks, by `SYS_IOPERM`, as on Linux: only `persist` does, to
stream changes to drive 1. A null pointer plus an offset is the commonest
wild store there is, and 0x100-0x1FF is where it lands.

## 8. Faults: a trap the kernel already knows

A fault raises the trap c4m already numbers SEGV (4), with the faulting
virtual address as its parameter; FINFO and FPC say what and where. The
saved registers are the faulting instruction's as it found them -- pc its
first word, sp before any pop -- so the instruction can be run again once
the kernel has mapped the page. A slow path in the user loop saves them
before it touches memory, and an opcode run in `sys()` (MCPY, the FPU)
that faults part way throws, and the loop raises the fault from the
registers it kept. C4IX uses that twice: a C4KE program that writes its own
code (C4KE's ps patches itself) has the page it wrote made writable and the
store run again (section 9); and a task that touches its own memory on
swap has it brought back and the instruction run again (section 11).

C4IX's trap handler (`sched_trap`) treats any other SEGV from a user
task as the end of it (`mmu_fault`): a line to the console and the kernel
log that says which task, what kind of access, at which address and pc,
and whose the address is -- the kernel's image, the kernel's heap, another
task (by name), the stack guard of a task, shared library code, page 0,
nobody's -- and whether it was mapped at all. A device's access at an
address the task gave it is the task's fault too ("a device's write to",
section 11):

    c4ix: task 12 (wild.c4r): page fault: write to 0x00002000 (the kernel's image, not mapped) at pc 0x0011a03c; killed

The task dies with SIGSEGV (`killsig` 11, which `waitpid` reports), its
parent's `wait` returns, the shell prints its prompt, and every other task
carries on. Without a trap handler (no kernel) libjs stops the machine
with the same facts.

A syscall given a pointer the task may not use gets -1 rather than a
fault, Linux's EFAULT: `uaccess(p, n, w)` and `ustrlen(s)` (`mmu.c`) walk
the calling task's own page tables. `sys_argsin` (`sys.c`) checks every
syscall's buffers, paths and vectors before it runs; write, read and open
look for themselves, since `sys_pmviolation` reaches them for a trapped
host opcode too; PRTF's format and PUTS's string are checked; and the C4KE
layer's calls that take or hand out memory check theirs, and hand back
copies in the program's own memory where its kernel would have handed it a
pointer into itself (`OP_VFS_GET`, `OP_VFS_NAME`, the task table export).

## 9. Address spaces and the context switch

An address space is a page directory and the page tables under it, made
on first use (`mmu_dir_of`) and freed with the task. Each user task has
one, and in it:

- its image's code, read and run (P U X), its data and BSS, read and
  written (P U W), its libraries' data, its stack (P U W, with a guard
  page below it that is never mapped), its argv and environment, and the
  blocks it allocates (`SYS_SBRK`, `malloc` behind protected mode);
- the code of the shared libraries it loads, mapped from the one cached
  copy (P U X), and the pages of `__c4_dbase` slots (P U);
- a page of its own to start in (P U X: below);
- nothing of the kernel's, and nothing of any other task's.

No page is both writable and executable. A C4KE program is the one
exception: C4KE's ps patches its own code, so a C4KE program (one that has
made a C4KE call, `ckabi`) that writes into its own code has the page it
wrote made writable, that page alone, and goes on. A C4IX program that does the same is killed.

**Lending** (`SYS_MAPFROM`, 245, libc4ix `umapfrom`). A compositor
draws what other programs made: the desktop shows a window's 8-bit canvas
by handing the display the program's framebuffer and palette (GUI_BLIT8),
which the display checks against the desktop's space (section 11). So a
task may map memory of a task it started, or one its tasks did -- the
window's shell's program -- read-only into its own space, at a view
address of its own, which `umapfrom` returns for the first byte (each
space hands out its own addresses, so the lender's is likely the
borrower's own memory). All the regions the bytes are in get one view, a
run of the borrower's addresses handed out for it and nobody's region
(`MMU_VRES` in its books), and asking again for memory already lent to it
returns the same view: the desktop asks at each draw. Since every program
may have memory at ADDR, `umapfrom_pid` (SYS_MAPFROM's third argument)
says whose: the program PID, or one PID started -- the desktop a window's
program, the Terminal its shell's -- where `umapfrom` takes any the
borrower started, and either needs just one to have the bytes. Some of the regions
lent already and some not, or lent with views apart, is -1. The region is
pinned, so it stays where it is, and leaves the borrower's space, the
view's addresses its books' again, when its owner frees it; a small
block's chunk is what is lent. The desktop borrows a canvas's memory
before it draws it.

A vfork child runs in its parent's space, with its own stack mapped into
it, because it is using the parent's memory until it execs; then it gets
its own. Each region remembers the space it was mapped in, so the child's
old stack comes out of the parent's when it goes. Kernel tasks have no
space: they run in kernel mode, and the switch to one leaves the last
user space loaded, which the next user task is often the owner of.

**Every user allocation is whole pages.** The heap hands out 8-byte
aligned blocks, so a task's block and the kernel's could share a page, and
a page is the unit of protection. So `umalloc` (`mmu.c`) takes `n + 4095`
bytes from the heap and uses the aligned pages inside: a **region**. Its
books -- which task owns it, where it is mapped, what kind it is -- are an
SL4B object of the kernel's, never a header in the pages, which the task
can write; and the kernel keeps a word per page of the arena, the region
there, which is how a free finds its region and how a fault knows whose an
address is. Small blocks come from slabs: a page of a task's own cut into
blocks of one size, 16 to 2,048 bytes, with a bitmap in the kernel's
object, so a compiler's ten thousand small mallocs cost the pages their
bytes need, not ten thousand pages. A free of something that is not one of
the task's own blocks does nothing (it freed the kernel's block before).

What the kernel makes for a task before the task exists -- its image, as
`c4r_load` reads it; its stack; its argv and environment -- is umalloc'd
and the kernel's until `mmu_adopt` gives it to the task and maps it, when
`task_spawn` has made the task, when vfork has, and after execve.

**The switch.** `loader_switch(n)`, which every switch already calls to
point the shared libraries' data slots at the incoming task, writes the
incoming task's directory to PTBR (`mmu_switch`), and its IOPM. The write
flushes this CPU's translations. Nothing else changes: the trap handler
runs in kernel mode, untranslated, whichever space is loaded, and the
TLEV that ends it enters user mode in the new one.

**The task shim.** A user task used to start in `task_shim`, kernel code
that read the task's constructors from its struct, ran them, called
main, ran the destructors and exited. User mode can do neither now, so
`mmu_user_entry` writes the same sequence, unrolled, into a page of the
task's own, as `boot.js` does for the machine's first program:

    ENT 0
    IMM 0; PSH; JSR ctor; ADJ 1         each constructor, in order
    LEA 3; LI; PSH; LEA 2; LI; PSH      argc, argv from the forged frame
    JSRS 4; ADJ 2                       the entry, from the frame too
    PSH                                 its result, under the rest
    JSR dtor                            each destructor, in reverse
    IMM SYS_EXIT; PSH; OPCD             exit(result)

`ck_signal_deliver` had a C4KE program's signal handler return to a word
of the kernel's holding TLEV; it returns to the ROM's TLEV word instead,
which user mode may run, and libjs's TLEV in user mode restores the
registers only (section 6).

## 10. SMP

`?cpus=N` (smp.js) and `?parallel` (par.js) give each CPU a Machine of its
own, and the MMU's registers and TLB are per Machine, as `mode` is. Page
tables live in the arena -- a SharedArrayBuffer on the parallel engine --
and a walk reads them with plain loads.

- Each CPU sets its own KSP to a kernel stack of its own at start-up
  (`smp_ap`), and its own PTBR at every switch it makes.
- C4IX changes a running task's space from that task's own syscalls
  (sbrk, malloc, spawn's argument copies), on its own CPU, with INVLPG;
  and frees a space only when its task is dead and off every CPU
  (`oncpu`). Swap (section 11) takes pages out of other tasks' spaces.
  Two ways a CPU could keep a translation of such a page in its TLB, and
  a shootdown for each:
  - A CPU that ran the task last, and switched to a kernel task, which
    leaves the last space in: each swap-out bumps a generation
    (`mmu_gen`), each CPU remembers the one it last loaded a space at,
    and `mmu_switch`, finding the space it is about to run already loaded
    from an older one, flushes first -- the one moment the translation
    could be used.
  - A CPU running the task now (stage 10): the page leaves the task's
    tables, the CPU is asked to forget (`mmu_shoot`) and sent an IPI,
    which arrives as a trap whatever its mask, and the trap's first thing
    (`mmu_trap_in`), before it waits for the kernel lock the swapping CPU
    holds, is the flush and the answer. Only then is the page copied out
    and its frame given up, so no store of the running task lands after
    the copy. A CPU anywhere but user mode is not waited for: it flushes
    on its way back (`mmu_trap_out`). The flags change by compare-and-swap,
    a fence, so each CPU sees the other's in the order it was written.
  - Nothing holds an IPI back while a handler runs, so one can land in a
    handler: before `sched_trap` has claimed it (`sched_intrap`, which
    comes after `mmu_trap_in`), even before its first instruction, or
    after the claim is let go on its way out. Such a trap interrupted
    the kernel while the CPU's task is a user task, which happens nowhere
    but in a handler, and it gets the flush alone (`mmu_trap_nested`).
    Served as a handler, it sent the task back to user mode at the kernel
    address it had interrupted, through its own frame. Under
    `b4ke -j 3` at 32 MB on four CPUs, c4sc was killed by "jump to
    0x0000ef20 (the kernel's image, not mapped)": that is `sched_trap`
    just past its call of `mmu_trap_in`. test-c4ix-swap's IPI_AT_TRAP=1
    holds every IPI until its CPU takes a trap, then delivers it before
    the handler's first instruction (c4m.js `ipiAtTrap`).
- The parallel engine's other CPUs ask CPU 0 for device work. The ask
  carries the asker's PTBR and its UDIR (par.js `K.PTBR`,
  `K.UDIR`), so CPU 0 checks and translates what the device is given
  against the asker's space, as the asker's own CPU would, and a refusal
  goes back to be raised there (`DMA_FAULT`).

## 11. Addresses that are not physical, devices, and swap

**User addresses** (stage 6, 7). User mode's addresses are a window
(UWIN) above memory, and none is physical. It runs from its base to 1 GB,
256 MB at the least (plan-bigva B1: 768 MB under 256 MB of memory, 512 MB
under 512 MB; before, always 256 MB) -- on a 64-bit machine that walks
three levels of tables (MMU_LEVELS, plan-procspace P5), to 512 GB, at any
memory size, with each space's end there (MMU_VTOP), a 32-bit program's at
2 GB -- and one program's data may be half of it, 256 MB at the least
(`--data-max MB` at boot says otherwise). It
starts at 0x10000000 where
memory fits below 256 MB, else from the next 256 MB boundary past its end
(`mmu_wbase`: 512 MB of memory, 0x20000000; 1 GB, 0x40000000), up to
memory of 1792 MB, the window ending by 0x80000000, since an address is
an int and the kernel tells a user address by its being at or above the
window (on the 64-bit word, 768 MB, the end at 1 GB, which two levels of
tables cover; with three, any memory, where 32-bit programs are refused if
the window starts at 2 GB or more: `--all-memory` past 1792 MB). An allocator of its own hands them out a run of pages
at a time (`mmu_valloc`), so a region keeps its user address while its
memory moves. Its books are a space's (`struct vspace`, plan-procspace
P1, P4): each page's region, in leaves of 16 pages under mid blocks of
4 MB (with how many of their pages are handed out) under tops of 256 MB,
in blocks of 64 tops (16 GB) under a root of 32 (512 GB: plan-procspace P5),
each made as a page under it is first used and kept until the space goes
(`vroot`; the window's zone all made at boot), where the next search starts
(`vnext`) and the space's pages (`npages`): a few hundred bytes to a few
KB for a process. Each process has its own (`MMU_VS(t)`, made with its
directory), with its regions in them, a fork's copies among them, and
hands out its own addresses: two spaces may each have a page at one
address, and only the owner's books say whose a region at a user address
is (plan-procspace P4). A region keeps the books it is in (`urgn.vs`), and
the books their directory (`vspace.dir`). Every task's pages are at their
own user addresses in the task's space, and named there alone (its home,
below). Below every space's own addresses is **the zone**, a quarter of
the window (of what is below 2 GB, where the window starts there: a
32-bit program's end), 64 MB at least and 1 GB at most (`MMU_ZPAGES`; its
books, made whole at boot, are 2.1 MB at the most at 64 bits), at the same addresses in
every space and handed out by the window's books (`mmu_win`) alone: a
shared map's object, a library's `-fpic` code (moved there once the
loader knows it is, `umalloc_tozone`), the slot pages, and lent memory
its owner gave up (`mmu_lent_keep`, moved to an address of the zone's).
Their pages' home is the zone's map (`mmu_zdir`, a directory of its own;
until plan-procspace P4 the kernel's map, `mmu_kdir`, mapped every user
address there was). A space's books count its own pages handed out
(`vspace.used`, from `lo` to `top`), and `/proc/meminfo` says, of the
reading process's space, the KB of addresses left and of the longest run
of them (`space` and `spacerun`, `mmu_room`; the run's search passes a
table not made, and a mid block none or all of whose pages are handed
out, at once). A program that sizes its memory by what is free needs
them where it has fewer addresses than memory: a 32-bit C4IX of 512 MB
has 384 MB past the zone, and perl's cc gave c4sc a `-C` of three
quarters of what was free, 375 MB, which stopped for want of addresses
as its heap grew. What the kernel makes for a task that is not a user
task yet -- a program being loaded, its stack, its arguments -- is made in
the space it is going to have: `task_spawn_priv` and execve make that
space first (`mmu_space_new`), the kernel's allocations go into it while
the program loads (`mmu_load_into`: their addresses from its books, their
home its map), and the task takes it (`mmu_space_take`). An execve's new
image is in a new space; the old one goes whole, with the stack the
handler stood on, at the CPU's next trap (`mmu_retired`), or once the
last region in it has gone (a thread's stack whose task is not reaped). Kernel mode, which
runs untranslated, reaches a user address through the directory in each
CPU's **UDIR** register (0x534; libjs's user window, `c4m.js kpa`) as
readily as its own: since plan-procspace P3 that is the running task's own
directory, written at each switch beside PTBR (`mmu_switch`), and for a
kernel task, or a task whose space could not be made, the zone's map.
What the kernel reaches that may not be the running task's it reaches by
frame: mmap's own reads and writes of a shared map's object, or of a page
it made for itself (PROT_NONE), from whoever writes the file (`mm_wb`,
`mm_fill`, `mm_put`, through `mmu_kva`); another task's memory
(`uspace_read`, `uspace_write`) by its home -- or, for a page out on swap,
through that page's own space in UDIR for that moment (`mmu_kreach`,
`mmu_kreach_end`). Before P3 UDIR was always the kernel's map, the same
on every CPU; now a device that
kernel mode hands a user address goes by the UDIR of the CPU at it (libjs:
`arena.js kudir`, the machine at the devices, or the asker's that par.js
passes; c4pc: the asking CPU's own machine, par.c), not by one all CPUs
share -- which was the last one written, another CPU's task's space, and
a file read on CPU 1 landed nowhere (test-c4ix-smp, the root archive).
The loop's inline loads and stores
stop at the window; `ld32` and the rest, `cstring` and the block opcodes
take it. So a pointer a task passes in a syscall is one the kernel follows
as it always did, and nothing in its syscalls changed; and an address the
map does not have is a bug in the kernel, which halts the machine there
("libjs: the kernel used user address ..., which nothing is at").
A fork's copies share their parent's addresses, each in its own space
(below, "fork").

The kernel's own handles on user memory stay physical addresses -- what
the loader writes an image through, what `ufree` frees -- and what it hands
user mode is the user address of its memory (`mmu_uva`): the loader
relocates a user task's image to them (`loader_uva`), and so its entry,
constructors, destructors, libraries' data and slots; argv and the
environment's pointers; the forged frame, which `mmu_adopt` rewrites; the
entry page; a vfork child's stack; what `umem_alloc` gives. A region is
found by either (`mmu_rgn`). Memory too big for a window above it keeps
the identity map, and no swap; with three levels of tables there is none
(plan-procspace P5). On the 64-bit word with two levels that is memory past
768 MB, and there user memory stays below 1 GB, as far as two levels of
tables reach: a block the heap would give past it is refused (malloc
then returns 0), the tables are never asked for an address past it, and
an access there is a SIGSEGV (plan-bigva B1a, until the window always
sits above memory). (Until c4pc gave C4IX all of a PC's memory
that was anything over 256 MB, and a VM booted with 512 MB showed no
swap, and System Monitor asked for the MMU to be enabled.)

**Devices** (stage 5). Every device that reads or writes guest memory at
an address it was given goes through `arena.dma`, `dmaRead`, `dmaWrite` or
`dmaCstring`: the display's event ring, framebuffer and BLIT8 sources, the
sound card's samples, the drives' buffers, names and directory lists, the
UART's and the console tap's buffers. While a user task's load or store is
at a device, the task's MMU is the arena's `dmaCtx`, and the range must be
the task's to read (and write), one run of memory, or the task takes the
page fault it would have taken itself, with FK_DMA in FINFO:

    c4ix: task 14 (wild.c4r): page fault: a device's write to 0x00002000 (the kernel's image, not mapped) at pc ...; killed

-- an IOMMU's check. Given by the kernel, an address is found the way the
kernel finds it (the window). The display's ring keeps the space that
attached it, for the frames the host drains on its own, and the host drops
the ring when its page in that space is not the one it was: the kernel,
which cannot tell whose space a ring is in (every space has its own
addresses, and every user task may attach one), detaches it at a region's
release only where the ring is in the zone (plan-procspace P4). A page a device
is given the address of is **pinned**: the host sets PTE_PIN (0x200) in
the entry of the space it walked -- the task's own for its access, and
kernel mode's (UDIR, the running task's) for the kernel's -- which is the
page's home (plan-procspace P3, P4), and swap leaves it alone, so the rings and a
framebuffer's run never move under the devices that hold them. A copy a
device makes there and then, a page at a time (`arena.dmaRead`,
`dmaWrite`: a drive's buffers, BLIT8's picture), pins nothing, and nor
does an access the device was refused. (Until stage 11 a page the kernel
had used through the window was pinned too, and so, until the fix below,
was every page a drive had read or written: a program that wrote a
drive -- `persist` unpacking the root archive onto drive 1 -- had nearly
all its memory pinned, and in 12 MB it and the loading screen put each
other's last few pages out for ever.)

**Swap** (stages 7-10). User memory is frames (stage 9): the pages of
heap blocks, each block taken for one region and its frames that
region's until swap puts a page out; then the frame is free for any page
coming back, and a block's record counts its frames in use wherever they
are mapped; a block with none in use goes back to the heap (`mmu_fput`).
When the heap has no block for a region, or there is no frame for a page
coming back, files' cached bytes go first, since they are on the host
already (docs/c4ix-design.md, "The root archive, read where it is kept":
`vfs_reclaim`), and then pages of idle tasks go out to **the host's swap** (stage 8,
devices.js `SWAP_ADDR`, `SWAP_CMD`: a page to a numbered slot, up to 256
MB, memory beyond the arena, forgotten with the machine; on threads in
shared memory, which every CPU reaches itself, libjs/sswap.js), and their
frames are free. A page put out stays in its space, not present, its
slot in the entry (`PTE_SWAP`, 0x400): libjs's window reads and writes
the host's copy there, so the kernel finds the page's bytes even
if it follows a pointer into it that it never checked. A device given
such a page by the kernel (a drive's read into a task's buffer) copies
to and from the host's copy too (arena.js `dmaSwapped`). Until
2026-11-13 it stopped at the first page that was out, and the drive
still said it had read the whole buffer: persist's one 4 MB read of the
root archive, in an 8 MB machine, left the buffer as zeros.

Which go (stage 11, below; until then the largest idle block of a task
no CPU was running, never the asking task's): pages of what tasks asked
for (`umem_alloc`, not their images, stacks or arguments), not pinned,
chosen by a clock. A task that touches a page that is out takes a page
fault, and `mmu_fault` brings it back into any free frame, with up to
fifteen after it that are out too, at the same user address, and returns
to the instruction, which runs again. A syscall given a pointer into one
brings it back as it checks the pointer (`uaccess`, `ustrlen`). On SMP,
allocation takes the kernel lock when memory is short (`mmu_short`: seven
eighths of the heap used, or a page gone out since), since swap runs
only under it.

**Memory on demand** (stage 11). Until stage 11 a program could not have
more than the heap had in one piece: a block was a heap block, and swap
could only make room by putting out *other* tasks' blocks. At 45 MB with
the MMU on, Rise of the Triad's 8.3 MB zone failed with 10 MB free (the
largest run 5.3 MB) and nothing idle to put out; one big program alone
has nothing to swap against. Now:

- **A block a task asks for has no memory** (`mmu_lazy`). It is user
  addresses, and for each page a slot of swap's that the host has never
  written, which the host gives back as a page of zeros (devices.js
  `swapOp`: IN of a slot it has no copy of fills the frame with zeros; a
  kernel store through the window makes the copy). So a page's first
  touch is a page fault like any other, and comes "back in" to a frame of
  its own, from wherever one is, sixteen pages at a time. No block needs
  one run of memory, and a task may ask for more than the machine has --
  up to swap's 256 MB, the window's size -- and holds what it uses.
- **The frames** of those pages come from heap blocks of 256 frames (a
  MB; sixteen where the heap has no MB in one piece), while the heap
  keeps a sixteenth for the kernel's own (`mmu_roomy`); past that, from
  pages put out. Any frame serves any page, so a block's free frames are
  as good as a new block's. The blocks come from the heap's **top**
  (`SWAP_CMD` op 5, heap.js `setHigh`: the highest free range that fits,
  or a second bump pointer down from the end), and the kernel's own
  blocks from its bottom, as they always did: the two grow toward each
  other. Taken from anywhere, sixty-four KB at a time, the frames of the
  root archive's unpack left the heap 323 holes between the RAM files,
  none over 2.5 MB, and ROTT's image could not be read in; from the top,
  the same unpack leaves one free run of 17.5 MB. Each frame knows the
  user address it holds (`mmu_fva`).
- **Which block a frame comes from** (2026-11-02). A program's own
  block -- its image, its stack, one the heap had in one run when there
  was too little room to page in -- has free frames where its pages went
  out, and they used to serve the next page anyone wanted, first of all:
  `mmu_fput` puts a block at the head of the free list. A page of the
  shell's, persist's or the desktop's that came in then kept the block --
  all of it, 6.4 MB for a compiler's arena -- after the compiler had
  gone, and a block of single frames that had emptied went back to the
  heap instead. After a failed build in the browser `free` had 0 KB in
  blocks of single frames and 20 MB more "other". Now `mmu_ftake` takes
  a frame of a block of single frames first, of those the one with the
  most frames in use (so the emptiest drain and go back whole), then a
  new block, and a program's own block's free frames only when there is
  neither. A program's block that outlives it, kept by frames lent to
  other pages, becomes a block of single frames when the program goes
  (`mmu_release`): its free frames serve first, and `mmu_freeblock` may
  move what is left out of it when the heap wants a run. Room to page in
  (`mmu_pageroom`, which says whether a big block may be memory on
  demand) counts the free frames of programs' blocks too: they are
  lent when there is nothing else.
  - *A record's pool flag.* `mmu_cnew` never set `pool`, and a block's
    record from the heap may be a freed block's: a program's block that
    came back as a "block of single frames" had its bytes taken off
    `mmu_poolbytes` as it went, which went to -100 MB once blocks of
    single frames were common. Room to page in went with it, and every
    big block was refused as memory on demand.
  - *The heap's biggest free block* is `SWAP_CMD` op 6 (heap.js and
    sheap.js `largest`): `/proc/meminfo`'s `largest`, and what `free`
    compares with what is free to say the memory is in pieces.
  - *Swap's lines* are four a second of the machine's clock, the rest
    counted and said as a number: a build bigger than memory put 645
    lines in the 64 KB log, and the line that said why a compiler could
    not have its arena (`umem_alloc`'s "no memory for a block") was gone
    before anyone looked.
- **A table for a page coming back** (2026-11-03). A page that comes in
  is mapped in its task's space, which may need a table there that it has
  not got yet, and a table is a page of the kernel's heap (`mmu_page`),
  taken 16 at a time. Under swap the heap's memory is frames, in pieces:
  `innerbench -Tln 40` in 32 MB (forty c4m's, each with C4KE in it) had no
  run of 16 pages left, its pages came in with no table to map them, and
  the fault that followed could not make one either and killed the task --
  "page fault: write to ... (task inner-kernel, not mapped)", 52 of them,
  with 256 MB of swap free. A table now comes from a block of two pages
  where there is no run of 16; and where there is not even that, pages
  are put out to make one (`mmu_pte_out`, through `mmu_kalloc`). Pages
  move then, so that is done only where no frame is held across it: a
  page coming in makes its table before it takes its frame
  (`mmu_pagein`), and a fault on a page that is in with no table makes
  one before it maps it (`mmu_fault`, which looks again whether the page
  is still in). A fault that still cannot have one says so ("no memory
  for a table to map it in"). Measured: all forty benchmarks complete,
  no task killed.
  - *A lock is the CPU's, not the task's* (`klock_take`, sched.c), which
    the change above brought out: `test-c4ix-mmu` failed on one CPU, the
    root archive's unpack killed at its first write ("the kernel's, for a
    task being made"). A klock taken again on the CPU that holds it is had
    at once, and on one CPU it is nothing at all; and a kernel task -- one
    that holds a lock outside the trap handler -- was preemptible. init
    was switched out halfway through `mmu_valloc`'s scan of the window;
    the unpack's malloc was given a page there; init went on from where
    its scan stood and gave a new task's image the same page. Found by
    watching the window's books from libjs (`mmu_vpg`, `mmu_vbits` and
    `mmu_vnext` between runs of 2,000 cycles): a log line in the kernel
    moved the timing, and the failure with it. Outside the handler a lock
    now masks preemption while it is held, as `sched_lock` does (the
    kernel lock, which `sched_lock` takes, keeps its plain spin).
- **Fifty, and what forty leave behind** (2026-11-04). In the browser,
  `innerbench -Tln 50` stopped the machine, and after `-Tln 40` `free` said
  19 MB free and nothing more than 1.1 MB of it in one run, the programs
  all gone. Five things:
  - *Load control* (`mmu_balance`, from every trap). Fifty c4m's want
    more memory between them than a turn of the round robin leaves them:
    each one's pages were out before its turn came round again, every turn
    went on bringing them back, and nothing finished -- 446,000 pages in
    and out in six minutes of the machine's time, one CPU in `mmu_clock`
    and the others spinning on the kernel lock. That is thrashing, and the
    answer is the old one: run fewer. Over each 250 ms of the machine's
    clock the cycles spent bringing pages back (`mmu_bringin`) are weighed
    against those the busiest CPU ran (`sched_busiest`): more than half, and a
    task is *held* -- not run
    (`sched_mine`, `smp_kick`), so its pages go out as the clock finds them
    unused and the others have the memory; less than an eighth, or a task
    done, and the one held longest is let go; held 30 s, it is let go
    anyway, and if paging is still too much another is held in its place,
    the one let go longest ago. Never the last task that could run, a task
    with a window on the display (a GUI ring), a favoured one (nice), or
    one with a signal to take. Held 5 s, the held took turns too fast:
    each one let go brought its pages back, which held another, and with
    18 held nothing finished either. Weighed against what the clock said a
    CPU had (`klog_cpms`), it worked on simulated CPUs, where the clock is
    right, and not on threads, in the browser, where a CPU that says 400 MHz
    runs a fraction of it: paging that took all it had looked like a twentieth,
    nothing was held, and `-Tln 50` never finished (47 minutes, 2,400 pages a
    second). `test-c4ix-loadctl` has four programs of 16 MB in 32 MB, on
    threads. Measured: `-Tln 50` all fifty done in
    304 s, at most six held at once; `-Tln 40` 193 s, as before.
  - *An image's, a stack's page with no table* (`mmu_fault`). A region
    given to a task is mapped in its space when it is given (`mmu_rmap`),
    and a table that could not be had there left pages unmapped, which
    only a heap block's fault mended: one c4m in forty was killed "not
    mapped" in its image. Any page of the task's own region, or of a
    shared library's code, that is in memory and not in its space is
    mapped at its fault now, a table made for it as above; never a stack's
    guard page. And a task's directory, made when it becomes a user task
    (`mmu_adopt`, `mmu_dir_out`), may put pages out to have its page: one
    that could not be had was the kernel's own empty directory, and the
    task's regions were mapped in that.
  - *Tables' blocks back to the heap* (`mmu_page_free`). A block of 16
    table pages whose pages are all free again is freed: kept, the blocks
    forty programs' tables took -- from the middle of the heap, where
    frames had filled the rest -- cut its free memory into pieces after
    they had gone. The zone's map's tables (the kernel's map's, until
    plan-procspace P4), which are never freed, come from blocks of their
    own (`mmu_kpage`), most of them taken at boot: a 128th of memory, 64
    tables in 32 MB, the whole window.
  - *Compaction* (`mmu_compact`, when a task is done). A block of single
    frames goes back to the heap only with its last frame, and a page
    coming back takes whichever frame is free: the desktop's and the
    shells' pages after a crowd had gone were a few to a block, 60 blocks.
    The emptiest block whose pages the others have free frames for has
    them copied there (`mmu_move`, never out), and goes back; then the
    next, while one fits.
  - *The heap merges what small blocks give back* (heap.js and sheap.js
    `consolidate`). A small block freed stays on its class's list, kept
    for one of its size, and the lists of a heap that had been busy cut
    its free ranges between them: after `-Tln 40`, 735 of them, 71 KB, kept
    20 MB free in 126 pieces. When a block cannot be had otherwise, and
    when `free` asks for the biggest, every list goes back to the ranges,
    merged with its neighbours.

  Measured, all five: after `-Tln 40`, 26.4 MB free and 26.1 MB of it in
  one run (it was 5.2 MB under node, 1.1 MB in the browser), "other" 2.8
  MB as before it ran, not 4.6. After `-Tln 50`, 15.2 MB of 26.4: what
  cuts it is 57 KB of the kernel's slabs for the tasks beyond forty-odd,
  taken from the heap when the kernel's arena was full (`kmem_spills`),
  from wherever it had room then, and kept, as slabs are.
- **The kernel at the heap's bottom, programs at its top** (2026-11-04). The
  kernel runs untranslated, so what it allocates stays where it lands; what a
  program has is behind the MMU, and can go anywhere. After `-Tln 40` free
  memory was 7 to 16 MB in one run of 26, by the luck of the timing: of all the
  kernel's blocks above 5 MB, two kept it in pieces, a slab of 4 KB and the
  bits of a block of frames, 32 bytes.
  - *A block's books in the block* (`mmu_cnew`). A block of frames is its pages
    and a page less a byte, so there are 2 KB of slack before or after them that
    nobody else can use. Its record and its bits go there.
  - *Programs' blocks from the top* (`mmu_raw`, as `mmu_fnew` already did). From
    the bottom, a program's image and stack were below whatever the kernel took
    while they lived: the slab for the fortieth program went 23 MB up, the lowest
    room there was, and stayed when they had gone. The heap's bottom is the
    kernel's now, and free memory is the room between the two.
  - *The kernel's for good, low* (`mmu_klow`, for a slab that spills out of the
    arena). When that room is gone a block of frames below where the heap would
    put it is emptied, its pages moved or put out, and the heap asked again.
    Not on the light path, where another CPU's free may be taking the region a
    page belongs to.
  - *What is left moves up* (`mmu_raise`, from `mmu_compact`). A block made when
    the heap was full is wherever there was room, and the last one left has no
    other to go into. With room above it, a block just big enough is taken there
    and its pages copied.
  - *What cannot move:* code shared with other spaces, a page a device has used
    (`PTE_PIN`), and whatever the kernel itself allocated. Without an MMU nothing
    can move: a slab's objects are named by raw pointers everywhere, and all there
    is, is room to spare in the arena.

  Measured, on threads at 400 MHz: `-Tln 40` 24.8 MB of 26.4 in one run, `-Tln
  50` 24.8 of 26.3. On simulated CPUs `-Tln 50` 19.2 of 26.3: a slab went where
  the heap could give it, above images and stacks that could not go. A price: with
  23 MB of RAM files in 32 MB (no drive 1 to keep them on) `cc` could not load
  c4sc, 3 MB free in two pieces with a 68 KB chunk of the shell's between them,
  where it had just fitted before.
- **Images, stacks, arguments and small blocks move too** (2026-11-05). They
  were what still held free memory apart: one long-lived program started late sat
  where it landed. The kernel knew them by the memory's address (`t->stack`,
  `t->img_code`). From `mmu_adopt` it knows them by their user addresses, which do
  not change and which it reaches through its map as readily, so what is behind
  them can be copied (`urgn.canmove`), and `mmu_raise` and `mmu_klow` may take
  any block whose pages can all move.
  - *They may move, but not go out.* The kernel uses an image, a stack and
    arguments between one trap and the next, and could not bring them back when
    there is no room. `canout` stays as it was. So fifty `c4m`s with their 264 KB
    stacks need that much memory: in 32 MB with the desktop, four or five of
    `-Tln 50` say "out of memory starting /bin/c4m" and the rest finish.
  - *Code moves whole.* The machine reads an opcode and its operand with one
    offset (section 5), so an opcode that is a page's last word wants the next
    page next to it in memory, or the fetch faults (`MMU_FK_SPLIT`). A page of
    code copied alone broke that: the first sign was c4sc "jump to ... not mapped"
    at a pc 4 below the address. `mmu_canmove` refuses code of more than a page,
    and a block that is one region of code is moved all together (`mmu_wholeof`,
    `mmu_wholeup`, sharing `mmu_rerun` with `mmu_contig`).
  - *Stacks move whole too.* The stack window (section 5) is one run of memory
    with a word either side of `sp`. A stack copied a page at a time had each
    page in a free frame of whichever block was fullest (`mmu_ftake`), so two
    that follow each other were seldom next to each other. When `sp` came to rest exactly on such a
    boundary, the window could not be made: libjs faulted on a page that was
    there, the kernel found it there and ran the instruction again, and it
    faulted again. `test-c4ix-movable`'s mover a took 9.8 million traps in one
    instruction under `PARALLEL=0`, while b and c finished, and whether it
    happened turned on where its frames fell (a `printf` added or taken away hid
    it). So `mmu_canmove` refuses a stack of more than a page as it does code
    (`MMU_WHOLE`), a stack's block moves whole, and `mmu_rerun` leaves the guard
    page out of the space.
  - *A fault that has already been answered* (`mmu_fault`). A CPU moving a page
    takes it out of the space while it copies, holding the kernel lock. A CPU that
    faults on it waits for that lock, and finds the page back. It forgets what it
    knew of the page (a fetch that found nothing leaves "cannot run there" behind
    it until `INVLPG`) and runs the instruction again. Not for `MMU_FK_SPLIT`,
    which running again cannot mend: that retry made a -j 3 build in 32 MB stop
    dead, every CPU faulting at one address for ever.
  - *The light path stands aside* (`mmu_still`). A program's malloc and free take
    no kernel lock, so a page being moved could be the one a malloc is clearing.
    Whoever moves pages sets `mmu_moving` and waits for each CPU's
    `sched_lightcpu` to clear; the light path sets its word and then reads
    `mmu_moving`, so one of the two sees the other. The wait is bounded, because a
    CPU on the light path can be waiting for the kernel lock this one holds, and
    the caller goes without.
  - *Out of memory is not "no such file"* (`ck_spawn`). When `/bin/c4m` could not
    be had, the kernel went on to try `/bin/c4m.c4r`, which is C4DOS's build, and
    it ran under a C4IX program's name until it failed on `write`. It stops now,
    saying why. And a desktop boot stops as well if the root archive's unpacker
    cannot even start (`vfsload`): that is as much "does not fit" as running out
    part way.

  Measured with `test-c4ix-movable` (three programs checking their code, globals,
  deep stacks, small blocks and arguments each round, while big ones come and go
  beneath and above them), and in the page at
  `?mhz=400&cpus=4&mmu=1&mem=32&system=c4ix` with the desktop: `-Tln 40` finished
  in 107 s with 22.4 MB in one run of 24.0 free, `-Tln 50` in 129 to 153 s with
  13.6 to 17.2 MB in one run of about 24, none killed. That stayed as it was once
  idle, until the kernel's own memory was tidied too (the next entry). Under node,
  without the desktop, `-Tln 40` left 22.2
  MB of 26.4 in one run and `-Tln 50` 24.6 of 26.3, and an in-C4IX `b4ke -B -j 3`
  in 32 MB took 3,400,500 simulated ms, against 3,342,611 before. Each block of
  code moved costs a shootdown and a copy of the whole of it; the fast paths'
  numbers (`docs/c4ix-design.md`) did not move.
- **The kernel's own memory, tidied when tasks have gone** (2026-11-05). What
  was left in the middle after fifty was the kernel's. A dump of the heap after
  `-Tln 50` in the page, each block marked with who allocated it, showed 4 KB slabs
  of `urgn` records (one a program's regions) at 3 MB, 4 MB, 9.9 MB and 11 MB, and
  8 KB blocks of page tables among them: taken from the heap when the arena was full,
  above programs that have since gone. Tasks, vnodes and open files were not there.
  Nothing asked for a slab back when its objects were freed, so memory stayed cut
  up until a reboot. Now when a task has gone (`mmu_gone` sets `mmu_tidying`), a
  second or more later and when no kernel task wants to run, a trap calls `mmu_tidy`.
  - *Slabs go back* (`sl4b_tidy`, sl4b.c). For each cache with slabs out of the
    arena, the free objects are counted against their slabs. From the highest slab
    down, a slab with every object free goes back to the heap. In a cache whose
    objects can move (`c->moves`, so far `urgn`), a live object is copied to a free
    one lower down, the arena's first, and `mmu_rmove` tells everything that names
    it: the owner's region list and cached pointers (`t->urgns`, `t->uchunk`,
    `t->uslab`), its space's `vpg` (`struct vspace`), `mmu_pg`, `mmu_lastin` and `mmu_runr`. At most 256 are
    moved at a time, and enough stay free that the next allocations do not take a
    slab straight back. The free list is rebuilt lowest first, so what comes next
    is low too. Nothing here costs `sl4b_alloc` or `sl4b_free` anything.
  - *Page tables move* (`mmu_tables_tidy`). A user table in a block of its own moves
    to a free page lower down, or a new block lower down, then the directory entry is
    changed, its CPUs told (`mmu_shootdown`), and the old page freed. A table block's
    record (`struct tchunk`) now lives in the block's slack when there is room, where
    the 16-byte records were little walls of their own.
  - *Why objects are moved, not read through a handle.* A pointer read through
    another pointer costs an extra load at every use, on paths this kernel has spent
    a great deal of work shortening, and would mean rewriting every use of a task,
    vnode and region. Living in the user window would need the MMU, and a `kpa` walk
    for each. Only `urgn` moves, because what names a region record is a short list
    that can be fixed from here. `struct task` and `struct vnode` do not: raw
    pointers to them are on kernel stacks. Their slabs go back when they are empty,
    and when they are not they stay where they are.
  - *Without the MMU.* Programs cannot move: their addresses are their memory's.
    What can be done is to keep them apart. A program's image, stack and blocks now
    come from the heap's top (`umem_block`, with `SWAP_HIGH`), the kernel's memory and
    files from the bottom, so what is left when programs go is not in their middle.
    The slabs are tidied the same way, with no records to move. What this cannot do,
    and without the MMU nothing can:
    - a program that stays where it landed, started when the top was full, cuts free
      memory until it exits;
    - a task, vnode or open file alive in a slab keeps that slab;
    - with several CPUs `SWAP_HIGH` is one flag for the machine, so an allocation on
      another CPU between its set and clear goes to the wrong end (seen: a file's
      64 KB among the programs). It is a placement hint, never a wrong result, and
      nothing moves it back without the MMU;
    - native c4m has no high placement: there it all goes bottom up, as it did.
  - *`vfs_unlink` kept a directory's vnode* for good: 2,600 directories made and
    removed left 218 slabs behind. It is freed now, unless a task's `cwd` is it.
  - *A slab that could not be had* (`mmu_klow`). In the page, a first `-Tln 40` had
    11 of its 40 killed: "mmu: 4 blocks emptied for the kernel's 4112 bytes, now at
    0x00000000", then C4KE's "unable to allocate kernel sig handler". `mmu_klow`
    tried four blocks, lowest first, and since images and stacks may move but not go
    out, with no free frame those could all stay full while a block of ordinary pages
    further up would have made the room. With nothing yet it now drops cached files'
    bytes and goes on through every block. This came with moving images and stacks,
    not with tidying; `-Tln 40` passing before was luck.

  `test-c4ix-tidy` runs threads, simulated CPUs and no MMU. A big program holds the
  heap, a file is written among the programs, 2,600 directories and 5,000 regions (with
  the MMU) take slabs out of the arena, and they go, but for 200 regions kept by a
  program that goes on checking them. The slabs must come back but for what is still
  in use, then all of them; records must have moved; the program and the file must not
  be able to tell; and free memory must be in one piece. `/proc/meminfo` has
  `spilled`, the slabs out of the arena.

  In the page at `?mhz=400&cpus=4&mmu=1&mem=32&system=c4ix` with the desktop, largest
  free of free, KB:

  | | before | after |
  |---|---:|---:|
  | `-Tln 40` | 22.4 of 24.0 MB | 22,486 to 22,694 of about 23,900 |
  | `-Tln 50` | 13.6 to 17.3 of about 24 MB | 22,694 of 24,143 |

  and without the MMU, `mmu=0&mem=64`, against 20.9 MB of about 59 before:

  | | under node | in the page |
  |---|---:|---:|
  | `-Tln 20` | 57,154 of 59,045 | 53,053 to 53,329 of 58,997 |
  | `-Tln 20`, again | | 51,205 of 58,869 |
  | `-Tln 8`, in 32 MB | | 25,600 of 26,229 |

  It holds for a run or two, and without the MMU it slowly gives ground, as what stays
  among programs stays. What the MMU's numbers lack is the desktop's own blocks and
  kernel memory at the bottom.

  Under node, without the desktop, `-Tln 50` left 24,772 of 25,810 KB and `-Tln 40`
  20,408 of 25,526, measured as the last program left. Fifty `c4m`s in 32 MB are still
  past what fits: one run with a build alongside had one task killed, "no memory
  for a table to map it in", wanting 8 KB in one run with nothing able to go.
- **Two races on the light path** (2026-11-04). A program's malloc and free
  take no kernel lock (`sched_light`), and a big block's come here. An
  in-C4IX `b4ke -B -j 3` in 32 MB had a c4sc killed "not mapped" at the first
  page of a block just given to it: 512 pages with slots, and the first
  page's entry in the kernel's map empty. `test-c4ix-lazyrace` has four
  programs allocate, write, check and free blocks of 2 to 64 KB at once.
  - *A table made twice* (`mmu_pte`). Two CPUs with blocks in one 4 MB of
    the kernel's map each found it had no table and made one, and the second
    put in over the first lost what the first had written there: always a
    block's first pages. The table goes in under `mmu_ulock` now, looked at
    again there, the spare going back to its list. This is what the test
    and the build were hitting.
  - *Addresses given back too soon* (`mmu_release`). A block's user addresses
    went back to the window before its entries in the kernel's map were
    cleared, so another CPU's malloc could have them, and the first CPU then
    emptied that block's entries and freed its swap slots, which could cost
    a program its memory without a fault. They go back last now. The test
    did not separate this one out: it failed with this fixed alone, and
    passes with both.
- **The clock** (`mmu_clock`) is a hand that goes round memory's frames
  (plan-procspace P3; before, the window's pages), each in use the page
  the reverse map says it is (below, "A page's home"). A page used since
  the hand last passed (PTE_A, set in its space's entry as the MMU fills a
  translation) has its bit cleared and its translation forgotten,
  so that a use sets it again, and is passed over; the first page not
  used since goes. Any task's -- an idle one's, one another CPU is running
  (which forgets it first, by IPI), and **the asking task's own**: one
  program bigger than memory pages against itself. Never the sixteen
  pages a fault is bringing in, nor a page a device has used. A page
  comes in marked used: the instruction that wanted it has not run yet,
  and one that wants two pages would otherwise put the first out to bring
  the second in, for ever. The pages after the one a fault wants come in
  with it only into frames that are free (`mmu_fget`'s EVICT): when memory
  is short, a page a program may never touch is not worth one it will.
- **A block opcode goes on from its fault** (libjs mmu.js `block`). MSET,
  MCMP and MCPY in user mode run a page at a time, and a page that is out
  stops them part way. Run again once the page is in, the same instruction
  -- the same CPU, space, pc, stack and operands -- goes on from the byte
  it stopped at rather than its first. A game's `memset` of its 9 MB zone
  is one MSET: from the first byte each time, it would need every page of
  the zone in at once, and with fewer frames than that it brought each in
  only to put out one it needed again. Doom at 36 MB went on like that for
  95 billion cycles.
- **The kernel's touches no longer pin.** libjs's window (c4m.js `kpa`)
  looks a page up at every load and store, and reads and writes the
  host's copy of one that is out, so a page may move between two of the
  kernel's accesses: a `read` into a game's zone no longer keeps it in
  memory for good, as it did when every page the kernel had used was
  pinned. A device's use still pins (`arena.dma`): a device may keep
  what it was given, and the display does.
- **A device that wants one run** -- the display's event ring, attached
  by the desktop from user mode -- faults on a block whose pages are
  frames from anywhere (FK_DMA). The block is made one run then
  (`mmu_contig`): a heap block of its size, each page copied or brought
  into its place at the same user address, and the access runs again.
  The device then pins it. ("its 16 KB at 0x... made one run of memory,
  for a device" in the kernel's log.) Only the owner's own access is
  rescued so, and only while no page of the block is lent or pinned:
  moving those would leave a borrower's map, or a device, on the old
  frames. A refused access pins nothing (mmu.js `dmaPhys` pins once the
  whole range has passed), so the ring's first try does not stop its
  block being made one run.
- **A borrowed picture is read a page at a time.** The desktop draws a
  windowed game by borrowing its canvas and palette (SYS_MAPFROM) and
  handing the display their addresses (GUI_BLIT8), which it reads at the
  desktop's word. The display read the picture as one run, which the
  canvas, a block whose frames come from anywhere, was only by chance;
  and the borrower's fault, unlike the owner's, has no `mmu_contig`. So
  the desktop was killed -- "a device's read of 0x... (task doom, not
  allowed)" -- with Doom in a window at 32 MB on four CPUs, where in a 16
  MB page the frames had happened to come out in order. BLIT8 now reads
  the picture a row at a time and the palette whole, each through
  `arena.dmaRead`, a page at a time, each page checked against the space
  at it as before (gui-device.js `blit8`;
  `libjs/tests/test-desktop-doom.mjs`).
- **One run of memory**, when the kernel needs one -- an image as the
  loader reads it, a region for an image or a stack (`mmu_raw`), a big
  buffer (`mmu_kalloc`) -- is made by freeing frame blocks whole
  (`mmu_reclaim`): of the blocks whose pages can all go, the one with the
  fewest in use, its pages moved into free frames of other blocks
  (`mmu_move`, a copy and no swap at all) or put out where there are
  none, and the heap is asked again, until it has the run or nothing more
  can go.

Faults are the same fault, whatever brought the page out (swap, or never
having been touched), and the same path brings it in; a page fault that
finds no frame even after the clock has gone round twice kills its task
("its memory ... is on swap, and there is no room for it"). The log says
what went out a MB of one block at a time, and what came back in when
the block changes: a program bigger than memory puts pages out at every
fault, and the log is 64 KB. A page's first touch is not news, and is not
logged (PTE_ZERO, 0x800, marks a page whose slot was never written).

Swap's registers are its own, so a program that drives the drives itself
(`SYS_IOPERM`, persist) and swap never come between each other's stores,
and nothing is left on a drive.

`libjs/tests/test-c4ix-swap.mjs`: one task alone takes half as much
again as the whole machine (72 MB of a 48 MB one), fills it and finds
every word, its own pages out and back; then as one 72 MB block, set by
one `memset` and copied by one `memcpy`, every word again; then, with the heap's free
memory read from its registers, two holders take a third of it each and
sleep; a hog takes six tenths, which only swap can give it; while a
holder's page is out, the kernel reads it
from the host's copy word for word; pages come back sixteen at most at a
time; all three find every word as they left it; and the host keeps none
of their pages once they are gone. With CPUS=2 the holders spin, and the
log has pages going from a task another CPU was running, which forgot
them first.

### A page's home, and the reverse map (plan-procspace P3, P4)

What says where a page of a region is, is its home (`mmu_home`): the
entry of the space the region is mapped in, its owner's -- a fork's
copy's is its child's -- or, for what no one space has (a shared map's
object, a library's code, a region nobody owns any more), the zone's
map's (`mmu_zdir`), and for a region made for a task that is not its yet,
the map of the space it is made in (`MMU_NDIR`); a small block's slab's
page is its chunk's.
The entry has its frame, mapped; or, out on swap or never touched, not
present with its slot (`PTE_SWAP`, and `PTE_ZERO` for a page never
touched); or, not present and no slot, the frame of a page that is not to
be mapped (a stack's guard page, a map's page that is PROT_NONE, a page
taken out of its space while it moves); and `PTE_PIN` where a device has
used it. A region made for a task is nobody's until it is given
(`mmu_give`, `mmu_rmap`): its tables in the owner's space are made first
(no memory for them, and it is not given), its frames or, for a lazy
block, its slots then move into them -- made in the owner's space already,
as almost every region is, they are there, and only its flags change --
and it is in its owner's books.
Swap, the faults, the moves and the frees all go by the home: whether a
page is out (`mmu_isout`), the slot it comes back from (`mmu_pagein`),
whether it was never touched (`mmu_bringin`), whether a device holds it,
an mmap page's state (`mmu_mapstate`, `mmu_mapsplit`), what goes back with
a region (`mmu_frames_release`, `mmu_mapdrop`: a region leaving its space
keeps its entries not present, naming its frames and slots, until the
CPUs running the space have forgotten them, `mmu_unmapkeep`).

Kernel mode reaches the running task's memory through its own directory
(UDIR, above), so the engine finds a page of it that is out by the slot
in the task's own entry (`kswap`), and a device's use pins that entry
(`kernel_phys`, and the entry of the space a device walked: `dma_phys`,
`mmu.js dmaPhys`). A shared map's object page is pinned in whichever view
a device used it through, so swap and compaction look at every view's
entry before they take it (`mmu_objunmap`). (Until plan-procspace P4 the
kernel's map had every page's state too, the same word, and
`mmu_homecheck` compared the two.)

A frame's page is named by the reverse map: its user address
(`mmu_fva`) and the books its region is in (`mmu_fvs`), which `mmu_frgn`
turns into the region. The clock goes round memory's frames by it, and
compaction finds the page of each frame of a block it empties
(`mmu_movable`, `mmu_empty`, `mmu_wholeof`), whichever space it is in.

### fork: copies at the same addresses

**Copy-on-write** (plan-procspace P7). Most of a fork's copy is the
parent's frames, not copies of them (`mmu_cowcopy`): a heap's blocks, an
image's data, its arguments, and code nobody has made writable. Each such
frame is mapped in both spaces read-only, counted (`mmu_fref`: how many
regions hold it past the first), and where the region may be written,
marked `PTE_COW` (0x100, the bit the engines knew as `PTE_ALIAS`, which
they look at only with `MMU_TDIR` set). A store to one -- the task's own,
a device's, or the kernel's for it (`uaccess` for writing, `uspace_copy`)
-- takes a copy first (`mmu_cow`): the copy is made while the frame is
nobody's to write, and the last holder of a frame has it to write. A page
never touched is a slot of the child's own (`PTE_ZERO`). What must be one
run of frames or may not move is copied at the call, as below: a stack, a
C4KE program's code (which it may write), a chunk of small blocks (its
slabs name frames), a private map, a block a device has pinned or another
task borrows. While a fork's copies live their pages neither go out nor
move (`mmu_forked`), so a shared frame's reverse map may name any holder;
one that names a space whose copy has gone is emptied (`mmu_fputv`), and
that frame stays where it is until its region goes. PostgreSQL's idle
connections, each a fork of the postmaster, came to 4.3 MB each where they
were 37.4 (pgk5.sh, 32-bit, -m 512: the server alone 44 MB where it was
205). What follows is the copy the rest is.

`fork()` (`SYS_FORK` 273, `sched_fork`, `task_fork`, `mmu_fork`) gives the
child a copy of all of its parent's memory at the parent's addresses: its
image (code too, since C4DOS's programs and C4KE's may write theirs), its
stack, arguments and environment, its libraries' data and slots, and every
block it has allocated, small and big. Only the shared libraries' code is
the same frames in both. The copy is made at the call. Each region's copy is one run of frames where the heap has
one (`mmu_mhigh`, as `mmu_raw` takes them), else a frame a page. Code and
stacks are one run or nothing: an opcode and its operand are read with one
offset (5), so for them room is made as for a program's image (`mmu_raw`:
cached files dropped, pages put out), they are copied before the rest,
which could take the last run's frames, and where there is none to be had
`fork()` fails with ENOMEM and the parent goes on. (Until 2026-12-17 they
too were copied a frame a page, and the child was killed at the first
instruction across a page's end: `make test-c4ix-forkrun`.) A page
the parent has out on swap comes in first. A page it never touched
(`PTE_ZERO`) is zeros in the child and stays untouched in the parent.
While it is copied the parent's pages stay where they are (`TF_NOPAGE`).

Each copy is a region of the child's, in the child's books and mapped
and named in the child's space alone, at the parent's addresses
(plan-procspace P4): a syscall that follows the child's pointer reaches
the child's copy through its own space (UDIR), and swap, the movers and
the frees go by its home like any other region's. A region and its copies
count how many of them there are (`urgn.fk`), and while there are more
than one, neither the copy's pages nor the parent's go out or move
(`mmu_forked`, in `mmu_canout` and `mmu_canmove`), as before: a
child that ends soon -- most do, at an exec -- had its pages and its
parent's moved up the heap at every other task's end (forktest on threads:
41 blocks moved where 3 had been, and the heap's use not flat). Blocks are freed by their task
(`utfree`), by its books. (Until P4 the copies were a ring, `urgn.alias`;
the kernel's map had one of them and marked their pages `PTE_ALIAS`
(0x100), and the host took the running task's own frame there from each
CPU's **TDIR** register (0x538). The engines still have TDIR and the
bit; C4IX writes neither.) Memory
lent to another task (`SYS_MAPFROM`) is found by the borrower's
descendants' books, and refused where two of them have it (a fork's
copies) or the borrower has something of its own there.

A vfork child, a thread, or a task with threads gets ENOSYS, and so does
every task without the MMU, where there is one heap and no second copy
at the same address. libc's `fork` returns -1 with errno set. `forktest`
(`src/c4ix/libc/tests/forktest.c`, in `make test-libjs` and
`test-c4ix-smp`) checks the copies, pipes across a fork, waitpid, exec,
grandchildren, a block freed on one side and kept on the other, and 200
forks that leak nothing.

### mmap

`mmap`, `munmap`, `mprotect`, `msync` and `madvise` are one call,
`SYS_MMAN` (302: `src/c4ix/mmap.c`, plan-mmap.md), with an operation and
a record of six words. libc's are Linux's (`sys/mman.h`, Linux's numbers),
and so is what they do, but for what is said below. A task's maps are
pieces: a run of pages with one file (or none), one offset, one PROT.
munmap, mprotect and MAP_FIXED split them where their ranges start and
end. They are the root task's (a thread's maps are its leader's, a vfork
child's its parent's), on `t->umaps` in address order, and
`/proc/N/maps` lists them in Linux's form (the maps alone: not the image,
the heap or the stack).

**Under the window** (the MMU on, memory under `MMU_UWIN_LAST`: every
c4pc, the ISO, the page):

- **A page at a time.** A map is a region of its own (`urgn.map`,
  `mmu_mapregion`): user addresses, no memory, and in its home an empty
  entry for each page, neither present nor out. A fault on one, or a
  syscall's pointer into it (`mmu_fetch`), asks mmap.c what the page is to
  the task that touched it (`mm_pgflags`: its PROT as the entry's bits, or
  none: a hole) and has a frame filled for it (`mm_pgfill`: zeros, or the
  file's bytes, read there and then with the kernel lock held). A map
  costs what is touched of it, and may be bigger than the memory.
- **PROT is kept to.** The task's entry for a page has the page's PROT, so
  a store to a read-only page, a touch of a PROT_NONE one, or a jump into
  one is a fault that is refused, and the task dies of SIGSEGV; a syscall
  given such a page gets EFAULT. `mprotect` rewrites the entries
  (`mmu_mapprot`), with a shootdown. PROT_EXEC is ENOTSUP: an opcode and
  its operand are read with one offset (section 5), and a map's pages are
  frames from anywhere.
- **munmap leaves holes.** A page munmap took is empty again
  (`mmu_mapdrop`: its frame and slot back), and a touch of it is refused.
  The region goes with its last page. MAP_FIXED and MADV_DONTNEED make
  their pages anew. munmap of pages that are not the caller's maps is
  EINVAL (Linux ignores them); a private MAP_FIXED is only over the
  caller's own private maps, which it replaces, and a hint without it is
  not followed.
- **A private map's pages are the task's**, as a heap block's: they go out
  to swap and come back (`mmu_pagein` maps them with their PROT), and
  move. fork copies them (`mmu_copy`: a frame a page, a hole none, each
  page its PROT); a map of a file has every page read in before the copy
  (`mm_prefork`), so that a page not touched yet reads the file in the
  child too.
- **A shared map is one object of its file's.** Each file mapped shared
  (and each `MAP_SHARED|MAP_ANONYMOUS` map) has one region that is nobody's
  (map 2, `mmu_objregion`), at one range of window addresses for the whole
  file, rounded up to a MB, and every process's shared map of it is a view
  of it at the object's addresses. So two maps of the same range of a file
  are at the same address, in one process or two, and another process's
  map of the file there too: Linux's are at different addresses. The
  object's frames are in the zone's map once, and each task's space has
  them as it touches them, with its own view's PROT. So every process sees
  every other's stores at once, a fork's child has views of its parent's
  objects (not copies), and `read()`, `write()`, `ftruncate`, `fsync` and
  `sync` see and change the object itself, whoever maps it. An object
  goes with its last view, its changed pages written to its file first.
  An object holds a run of its file's pages (`mblk.off0` on): most from
  the file's start, but a file may have more than one, never two holding
  the same page, so each page of a file still has one address. A view past
  an object's end grows it, into the addresses after it where they are
  free (`mmu_objgrow`; a new object leaves 16 MB of the window's next
  addresses alone after it, `MMU_OBJGAP`, so that there usually are); where
  they are another's, or another object of the file is in the way, the
  map is ENOMEM, and so is one the zone has no addresses for: objects are
  made in the zone (plan-procspace P4), 64 MB to 1 GB.
- **MAP_FIXED with MAP_SHARED** makes the object at the addresses asked
  for: at free addresses, or over the caller's own private maps, which go
  (a region split where the range starts and ends, `mmu_mapsplit`: a
  shared file mapped into part of a PROT_NONE reservation). At the file's
  pages' own address it is a view of them. Past the zone those addresses
  are the caller's own: the object takes them in the window's books (no
  other such object may have them) and in each viewing space's books
  (`mmu_viewat`), so that the space hands none of them out while it views
  it; another space that has memory of its own there cannot view it
  (ENOMEM). EINVAL where the file's pages are at another address already,
  where the addresses are another's, or where a fork's copies share them.
- **An object's pages go out and move** as a task's do, with every space
  that has one told. The object keeps a list of its views (each task's
  pieces of it, `mblk.views`, kept as views are made and go, with the
  kernel lock held), and the clock and the movers, which run with it held
  too, walk it (`mm_viewtask`, `mmu_objviews`): a page used in any view
  since the hand last passed stays, its PTE_A cleared in all; else every
  view's entry is saved and emptied, each space shot down, and then the
  frame is put out (`mmu_objout`) or copied, and a moved page's entries
  written again with its new frame (`mmu_objmove`). A shootdown that fails
  puts every entry back, and the page stays. A fault in any view brings
  it back and maps it there; the others map it as they touch it. A page
  mapped in more than `MMU_OBJVIEWS` (32) spaces, or in one of a task that
  may not page now (TF_PAGEOK), stays in memory, and dmesg counts the
  first (once a thousand). What changed in a page is its sum's to say, not
  its D bits, so a page that went out and came back is written back as one
  that did not. A file's clean pages go to swap like the rest, but
  where swap is short (under a quarter of its slots free,
  `mmu_swapshort`) they are given back instead: `mm_shed`, at a trap's
  start at most every 10 ms, 64 at a time, a hand going round the objects'
  pages. A page no view has used since the hand last passed, and that is
  as its file has it, has every view's entry emptied and its space shot
  down, is looked at once more (a store between the two would show), and
  goes; the kernel's entry is empty, and its next touch reads it from the
  file. Only there: the kernel reaches a page that is out through the
  host's copy, but a dropped page has none, so it must not go where a
  syscall has a pointer into it in hand -- and no syscall does at a
  trap's start (every syscall holds the kernel lock for its trap, one that
  waits is run again and checks its pointers again, a read or write's
  steps check each step, and the light path's malloc and free never touch
  a map). Not where swap has room: bringing a page back from swap is a
  copy in the host's memory, reading it from the file a disk's read.
  That pace is the machine's clock's, and nothing paces a task reading
  through a map: one that reads faster fills swap, and its next fault
  finds no frame and nothing that could go out for one. Then the fault
  itself gives 64 back (`mm_shednow`, the hand going round every object's
  pages twice at most), from the same place -- the task's own fault is a
  trap from user mode, taken with the kernel lock; a device's is not, and
  does without -- and tries again; before, the task was killed, "no memory
  for its map's page" (test-c4ix-mmapswap at 64 bits on 2 processors,
  2026-12-24). A page whose file cannot be read -- the disk refuses, or
  the kernel has no memory to read it through -- is not had either, and
  the same is done; it was left as zeros, with a sum that called them the
  file's, and the map read wrong (ext2's reads took a 128 KB buffer, even
  for a page: now what the read needs, halved down to a block where the
  heap has no such run, as its writes'). `/proc/meminfo` counts them (`mapdrops`, all of them;
  `faultdrops`, those a fault gave back; `mapreads`, the pages of shared
  file maps read from their files), and c4pc-host's `--swap MB` makes a
  machine's swap small enough to see it (`make test-c4ix-mmapswap`).
- **A device's touch** of a map's page that is not there (a blit from a
  mapped buffer) is a fault like the task's: the page is made, or brought
  back, and mapped in the task's space, which the device walks.

**Without the MMU, or with no window**, a map is made at the call: a block
of the task's memory, whole pages from a page, filled when it is made --
zeros, or the file's bytes read in (`vfs_pread`). So it costs its whole
length at once, and one bigger than the memory there is fails with
ENOMEM. PROT is kept, not enforced. Shared maps are a copy in each
process: what one stores another sees once it is written back and read.

**Written back.** A shared map's changed pages go to its file at `msync`,
`munmap`, exit (`task_zombify`), `execve`, `fsync` and `sync`
(`vfs_sync`), and before a `read()` of the file reads them. A page's sum
of its words, taken when it was filled or last written, says whether it
changed; only those are written, a run at a time through a description
made for it (one kept open to write would hold a disk's file in RAM for
as long as the map lasts). A page never touched is as its file is, and
is not looked at. A `write()` of the file puts what it wrote into its
shared maps, and `ftruncate` makes what they had past the new end zeros.
Past a file's end a map reads zeros (no SIGBUS), and nothing past it is
written back.

`free()` of a map does nothing: its region is mmap.c's, not the heap's
(`umem_free` leaves it), and `munmap` still takes it back.
A map of a pipe, a socket, a terminal, `/proc` or a host file is ENODEV;
`/dev/zero` is an anonymous map. `madvise(MADV_DONTNEED)` makes a private
map's pages as they were made again; the other advice is taken and does
nothing; `mlock` and `munlock` are 0. A read or write handed memory that
is not the caller's gets EFAULT (the kernel's -14: libc4ix's `read` and
`write` say -1, and libc's errno says why). `pread` and `pwrite` are
libc's: an `lseek` there and back.

`mmaptest` (`src/c4ix/libc/tests/mmaptest.c`) prints what Linux's mmap
does (`mmaptest.txt`, made with gcc); `make test-c4ix-mmap` holds C4IX to
it at 32 and 64 bits: without the MMU (the cases with a child left out),
and with it on one processor and two, every case; `make test-c4ix-mmapjs`
under libjs's cli.js, with the MMU and without. `make test-c4ix-mmapswap`
maps a disk's file bigger than the memory (48 MB on a 32 MB machine at 32
bits, 80 MB on 64 MB at 64), on one processor and two: private, shared,
two readers while a third fills memory, written whole and synced, and a
view's stores put out and synced from another process's view.

## 12. Measurements

Everything here was measured on helios (node v26.5.0), under the build
lock, with `libjs/tests/bench-mmu.sh` and `bench-desktop.mjs`: C4IX booted
by `cli.js -m 64`, unpaced, a scripted session each. The games' times are
their session's less the boot's, which every session starts with (`wait
4`, the root archive unpacked).

**Baseline**, before anything here changed (c4ix_and_toppings, ea6ba82):

| workload | session | cycles | M instr/s | the workload alone |
|---|---|---|---|---|
| boot, root archive unpacked (`wait 4`) | 6.19 s | 1,282,662,077 | 216.1 | |
| tar the root archive into /tmp | 12.20 s | 2,572,975,291 | 213.7 | 6.01 s, 1.29G cycles |
| Doom, demo3 timedemo | 53.44 s | 12,678,455,070 | 237.9 | 47.25 s: 2,173 frames, 46.0 fps |
| Wolf3D, demo 1 timedemo | 28.79 s | 5,963,519,835 | 208.3 | 22.60 s: 1,214 frames, 53.7 fps |
| ROTT, demo 4 timedemo | 21.74 s | 4,773,282,411 | 221.1 | 15.55 s: 609 frames, 39.2 fps |

**Stage 1** (one address space, every page the user's), the same
sessions, the plain loop and then `--mmu`:

| workload | without the MMU | with it | |
|---|---|---|---|
| boot (`wait 4`) | 6.32 s | 7.57 s | +20% |
| cc builds and runs mandel.c | 10.02 s | 13.19 s | +32% |
| tar the root archive into /tmp | 12.63 s | 14.31 s | +13% |
| Doom demo3 | 54.32 s | 72.00 s | +33% |
| Wolf3D demo 1 | 28.65 s | 37.06 s | +29% |
| ROTT demo 4 | 22.67 s | 27.64 s | +22% |
| boot to the desktop (bench-desktop.mjs) | 6.41 s | 8.40 s | +31% |

**Final, stage 4** (f0d52ab: an address space per task, guard pages,
read-only text, no-execute data, the IOPM), `bench-mmu.sh` and
`bench-mmu.sh --mmu`:

| workload | without the MMU: session, M instr/s | with it: session, M instr/s | the workload alone, without / with |
|---|---|---|---|
| boot (`wait 4`) | 6.24 s, 216.5 | 7.95 s, 170.5 (+27%) | |
| cc builds and runs mandel.c | 9.94 s, 219.7 | 13.10 s, 167.7 (+32%) | 3.70 s / 5.15 s |
| tar the root archive into /tmp | 12.48 s, 214.3 | 15.55 s, 173.3 (+25%) | 6.24 s / 7.60 s |
| Doom demo3 (2,173 frames, checksum 01914fe7 both ways) | 53.85 s, 236.8 | 76.80 s, 165.9 (+43%) | 45.6 fps / 31.6 fps |
| Wolf3D demo 1 (1,214 frames) | 28.41 s, 212.3 | 36.70 s, 164.4 (+29%) | 54.8 fps / 42.2 fps |
| ROTT demo 4 (609 frames) | 22.34 s, 216.8 | 27.50 s, 176.3 (+23%) | 37.8 fps / 31.2 fps |
| boot to the desktop (bench-desktop.mjs) | 6.56 s, 230.9 | 8.67 s, 176.1 (+32%) | |

Without the MMU nothing moved: the same sessions run at the baseline's
rate (216.5 against 216.1 M instr/s for the boot, 236.8 against 237.9
for Doom), within the noise of a machine other sessions share. The
cycles are up 1-3%, which is the kernel's log and the boot's report
doing their work, not the interpreter. The plain loop is the one that
ran before, chosen once per `run()`.

With it, on helios, the sessions cost a fifth to two fifths more. Doom
pays most. Part of that is stage 3: with one address space (stage 1) it
took 72.0 s, against stage 4's 76.8 s, since every switch to another task
and back loads another page directory and empties the TLB (section 9).
The code window covering a whole program's text (stage 4's libjs change)
took Doom from 78.3 s to 76.1 s on the stage-2 kernel.

**In the browser** (`libjs/tests/web-c4ix-mmu.mjs`, over CDP in the
Windows machine's Chrome 158, against the page served from helios,
`?system=c4ix&persist=0&fast`, the better of two boots each, timed from
the page's load to the desktop saying it runs on the display): 11.8 s
without the MMU, 11.6 s with it, at about 100 M instr/s either way. The
page's boot is mostly not the interpreter's work -- the disk read lazily
over the network, the display, the worker's round trips -- and V8 on that
machine pays 3-5% for the checks (below), so the MMU does not show there.


**Final, stage 7** (42c00f7, with ix-kmem merged: a space per task, user
addresses that are not physical, devices checked, swap on drive 1), the
same sessions:

| workload | without the MMU: session, M instr/s | with it: session, M instr/s | the workload alone, without / with |
|---|---|---|---|
| boot (`wait 4`) | 6.56 s, 207.6 | 8.30 s, 165.3 (+27%) | |
| cc builds and runs mandel.c | 10.39 s, 211.3 | 13.90 s, 159.7 (+34%) | 3.83 s / 5.60 s |
| tar the root archive into /tmp | 13.04 s, 207.0 | 16.40 s, 166.3 (+26%) | 6.48 s / 8.10 s |
| Doom demo3 (2,173 frames) | 57.28 s, 222.8 | 78.97 s, 161.6 (+38%) | 42.8 fps / 30.7 fps |
| Wolf3D demo 1 (1,214 frames) | 28.73 s, 210.4 | 38.14 s, 158.7 (+33%) | 54.8 fps / 40.7 fps |
| ROTT demo 4 (609 frames) | 22.67 s, 214.1 | 29.70 s, 164.0 (+31%) | 37.8 fps / 28.5 fps |
| boot to the desktop (bench-desktop.mjs) | 7.57 s, 201.9 | 9.32 s, 165.9 (+23%) | |

Without the MMU these are 1-6% slower than stage 4's, and the boot to the
desktop 15%: the merge brought in ix-kmem's boot-stack guard, one compare
more on each of the plain loop's inlined loads and stores (its commit
measured 7% on the boot); the desktop's more is not looked into. None of
the MMU's code runs without one. With it, the sessions take 2-5% longer
than stage 4's with it: user addresses come
from their own allocator now, so a window's offset is no longer 0 and the
identity loop (section 12, below) never runs, and kernel mode reaches a
user address through the kernel's map, a walk each time.

In the browser, the same check as before with this build: 10.1 s to the
desktop without the MMU, 11.3 s with it (Chrome 158 on the Windows
machine, the better of two each). C4IX's page then fitted the MMU unless
`?mmu=0` (until 2026-10-30, below).

**Where the time goes** (after stage 7, Doom's demo3 under the MMU,
12.7 billion instructions): 8 loads of a space, 8,611 TLB fills, 2.9
million code-window refills, 1.6 million opcodes run in `sys()`. None of
these is the cost: it is each instruction of the user loop, a table
lookup on every load and store through a pointer, and the windows'
offsets, which the identity loop (below) no longer saves since user
addresses are not physical. What is left to try: user addresses chosen
at their memory's address plus the window's base wherever that is free,
so that every window has the same offset and a loop with it constant
could run (the identity loop gave 5%); a window for the heap as there is
one for the stack. Neither is done. So the MMU is fitted where it catches
bugs -- every test (test-libjs.sh's `cli.js --mmu`, `createMachine`'s
default, which the node tests use, and the browser checks' `?mmu=1`) --
and is off by default for use: `cli.js` without `--mmu`, and the page
without `?mmu=1`, wherever it is served from (2026-10-30; until then the
tree's page fitted one, and only GitHub Pages' build wrote
`libjs/web/site.js` with it off). Since 2026-12-03 the page fits one again
on C4IX's systems unless `?mmu=0` (the user: it is ready to be the
default), and its default pace is 200 MHz; `cli.js` still fits one only
with `--mmu`.

**Stage 11** (memory on demand, 2026-10-31, c4ix-swap). All with the MMU
(`cli.js -s --mmu -m MB`), on helios, a game's timedemo after `wait 4`;
the cycles are the whole session's. With a 45 MB machine the games need
one thing that is not swap's: the vfs reads a WAD into one run of kernel
memory (`vfs_fill`, as big as the file, rounded up to a power of two),
which the heap that user frames fill has no room for. These were measured
with that run made exact and taken through `mmu_kalloc` -- a two-line
change to vfs.c, the root-files work's file, which is where it belongs --
and each game in a machine of its own:

| game | 64 MB, before (9f81a64) | 64 MB, stage 11 | 45 MB, stage 11 | frames, checksum (all three) |
|---|---|---|---|---|
| Doom, demo3 | 80.5 s, 12,788,020,551 | 81.1 s, 12,807,173,080 | 82.0 s, 12,807,173,080 | 2,173, 01914fe7 |
| ROTT, demo 4 | 31.1 s, 4,891,776,473 | 31.0 s, 4,912,219,205 | 30.7 s, 4,914,557,838 | 609, 3b083b33 |
| Wolf3D, demo 0 | 39.8 s, 6,078,138,575 | 39.5 s, 6,100,713,599 | 39.3 s, 6,100,713,599 | 1,214, d7358845 |

What memory on demand costs is its first touches: 0.15-0.4% more
instructions, the page faults that back a block as it is used. At 45 MB
the games run the instructions they run at 64 (ROTT 0.05% more: ten
runs of pages out and back): the zones fit once the image, stack and
zone are no longer each a heap block of their own. Before, at 45 MB, ROTT
did not start (its 8.3 MB zone in one block, of a heap with 10 MB free in
pieces of 5.3 MB at most) and Doom read an empty WAD.

In the page (Chrome 151 over CDP, `web-c4ix-swap.mjs`, `?mmu=1&fast`, the
desktop running), Doom's demo3 at 45 MB took 92.8 s against 92.5 s at 64
MB, the same 2,173 frames and checksum. ROTT in a 45 MB page did not:
with the desktop's memory taken too, its 6.4 MB WAD found no run of
kernel memory even with every user page out -- the root archive's RAM
files are the rest of the heap (section 13). With the root files read
from drive 1 instead (the root-files work, lazy-root 78889dc, put
together with this for the test, `?persist` on), it did: ROTT's 609
frames in 27.8 s against 28.1 s at 64 MB, checksum 3b083b33, and Doom's
in 93.1 s against 93.2 s.

**Two Dooms at once** in a 45 MB machine, each `doom -timedemo demo3` in
the background: both ran their 2,173 frames to checksum 01914fe7, at 9.5
fps each against 19.1 for one alone -- the CPU shared, and nothing more
lost to paging -- with 91 runs of pages going out and none killed. With
the root files on drive 1 as well, which leaves 3.2 MB of the heap in use
after boot rather than 24, **two Dooms ran in a 32 MB machine** at 9.5 fps
each, and **four** at 4.7 fps each: 2,173 frames and checksum 01914fe7
every one, 29 runs of pages out, none killed. Four zones of 6 MB, four
images and the WAD are more than 32 MB; what the four use at once is
not.

**Smaller machines.** C4IX with the MMU booted in 44 MB at least before
(the root archive's unpack, user memory and RAM files at once, peaked at
40 MB); now it boots in 32, its unpacker's memory paged, but in 32 the
unpack cannot make every RAM file it should, and some are missing. Doom at
36 MB now sets up its 6 MB zone (which, a block bigger than the frames
free, went round for 95 billion cycles before `block` went on from its
faults), and stops at its WAD: the kernel's RAM files, not user memory,
leave no 4 MB run. Both are what the root files read from the drive
instead of kept in RAM take away.

With the root files on drive 1 (lazy-root, merged), a desktop boot
(`--desktop`, headless, the loading screen on the display) now comes up
in 7 MB and more -- it stopped "out of memory" at 12 before, the root
archive's unpacker's allocation failing -- and in 5 it stops so still:
the unpacker's reading of the archive does not fit 3 MB of heap. In 6 the
unpack finishes, and the loading screen pages its own 1.2 MB framebuffer
in and out at every frame: slowly, the working set bigger than the
memory. Getting there took four fixes (2026-10-31, c4ix-lend-run):

- A copy by a device pins nothing (above). The 12 MB boot had gone 32
  billion cycles without coming up.
- **A region's pages are a region's only while they are its.** A region
  made whole (an image, a stack, a task's first page) records each of its
  pages of memory as its (`mmu_pg`); once all of them have moved or gone
  out, its heap block is the heap's again and another region's -- while
  the record still said the first one's, and freeing the first wiped the
  second's. `mmu_uva` then gave the second's user address wrongly: in 8 MB
  the shell started at another task's half-made page and was killed.
  A freed frame block's pages are now nobody's, and a region freed clears
  only the pages still its (`mmu_unsetpg`).
- **The swap log keeps its own copy** of the task and name a run began
  with, and says nothing while `mmu_kalloc` reclaims: the kernel's log is
  a file, which grows through `mmu_kalloc`, so a klog could reach the swap
  log inside itself, and read a name through a region gone. In 6 MB the
  kernel followed a garbage pointer from there and libjs halted it.
- **A device's fault on a page that is out brings the page in**, as the
  task's own access would; only a refusal of pages that are in (FK_PRESENT:
  not one run) makes the block one run. Before, every page a drive met out
  first tried `mmu_contig` on the whole block -- `persist`'s, megabytes,
  scanned and a heap block that big asked for -- and the 6 MB boot sat in
  `mmu_pte` for minutes. And the display's framebuffer flip, like BLIT8,
  copies a line at a time when its memory is not one run, rather than the
  task being killed where the kernel finds no run to make (in 6 MB the
  loading screen was).

(2026-11-13: with the MMU, 8 MB on a first boot and from the kept copy.
In 7 the boot pages so hard that the desktop is not up within the test's
8,000 M cycles. docs/c4ix-design.md, "The root archive, read where it is
kept".)

Memory on demand is not handed out where the heap has under 1 MB that is
not the kernel's (`mmu_pageroom`, `MMU_MINROOM`): the block is a heap block
then, which fails as it did before swap. None of the boots above came near
it; it is a guard against paging in what cannot hold a page or two.

### What translation cost, and what was tried

The workload for this is the boot with the root archive unpacked
(`wait 4`): 1.2 billion instructions, nearly all of them `persist` and
libarc inflating and writing 600 files, in user mode. Times are the whole
session's, so everything the kernel does is in them too.

The user loop as first written compared against a window on every fetch
and every stack access, and cost 60-80% (on a Windows machine first,
node 24, where the same session without an MMU took 4.5-4.8 s):

| user loop | session | |
|---|---|---|
| without an MMU | 4.5-4.8 s | |
| a compare on every fetch and every push, pop and frame word | 7.7-8.5 s | |
| ... the fetch's compare taken out (unsafe, to see) | 6.0 s | |
| ... and the stack's too (unsafe) | 4.8 s | the compares were the cost |
| ... the windows' offsets taken out instead (unsafe) | 7.5 s | the adds were not |
| the code window by countdown: a jump comes back to look | 7.0 s | |
| the stack window by countdown too, and no `ip` register | 5.3-5.4 s | |

The `ip` register (the instruction's first word, kept for faults) alone
was 0.4 s: a slow path works it out from pc instead.

On helios (Ryzen 5 3600, node 26) the same session costs more, and the
rest of the work was measured there:

| user loop, stage-1 kernel | session |
|---|---|
| without an MMU | 6.1-6.3 s |
| countdowns, a jump forcing a look at the top of the loop | 8.3-8.7 s |
| a jump, ENT and ADJ looking at the windows themselves | 7.4-7.7 s |
| the identity loop (the offsets' adds gone where they are 0) | 7.3-7.6 s |

Taking out one kind of check at a time (unsafe, to see) moved nothing
past the noise: the frame words' compares, the arrays for pointers, the
windows' offsets (0.2-0.3 s), the jumps' look, user mode's `memcpy`
going a page at a time. All of the checks at once (still unsafe) gave
6.1-6.25 s, and the plain interpreter's loop run for user mode with the
MMU on, translating nothing, 5.5 s -- faster than without an MMU at all,
for a reason not looked into (with the MMU on, the kernel's traps from
user mode land on one trap stack rather than on each task's). So
on helios about a second is the checks, each a little, and half a
second is the user loop's shape: its locals, its countdowns, its bigger
body. On the Windows machine the same final loop costs 3-5%: how much a
compare costs depends on the machine and the V8 that runs it.

## 13. Left undone

- **A program's addresses are not the same each time it runs**
  (0x00400000 on Linux): each space hands out its own, from past the
  zone, in the order the program and its loader ask for them. A fork's
  copy is copy-on-write (P7) but for stacks, chunks of small blocks,
  private maps and pinned or lent blocks, which are copied at the call.
- **A device that needs one run of memory** -- the display's event ring,
  and the framebuffer's flip -- is given a page that has been out and
  come back elsewhere only if it is next to the rest. Such memory is
  pinned once a device has used it, so it does not move after; before,
  the access faults, and the owner's block is made one run
  (`mmu_contig`). A borrower's is not: what a borrower hands a device
  (BLIT8's picture) is read a page at a time instead, and so is a
  framebuffer the kernel could not make one run; the ring alone must be
  one, and a task whose ring cannot be made one is killed.
- **The light path on SMP** (`sched_light`: malloc and free without the
  kernel lock) cannot swap. It is off while memory is short; a light
  allocation that finds the heap full in between fails as without swap.
  A big block made there has no memory to find (stage 11), so only the
  slabs' chunks can fail that way. Its frees take the frame and slot
  locks (`mmu_flock`), but a light free of a block while another CPU's
  clock is putting a page of that same block out is not excluded: the
  first page out makes memory short, which ends the light path, but one
  already in it is not waited for.
- **Images, stacks and arguments never go out.** Since 2026-11-05 they
  may move, since the kernel knows them by their user addresses. But
  the kernel uses them between one trap and the next, and could not
  bring them back with no room (section 11, "Images, stacks, arguments
  and small blocks move too"). A program's code and data are a fixed
  cost of each copy that runs (Doom's about 1.5 MB).
- **A file changed since the last save stays in.** The root archive's
  files and saved ones are spans of a tar on drive 1, read when asked
  for. One of 64 KB or less is kept while memory is not short, and
  `vfs_trim` drops it when memory is short (docs/c4ix-design.md, "The
  root archive, read where it is kept"). A file written since the last
  save is kernel memory, one run of it, until `persist save` keeps it.
- **C4KE programs** may write their own code, a page at a time.
- **c4bb's device registers** are for a task that asks (`SYS_IOPERM`),
  and only `persist` asks: nothing else in the tree uses them from user
  mode.
