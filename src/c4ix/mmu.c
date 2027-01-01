//
// C4IX: the MMU (docs/c4ix-mmu.md).
//
// libjs fits an MMU when its host asks for one (cli.js --mmu, the page's
// ?mmu=1), and announces it as C4I_MMU. It translates user mode only:
// the kernel runs untranslated, on physical addresses, as it always has.
// This module owns the page tables, two levels of 1,024 words in the
// i386's shape, built from pages of the heap; turns the MMU on, on
// every CPU, with a stack of its own for the traps that come from user
// mode; hands user tasks their memory in whole pages, mapped for them
// and for nobody else; checks the pointers they pass the kernel; and
// says what a page fault was.
//
// Each user task has an address space of its own: a page directory that
// maps its pages and the shared libraries' code, and nothing else. User
// addresses are a window of 256 MB or more (to 1 GB: mmu_init) from mmu_uoff, handed out by an
// allocator of their own (mmu_valloc), so they are not physical ones,
// none of them is the kernel's, and memory can move under them: a block
// a task asks for has no memory until it is touched, and swap (below)
// puts the pages nobody has used lately out to the host and brings them
// back wherever there is room. Kernel mode, untranslated, reaches a user
// address through the running task's own directory (MMU_UDIR, written at
// each switch: plan-procspace P3; libjs's user window, c4m.js kpa) as
// readily as its own, so a pointer a task passes in a syscall is one the
// kernel can follow once it has checked it (uaccess) against those same
// tables. A page of a task's is named in its own space alone (its home,
// below): what the kernel reaches of another task's it reaches by frame,
// or through that task's space for a moment (uspace_copy, mmu_kreach), and
// a fork's copies are each in their own child's space at the same
// addresses (mmu_fork). Each space hands out its own addresses (its books,
// below), past the zone: what every space has at the same address -- a
// shared map's object, a library's code, the slot pages -- which is the
// zone's map's (mmu_zdir), a kernel task's UDIR too (plan-procspace P4).
// What the kernel makes for a program it is loading is made in the space
// the program will have (mmu_load_into). What the kernel hands user mode is
// the user address of its memory (mmu_uva). Memory larger than the window's base
// keeps the identity map (mmu_uoff 0), and no swap.
//
// Without the MMU none of this runs: umalloc and ufree are malloc and
// free, and every task's memory is the heap's, as it always was.
//

#include "c4ix.h"

int mmu_on;                    // user mode is translated
int mmu_compat;                // 32-bit programs run here (MMU_WMODE takes 32: plan-compat32)
static int mmu_wmodes[CPU_MAX];   // each CPU's MMU_WMODE as last written
int mmu_uoff;                  // where user addresses start
int mmu_short;                 // memory is short: allocations take the kernel lock (sched_light)
// The zone's map (plan-procspace P4): what is at the same address in every
// space -- a shared map's object, a library's code, the slot pages -- and a
// region made for a task that is not its yet, or lent and given up
// (mmu_lent_keep): their pages' home, and a kernel task's way into user
// addresses (UDIR). A task's own pages are named in its space alone.
static int *mmu_zdir;
static int mmu_udirs[CPU_MAX]; // each CPU's MMU_UDIR as last written: its task's directory, or mmu_zdir
static int mmu_gen;           // bumped when a page leaves a space no CPU is running
static int mmu_seen[CPU_MAX];  // ... as each CPU last loaded its space
// The TLB's shootdown by IPI (mmu_shootdown): each CPU's loaded space,
// whether it is anywhere but user mode, and whether it has been asked to
// forget its translations
static int mmu_loaded[CPU_MAX];
int mmu_inkernel[CPU_MAX], mmu_shoot[CPU_MAX];
static int mmu_shootdowns, mmu_shootlater;
static int *mmu_fc;            // a page of memory's frame block (stage 9), by page number
static int *mmu_fva;           // ... and the user address using it, 0 for none (a frame block freed whole, mmu_reclaim)
static int *mmu_fvs;           // ... and the space that address is in: with mmu_fva, the reverse map (plan-procspace P3, mmu_frgn)
static int mmu_chand;          // swap's clock's hand: the page of memory it looks at next (mmu_clock)
static int mmu_flock[2];       // the frame blocks and swap's slots (klock: SMP's light path frees too)
enum { SWAP_AHEAD = 16 };      // pages a fault brings back: its own, and those after it that went out
enum { PTE_ZERO = 0x800 };     // a page's home: out, never in, its slot never written (mmu_lazy)
enum { MMU_MINROOM = 1048576 };   // memory on demand: the least room to page it in (mmu_lazy)
int mmu_pageroom();
int mmu_swapok;                // the host keeps pages
static int mmu_swapslots, mmu_sfree;   // its slots, and how many are free
static int mmu_swapouts, mmu_swapins, mmu_moves, mmu_firsts;
// load control (mmu_balance): the cycles spent bringing pages back since
// the window's start, that start in machine ms, and the tasks held
static int mmu_pgcyc, mmu_nheld;
static int mmu_moved;          // pages moved that could not have gone out: images, stacks, small blocks
int mmu_moving;
static int mmu_nofnew;         // mmu_fnew found the heap had no block for frames
int mmu_lwin;
static int mmu_salloc();
// the window's pages: from its base as far as 1 GB (MMU_UWIN_END), 256 MB
// at the least (mmu_init, plan-bigva B1: 768 MB under 256 MB of memory,
// 512 MB under 512 MB). Read everywhere as MMU_WINPAGES; 256 MB until then,
// and where there is no window, as it always was (the limits that use it)
int mmu_winpages = 65536;
#define MMU_WINPAGES mmu_winpages
// ---- a space's books (plan-procspace P1, P4) ----
// What a space of user addresses keeps: each of its pages' region, or 0 for
// a page that is free; where the next search for free ones starts (vnext),
// and how many pages it has (npages). The pages' words are in leaves of
// MMU_VLEAF (64 KB of the space), under mid blocks of MMU_VMID leaves (4 MB,
// with how many of its pages are handed out), under tops of MMU_VTOP mids
// (256 MB), each made as a page under it is first handed out and kept until
// the space goes; the window's are all made at boot (mmu_vinit). So a
// process that uses a few MB of its space has a few hundred bytes of books,
// a few KB at most, where a word for each of its pages was 2 MB at 64 bits,
// and 4 KB for each 4 MB it used half again what its page tables cost
// (forktest's fifty children at once). A pointer, once there, stays: a
// page's word is read with no lock. (Swap's clock goes round memory's
// frames, not a space's pages: mmu_clock.) Every space starts at mmu_uoff,
// its first page never handed out, so that no user address is the base.
//
// Each process has its books (MMU_VS(t): its root's, made with its
// directory, mmu_space_new), with its regions in them, a fork's copies among
// them (mmu_copy), and hands out its own addresses: two spaces may have a
// page each at one address, and nothing but the owner's books says whose a
// region at a user address is (plan-procspace P4). Below them is the zone
// (MMU_ZPAGES: a quarter of the window, 64 MB at least), at the same
// addresses in every space and handed out by the window's books (mmu_win)
// alone: a shared map's object, a library's code, the slot pages, and a
// region lent and given up (mmu_lent_keep). What the kernel makes for a
// task that does not exist yet -- a program being loaded, its stack and
// arguments -- is made in the space it is going to have (mmu_load_into). A
// page's word is its region, 0 for free, or MMU_VRES: handed out, nobody's
// (page 0; a region going; a view of lent memory, mmu_mapfrom). A region
// keeps the books it is in (urgn.vs), and the books their directory.
// (and the tops under a root of MMU_VROOTS blocks of MMU_VSUP, each 16 GB:
// 512 GB, three levels' reach at 64 bits, plan-procspace P5)
enum { MMU_VLEAF = 16, MMU_VMID = 64, MMU_VTOP = 64, MMU_VSUP = 64, MMU_VROOTS = 32 };
enum { MMU_VLSH = 4, MMU_VMSH = 10, MMU_VTSH = 16, MMU_VSSH = 22, MMU_VMPAGES = 1024 };
struct vspace {
    int vroot[MMU_VROOTS];     // each 16 GB's block of MMU_VSUP tops (256 MB each: MMU_VTOP mids' pointers), or 0
    int vnext;
    int npages;
    int whole;                 // all made at boot, for good (the window's)
    int held;                  // regions in them (but slabs: their chunks'), a process's (mmu_vsto)
    int gone;                  // ... whose process has gone: they go with the last (mmu_task_done)
    int *dir;                  // the space's directory (the window's: the zone's map)
    int lo;                    // the first page it hands out: past the zone (a process's), 1 (the window's)
    int top;                   // ... and the page past the last: its end (a process's), the zone's (the window's)
    int used;                  // its pages from LO to TOP handed out: the room left, /proc/meminfo's space (mmu_room)
    int used;                  // its pages from LO to TOP handed out: the room left, /proc/meminfo's space (mmu_room)
    struct vspace *rnext;      // an execve's old space, waiting for this CPU's next trap (mmu_retired)
};
struct vspace mmu_win;
#define MMU_VS(t) ((t) && mmu_root(t)->mmvs ? (struct vspace *)mmu_root(t)->mmvs : &mmu_win)
enum { MMU_VRES = 1 };
// the zone's pages, from the window's base (mmu_init)
enum { MMU_ZMIN = 16384, MMU_ZMAX = 262144 };
static int mmu_zpages;
#define MMU_ZPAGES mmu_zpages
// ... is user address VA in it?
#define MMU_INZONE(va) ((va) - mmu_uoff < MMU_ZPAGES * MMU_PAGE)
// the region at user address VA of space VS, by its books (VA in it: mmu_vrgn)
#define MMU_VRGN(vs, va) ((struct urgn *)mmu_vrgn(vs, va))
static void mmu_fvaset(int pa, struct vspace *vs, int va, int np);
enum { MMU_UWIN_END = 1073741824, MMU_WINMIN = 65536 };
// 1: the machine walks this kernel's 64-bit directories as two pages, and
// the two levels reach 2 GB (MMU_DIRPAGES, mmu_init; MMU_DENTS below)
static int mmu_dir2;
// 1: it walks three levels at 64 bits (MMU_LEVELS 3, plan-procspace P5): a
// directory page of 512 entries of 1 GB, over mid tables of 512 of 2 MB, over
// the tables; 512 GB in all (MMU_REACH3), each space's end (MMU_VEND)
static int mmu_l3;
#define MMU_L3 (sizeof(int) == 8 && mmu_l3)
// where the tables reach: 2 GB at 32 bits (an int's), 1 GB or 2 GB with two
// levels at 64 bits, 512 GB with three (mmu_init)
static int mmu_reach;
// ... where it starts at 1 GB or more at 64 bits, to 2 GB with two-page
// directories (mmu_dir2), to 512 GB with three levels: the tables' reach
// then, and the end of the addresses user mode has. 0: none past its 256 MB
// at least, as before
static int mmu_wend(int base) {
    if (MMU_L3) return mmu_reach;
    if (base < MMU_UWIN_END) return MMU_UWIN_END;
    if (mmu_dir2) return MMU_UWIN_END << 1;
    return 0;
}
// ... a 32-bit task's end: 2 GB, its addresses signed ints (plan-compat32)
#define MMU_W32END (MMU_UWIN_END << 1)
static int *mmu_dir;           // the directory the kernel's own tasks run in: nothing mapped
static int mmu_memsize;        // the arena, bytes
static int mmu_npages;
static int mmu_ntables;        // page tables made
int mmu_kstack[CPU_MAX];       // each CPU's trap stack (its base)

// ---- pages for the tables ----
//
// A table is one page, page-aligned. The heap's blocks are 8-byte
// aligned, so pages come from blocks of 16 pages at a time, of which
// the aligned 15 or 16 inside are used, on a list threaded through
// their first word, where freed ones go too. Where the heap has no run
// of 16 pages -- its memory frames, in pieces between the kernel's
// blocks -- a block of two, the aligned page in it; and where there is
// not even that, a page coming back makes one by putting pages out
// (mmu_pte_out). A table is what a page coming back needs to be mapped
// in its task's space: 40 c4m's in 32 MB had pages come back unmapped,
// and died of it ("page fault ... not mapped").
//
// A block whose pages are all on the list again goes back to the heap.
// Kept, the blocks a crowd of programs' tables took -- from wherever the
// heap had a run, the middle of it when frames filled the rest -- cut its
// free memory into pieces once the programs had gone: after innerbench
// -Tln 40, twenty of them from 7 MB to 23 MB, and nothing more than 5 MB
// in one run. (The zone's map's tables, never freed, have blocks of
// their own: mmu_kpage.)
enum { MMU_CHUNK = 16 };
static int mmu_freepage;
struct tchunk {
    int raw;                   // the heap's block
    int n;                     // its pages
    int nfree;                 // ... of them on the list
};
static int *mmu_tc;            // a page of memory's block of table pages (struct tchunk), by page number

static int mmu_ulock[2];       // the regions, the map and the page list (klock: SMP's light path)

// The pages of the heap block RAW, N pages long, to the list
static void mmu_pages_add(int raw, int n) {
    struct tchunk *c;
    int p;
    // (no record, no lookup: the block is never freed. It goes in the slack before
    // the block's first aligned page, if there is any: from the heap, a dozen bytes
    // of the kernel's among programs' memory)
    p = (raw + MMU_PAGE - 1) & ~(MMU_PAGE - 1);
    c = 0;
    if (mmu_tc) c = p - raw >= sizeof(struct tchunk) ? (struct tchunk *)raw : (struct tchunk *)malloc(sizeof(struct tchunk));
    if (c) { c->raw = raw; c->n = 0; c->nfree = 0; }
    klock_take(mmu_ulock);
    while (p + MMU_PAGE <= raw + n * MMU_PAGE) {
        *(int *)p = mmu_freepage;
        mmu_freepage = p;
        if (c) { mmu_tc[p >> 12] = (int)c; ++c->n; ++c->nfree; }
        p = p + MMU_PAGE;
    }
    klock_drop(mmu_ulock);
}

// A page off the list, under mmu_ulock, not zeroed: 0 if the list is empty
static int mmu_page_pop() {
    struct tchunk *c;
    int p;
    if (!(p = mmu_freepage)) return 0;
    mmu_freepage = *(int *)p;
    if (mmu_tc && (c = (struct tchunk *)mmu_tc[p >> 12])) --c->nfree;
    return p;
}

static int mmu_page() {
    int p, raw;
    klock_take(mmu_ulock);
    while (!mmu_freepage) {
        klock_drop(mmu_ulock);
        if ((raw = (int)malloc(MMU_CHUNK * MMU_PAGE))) mmu_pages_add(raw, MMU_CHUNK);
        else if ((raw = (int)malloc(2 * MMU_PAGE))) mmu_pages_add(raw, 2);
        else return 0;
        klock_take(mmu_ulock);
    }
    p = mmu_page_pop();
    klock_drop(mmu_ulock);
    memset((char *)p, 0, MMU_PAGE);
    return p;
}

// A table's page P back to the list, under mmu_ulock; its block, every
// page of it there, back to the heap
static void mmu_page_free(int p) {
    struct tchunk *c;
    int *pp;
    *(int *)p = mmu_freepage;
    mmu_freepage = p;
    if (!mmu_tc || !(c = (struct tchunk *)mmu_tc[p >> 12]) || ++c->nfree < c->n) return;
    pp = &mmu_freepage;
    while (*pp) {
        if (mmu_tc[*pp >> 12] == (int)c) { mmu_tc[*pp >> 12] = 0; *pp = *(int *)*pp; }
        else pp = (int *)*pp;
    }
    // (its record last, if it is not in the block)
    p = c->raw;
    if ((int)c != p) free((char *)c);
    free((char *)p);
}

// The zone's map's tables (mmu_zdir), which are never freed, from blocks
// of their own: among the others, each kept its block for good, and the
// heap's memory in pieces round them -- after innerbench -Tln 40, twenty
// blocks of 64 KB from 4 MB to 26 MB, kept by a table of the kernel's
// each. At boot, a block of them for a 128th of memory (a table maps 4 MB
// of the window: in 32 MB, 64, all of it), so that one taken later, from
// the middle of a heap that frames have filled, is rare.
static int mmu_kfreepage;

static int mmu_kfill(int n) {
    int raw, p;
    if (!(raw = (int)malloc(n * MMU_PAGE))) {
        n = 2;
        if (!(raw = (int)malloc(n * MMU_PAGE))) return 0;
    }
    klock_take(mmu_ulock);
    p = (raw + MMU_PAGE - 1) & ~(MMU_PAGE - 1);
    while (p + MMU_PAGE <= raw + n * MMU_PAGE) {
        *(int *)p = mmu_kfreepage;
        mmu_kfreepage = p;
        p = p + MMU_PAGE;
    }
    klock_drop(mmu_ulock);
    return 1;
}

// A page for a table of the zone's map, zeroed: 0 if there is none
static int mmu_kpage() {
    int p;
    klock_take(mmu_ulock);
    while (!mmu_kfreepage) {
        klock_drop(mmu_ulock);
        if (!mmu_kfill(MMU_CHUNK)) return 0;
        klock_take(mmu_ulock);
    }
    p = mmu_kfreepage;
    mmu_kfreepage = *(int *)p;
    klock_drop(mmu_ulock);
    memset((char *)p, 0, MMU_PAGE);
    return p;
}

// A directory and a table are each a page of words: 1,024 entries on the
// 32-bit word, the i386's shape, and 512 on the 64-bit (docs/c4pc-64.md),
// where a directory's entry covers 2 MB, not 4, and the two levels 1 GB.
// Constants either way: the compiler folds them.
#define MMU_PTES (MMU_PAGE / sizeof(int))
#define MMU_DSHIFT (22 - (sizeof(int) >> 3))
// ... but a directory at 64 bits is two pages, one run, 1,024 entries of 2
// MB, so that the two levels reach 2 GB where the machine walks it so
// (MMU_DIRPAGES, mmu_dir2): the user window then goes above up to 1.75 GB
// of memory, as at 32 bits. A machine that walks one page (c4pc before
// it) reads the first page alone, 1 GB, the same entries: its rules then
// are the old ones. One page of 1,024 at 32 bits, as before.
#define MMU_DENTS (sizeof(int) == 8 ? 2 * MMU_PTES : MMU_PTES)
#define MMU_DI(va) (((va) >> MMU_DSHIFT) & (MMU_DENTS - 1))

// Past what the tables reach: nothing at 32 bits, where they reach every
// address an int has; at 64 bits, 1 GB and up with two levels (512 entries
// of 2 MB; 2 GB with two-page directories), 512 GB with three (mmu_reach),
// where the machine maps nothing (c4pc mmu.c VA_OK) and a directory's index
// would come round again. No user address is there: where memory goes past
// what the window may be above, user addresses are physical, and user memory
// is kept below the reach (mmu_region; plan-bigva B1a). A sizeof c4lc folds.
#define MMU_PAST(va) (sizeof(int) == 8 && ((va) < 0 || (va) >= mmu_reach))
enum { MMU_REACH64 = 1073741824 };

// With three levels (mmu_l3), VA's entry in directory D, or 0. (A call: its
// entries read once, where written out they were read again, 0.3% slower)
static int *mmu_pte3(int *d, int va) {
    int e;
    if (MMU_PAST(va) || !((e = d[(va >> 30) & 511]) & PTE_P) || !((e = ((int *)(e & ~(MMU_PAGE - 1)))[(va >> 21) & 511]) & PTE_P)) return 0;
    return (int *)(e & ~(MMU_PAGE - 1)) + ((va >> 12) & 511);
}

// VA's entry in directory DIR, if it has a table for it: 0 if not, and 0
// past the tables' reach. D and VA are plain variables, read more than once.
#define MMU_PTE0(d, va) (MMU_L3 ? mmu_pte3(d, va) : !MMU_PAST(va) && ((d)[MMU_DI(va)] & PTE_P) ? (int *)((d)[MMU_DI(va)] & ~(MMU_PAGE - 1)) + (((va) >> 12) & (MMU_PTES - 1)) : (int *)0)

// The table under entry I of table T, made if MAKE (in the zone's map,
// from its own pages: ZONE): 0 if there is none
static int *mmu_level(int *t, int i, int make, int zone) {
    int *pt;
    int e;
    if ((e = t[i]) & PTE_P) return (int *)(e & ~(MMU_PAGE - 1));
    if (!make || !(pt = (int *)(zone ? mmu_kpage() : mmu_page()))) return 0;
    // Looked at again under the lock: a program's malloc takes no kernel
    // lock (sched_light), and two CPUs' blocks in one 4 MB of the kernel's
    // map each made it a table. The second put in over the first lost
    // what the first had written there: a block's first pages, "not
    // mapped" when they were touched.
    klock_take(mmu_ulock);
    if ((e = t[i]) & PTE_P) {
        if (zone) { *pt = mmu_kfreepage; mmu_kfreepage = (int)pt; }
        else mmu_page_free((int)pt);
        pt = (int *)(e & ~(MMU_PAGE - 1));
    } else {
        ++mmu_ntables;
        t[i] = (int)pt | PTE_P;
    }
    klock_drop(mmu_ulock);
    return pt;
}

// VA's entry in directory DIR, its tables made if MAKE; 0 if there is none
static int *mmu_pte(int *dir, int va, int make) {
    int *pt;
    if (MMU_PAST(va)) return 0;
    if (MMU_L3) {
        // (both tables there, as almost always: one look)
        if ((pt = mmu_pte3(dir, va))) return pt;
        if (!(pt = mmu_level(dir, (va >> 30) & 511, make, dir == mmu_zdir)) || !(pt = mmu_level(pt, (va >> 21) & 511, make, dir == mmu_zdir))) return 0;
        return pt + ((va >> 12) & 511);
    }
    if (!(pt = mmu_level(dir, MMU_DI(va), make, dir == mmu_zdir))) return 0;
    return pt + ((va >> 12) & (MMU_PTES - 1));
}

// The first table of user addresses at or past VA (a table's span: 4 MB at
// 32 bits, 2 MB at 64) that directory D has: its address, and in *S the
// entry that names it -- D's, or a mid table's with three levels, whose
// absence passes its 1 GB at once; 0 past the window
#define MMU_TSPAN (MMU_PTES * MMU_PAGE)
static int mmu_nexttbl(int *d, int va, int **s) {
    int *m;
    int o, k, j;
    o = (va - mmu_uoff) & ~(MMU_TSPAN - 1);
    if (MMU_L3) {
        // (a word at a time along the directory, then along a mid table: the
        // tidier looks at every space's, and by address it was 1% slower)
        if (o >= MMU_WINPAGES * MMU_PAGE) return 0;
        va = mmu_uoff + o;
        k = (va >> 30) & 511;
        j = (va >> 21) & 511;
        while (k < 512) {
            if (d[k] & PTE_P) {
                m = (int *)(d[k] & ~(MMU_PAGE - 1));
                while (j < 512 && !(m[j] & PTE_P)) ++j;
                if (j < 512) { *s = m + j; return k * MMU_REACH64 + j * MMU_TSPAN; }
            }
            ++k;
            j = 0;
        }
        return 0;
    }
    while (o < MMU_WINPAGES * MMU_PAGE) {
        va = mmu_uoff + o;
        *s = d + MMU_DI(va);
        if (**s & PTE_P) return va;
        o = o + MMU_TSPAN;
    }
    return 0;
}

// A directory, zeroed (MMU_DENTS entries): a page of the list at 32 bits;
// at 64 bits two in one run, which the list's single pages are not, so a
// block of three from the heap (RAW, or malloc's), the directory at its
// first page boundary and the block's start in the word past it. 0 if
// there is none.
static int mmu_dirpage_in(int raw) {
    int p;
    if (!raw) return 0;
    p = (raw + MMU_PAGE - 1) & ~(MMU_PAGE - 1);
    memset((char *)p, 0, 2 * MMU_PAGE);
    *(int *)(p + 2 * MMU_PAGE) = raw;
    return p;
}
static int mmu_dirpage() {
    if (sizeof(int) == 4 || MMU_L3) return mmu_page();
    return mmu_dirpage_in((int)malloc(3 * MMU_PAGE));
}
// ... back, under mmu_ulock (as mmu_page_free). (A page, as at 32 bits,
// with three levels: 512 entries of 1 GB)
static void mmu_dirpage_free(int p) {
    if (sizeof(int) == 4 || MMU_L3) mmu_page_free(p);
    else free((char *)*(int *)(p + 2 * MMU_PAGE));
}

// ... and where the heap has not even two pages in a run, pages put out
// to make them (mmu_kalloc). Pages move then: only where nothing holds a
// frame across it: a page coming in, before it takes its frame
// (mmu_pagein), and a fault on a page that is in with no table (mmu_fault).
static int *mmu_pte_out(int *dir, int va) {
    int *e;
    int raw;
    if ((e = mmu_pte(dir, va, 1))) return e;
    if (!(raw = (int)mmu_kalloc(2 * MMU_PAGE))) return 0;
    mmu_pages_add(raw, 2);
    return mmu_pte(dir, va, 1);
}

// Map N bytes at user address VA, page by page, to the memory at PA,
// with FLAGS (0 unmaps). This CPU forgets what it had of them; another
// CPU that has the space loaded but is not running it forgets them when
// it next loads it (mmu_gen, mmu_switch); one running it is never asked
// to (docs/c4ix-mmu.md 10).
int mmu_mapgen;                 // bumped after anything is unmapped (uaccess_args)

int mmu_map(int *dir, int va, int pa, int n, int flags) {
    int *e;
    int k, np, j, m;
    np = (n + (va & (MMU_PAGE - 1)) + MMU_PAGE - 1) / MMU_PAGE;
    va = va & ~(MMU_PAGE - 1);
    pa = pa & ~(MMU_PAGE - 1);
    k = 0;
    // emptied a table at a time, and only what a TLB may have forgotten: a
    // lazy block's space has every page's slot (plan-procspace P3, mmu_rmap),
    // and unmapping it page by page, each entry looked up and invalidated,
    // was 0.15% of a compile's cycles
    if (!flags) {
        while (k < np) {
            m = MMU_PTES - ((va >> 12) & (MMU_PTES - 1));
            if (m > np - k) m = np - k;
            if ((e = MMU_PTE0(dir, va))) {
                j = 0;
                while (j < m) {
                    if (e[j] & PTE_P) { e[j] = 0; *(int *)MMU_INVLPG = va + j * MMU_PAGE; }
                    else e[j] = 0;
                    ++j;
                }
            }
            va = va + m * MMU_PAGE;
            k = k + m;
        }
        if (smp_ncpu > 1) __c4_fadd((int)&mmu_mapgen, 1);
        else ++mmu_mapgen;
        return 1;
    }
    while (k < np) {
        if (!(e = mmu_pte(dir, va, flags != 0))) { if (flags) return 0; }
        else {
            *e = flags ? (pa | flags) : 0;
            *(int *)MMU_INVLPG = va;
        }
        va = va + MMU_PAGE;
        pa = pa + MMU_PAGE;
        ++k;
    }
    // after: whoever read it before looking at the tables finds it changed.
    // (Atomic: one lost, a CPU could keep a page another has just unmapped.)
    if (!flags) {
        if (smp_ncpu > 1) __c4_fadd((int)&mmu_mapgen, 1);
        else ++mmu_mapgen;
    }
    return 1;
}

// ---- user addresses ----
//
// A space's pages, by its books (struct vspace); its first page is never
// handed out, so that no user address is the space's base. All of these but
// mmu_vrgn run under mmu_ulock.

// page I's top (I a plain variable), or 0
#define MMU_VT(vs, i) ((vs)->vroot[(i) >> MMU_VSSH] ? ((int *)(vs)->vroot[(i) >> MMU_VSSH])[((i) >> MMU_VTSH) & (MMU_VSUP - 1)] : 0)

// Page I's mid block (from the space's base), or 0: [0] its pages handed
// out, [1 + k] its leaf k
static int *mmu_vmid(struct vspace *vs, int i) {
    int *t;
    if (i < 0 || i >= vs->npages || !(t = (int *)MMU_VT(vs, i))) return 0;
    return (int *)t[(i >> MMU_VMSH) & (MMU_VTOP - 1)];
}
// ... and page I's word in VS's books: 0 if it has no leaf, as if free
// (written out: every free a program makes looks one up)
static int *mmu_vw(struct vspace *vs, int i) {
    int *t, *m, *l;
    if (i < 0 || i >= vs->npages || !(t = (int *)MMU_VT(vs, i)) || !(m = (int *)t[(i >> MMU_VMSH) & (MMU_VTOP - 1)]) ||
        !(l = (int *)m[1 + ((i >> MMU_VLSH) & (MMU_VMID - 1))])) return 0;
    return l + (i & (MMU_VLEAF - 1));
}
#define MMU_VW(vs, i) mmu_vw(vs, i)
// ... and how many of the pages of I's mid block are handed out
static int mmu_vused(struct vspace *vs, int i) {
    int *m;
    return (m = mmu_vmid(vs, i)) ? *m : 0;
}
#define MMU_VUSED(vs, i) mmu_vused(vs, i)
static int mmu_vrgn(struct vspace *vs, int va) {
    int *t, *m, *l;
    int i, v;
    i = (va - mmu_uoff) >> 12;
    if (i < 0 || i >= vs->npages || !(t = (int *)MMU_VT(vs, i)) || !(m = (int *)t[(i >> MMU_VMSH) & (MMU_VTOP - 1)]) ||
        !(l = (int *)m[1 + ((i >> MMU_VLSH) & (MMU_VMID - 1))])) return 0;
    v = l[i & (MMU_VLEAF - 1)];
    // (MMU_VRES: handed out, no region's)
    return v == MMU_VRES ? 0 : v;
}

// A block of N words, zeroed, from the heap, with mmu_ulock let go for the
// moment: 0 if there is none
static int mmu_vblock(int n) {
    int p;
    klock_drop(mmu_ulock);
    if ((p = (int)malloc(n * sizeof(int)))) memset((char *)p, 0, n * sizeof(int));
    klock_take(mmu_ulock);
    return p;
}

// Leaves (and their mids and tops) for pages I to I + NP - 1 of VS: 1 there
// already; 0 made, with mmu_ulock let go a moment for each (the books may
// have changed: what was found free is to be looked at again); -1 no
// memory for one. Never freed but with the space, so what was there stays.
// All in one pass: begun again from I after each one made, a 64 MB map's
// four thousand leaves were 8 million looks (mm, 38% slower)
static int mmu_vtabs(struct vspace *vs, int i, int np) {
    int *t, *m, *s;
    int k, p, made;
    made = 0;
    k = i & ~(MMU_VLEAF - 1);
    while (k < i + np) {
        while (!vs->vroot[k >> MMU_VSSH]) {
            if (!(p = mmu_vblock(MMU_VSUP))) return 0 - 1;
            if (vs->vroot[k >> MMU_VSSH]) free((char *)p); else vs->vroot[k >> MMU_VSSH] = p;
            made = 1;
        }
        s = (int *)vs->vroot[k >> MMU_VSSH];
        while (!(t = (int *)s[(k >> MMU_VTSH) & (MMU_VSUP - 1)])) {
            if (!(p = mmu_vblock(MMU_VTOP))) return 0 - 1;
            if (s[(k >> MMU_VTSH) & (MMU_VSUP - 1)]) free((char *)p); else s[(k >> MMU_VTSH) & (MMU_VSUP - 1)] = p;
            made = 1;
        }
        while (!(m = (int *)t[(k >> MMU_VMSH) & (MMU_VTOP - 1)])) {
            if (!(p = mmu_vblock(1 + MMU_VMID))) return 0 - 1;
            if (t[(k >> MMU_VMSH) & (MMU_VTOP - 1)]) free((char *)p); else t[(k >> MMU_VMSH) & (MMU_VTOP - 1)] = p;
            made = 1;
        }
        while (!m[1 + ((k >> MMU_VLSH) & (MMU_VMID - 1))]) {
            if (!(p = mmu_vblock(MMU_VLEAF))) return 0 - 1;
            if (m[1 + ((k >> MMU_VLSH) & (MMU_VMID - 1))]) free((char *)p); else m[1 + ((k >> MMU_VLSH) & (MMU_VMID - 1))] = p;
            made = 1;
        }
        k = k + MMU_VLEAF;
    }
    return made ? 0 : 1;
}

// What mmu_vrange does to each page's word that has a leaf, a leaf at a time:
// made V (VR_SET; 0: free); V's (VR_RES; 0: handed out, nobody's); free
// (VR_FREE); free, where it is V's (VR_DEL; 0: whoever's). Its mid block's
// count kept, and the space's of those from LO to TOP (vspace.used)
enum { VR_SET, VR_RES, VR_FREE, VR_DEL };
static void mmu_vrange(struct vspace *vs, int i, int np, int op, int v) {
    int *t, *m, *l;
    int k, n, x, y, a, b;
    if (op == VR_RES && !v) v = MMU_VRES;
    while (np > 0) {
        n = MMU_VLEAF - (i & (MMU_VLEAF - 1));
        if (n > np) n = np;
        if (i >= 0 && i < vs->npages && (t = (int *)MMU_VT(vs, i)) && (m = (int *)t[(i >> MMU_VMSH) & (MMU_VTOP - 1)]) &&
            (l = (int *)m[1 + ((i >> MMU_VLSH) & (MMU_VMID - 1))])) {
            l = l + (i & (MMU_VLEAF - 1));
            // (the leaf's pages K from A to B - 1 are from LO to TOP)
            a = vs->lo - i; b = vs->top - i;
            k = 0;
            while (k < n) {
                x = l[k];
                if (op == VR_SET || op == VR_RES) y = v;
                else if (op == VR_FREE) y = 0;
                else if (x && (!v || x == v)) y = 0;
                else y = x;
                if (!x && y) { ++*m; if (k >= a && k < b) ++vs->used; }
                else if (x && !y) { --*m; if (k >= a && k < b) --vs->used; }
                l[k] = y;
                ++k;
            }
        }
        i = i + n;
        np = np - n;
    }
}

// Page I's word made V (0: free), its mid block's count kept
static void mmu_vset(struct vspace *vs, int i, int v) {
    int *w, *m;
    if (!(w = mmu_vw(vs, i))) return;
    m = mmu_vmid(vs, i);
    if (!*w && v) { ++*m; if (i >= vs->lo && i < vs->top) ++vs->used; }
    else if (*w && !v) { --*m; if (i >= vs->lo && i < vs->top) --vs->used; }
    *w = v;
}

// Pages I to I + NP - 1 of VS handed out, none of them a region's yet
static void mmu_vmark(struct vspace *vs, int i, int np) {
    mmu_vrange(vs, i, np, VR_SET, MMU_VRES);
}

// ... is page I handed out?
static int mmu_vtaken(struct vspace *vs, int i) {
    int *w;
    return (w = mmu_vw(vs, i)) && *w;
}
#define MMU_VTAKEN(vs, i) mmu_vtaken(vs, i)

// A space's pages below 4 GB, where its end is past that: what it hands out
// first. A device register is 32 bits wide (docs/c4pc-64.md), and a program
// hands the display its ring and its canvases by their addresses: with each
// 64-bit space to 512 GB (plan-procspace P5), a long-running desktop's
// next-fit went on up past 4 GB, and a big map went at its very top. Past
// them only where those are full (plan-procspace P6)
#define MMU_VLOW(vs) (sizeof(int) == 8 && mmu_uoff < MMU_REACH64 * 4 && (vs)->top > ((MMU_REACH64 * 4 - mmu_uoff) >> 12) ? \
    (MMU_REACH64 * 4 - mmu_uoff) >> 12 : (vs)->top)

// NP free pages in a run below page LIM, next-fit from where the last search
// ended: their address, or 0. A mid block's run of pages none of which is
// handed out, or all of which are, is passed at once.
static int mmu_vallocl(struct vspace *vs, int np, int lim) {
    int i, run, start, n, k, u;
    while (1) {
        i = vs->vnext; run = 0; start = i; n = 0; k = 0 - 1;
        if (i < vs->lo || i >= lim) { i = vs->lo; start = i; }
        while (n < lim + np) {
            if (i >= lim) { i = vs->lo; run = 0; start = i; }
            if (!(i % MMU_VMPAGES) && i + MMU_VMPAGES <= lim && ((u = MMU_VUSED(vs, i)) == 0 || u == MMU_VMPAGES)) {
                if (u) { run = 0; start = i + MMU_VMPAGES; }
                else if (run + MMU_VMPAGES >= np) { k = start; break; }
                else run = run + MMU_VMPAGES;
                i = i + MMU_VMPAGES;
                n = n + MMU_VMPAGES;
                continue;
            }
            if (MMU_VTAKEN(vs, i)) { run = 0; start = i + 1; }
            else if (++run == np) { k = start; break; }
            ++i;
            ++n;
        }
        if (k < 0) return 0;
        if ((n = mmu_vtabs(vs, k, np)) < 0) return 0;
        if (!n) continue;
        mmu_vmark(vs, k, np);
        vs->vnext = k + np;
        return mmu_uoff + k * MMU_PAGE;
    }
    return 0;
}
// ... below 4 GB first (MMU_VLOW), then anywhere
static int mmu_valloc(struct vspace *vs, int np) {
    int a, low;
    if ((a = mmu_vallocl(vs, np, low = MMU_VLOW(vs))) || low == vs->top) return a;
    return mmu_vallocl(vs, np, vs->top);
}

// ... from the space's top down: the highest NP free pages in a run, taken.
// A task's big map goes there (mmu_mapnew), so that the small regions
// next-fit puts at the bottom -- programs, heaps, stacks, a running task's
// among them -- never sit between it and the next big one. With every
// region next-fit, a program started after a big map was made sat past it,
// and once the map went the window's room was in two pieces: after a 128 MB
// map, a 380 MB one no longer fitted a 512 MB window
// (the top of the pages below 4 GB first, MMU_VLOW, then of all of them)
static int mmu_valloc_top(struct vspace *vs, int np) {
    int i, run, k, u, lim;
    lim = MMU_VLOW(vs);
    while (1) {
        i = lim - 1; run = 0; k = 0 - 1;
        while (i >= vs->lo) {
            // (a mid block's run of pages, none or all of them taken, at once)
            if (i % MMU_VMPAGES == MMU_VMPAGES - 1 && ((u = MMU_VUSED(vs, i)) == 0 || u == MMU_VMPAGES)) {
                if (u) run = 0;
                else if (run + MMU_VMPAGES >= np) { k = i + run - np + 1; break; }
                else run = run + MMU_VMPAGES;
                i = i - MMU_VMPAGES;
                continue;
            }
            if (MMU_VTAKEN(vs, i)) run = 0;
            else if (++run == np) { k = i; break; }
            --i;
        }
        if (k < 0 && lim < vs->top) { lim = vs->top; continue; }
        if (k < 0) return 0;
        if ((u = mmu_vtabs(vs, k, np)) < 0) return 0;
        if (!u) continue;
        mmu_vmark(vs, k, np);
        return mmu_uoff + k * MMU_PAGE;
    }
    return 0;
}

// ... the NP pages from VA, if every one of them is free: taken, 1; else 0
static int mmu_vtake(struct vspace *vs, int va, int np) {
    int i, k;
    i = (va - mmu_uoff) >> 12;
    if (va < mmu_uoff + MMU_PAGE || (va & (MMU_PAGE - 1)) || np < 1 || i < vs->lo || i + np > vs->npages) return 0;
    while (1) {
        k = 0;
        while (k < np) { if (MMU_VTAKEN(vs, i + k)) return 0; ++k; }
        if ((k = mmu_vtabs(vs, i, np)) < 0) return 0;
        if (k) break;
    }
    mmu_vmark(vs, i, np);
    return 1;
}

// ... given back: free again
static void mmu_vfree(struct vspace *vs, int va, int np) {
    mmu_vrange(vs, (va - mmu_uoff) >> 12, np, VR_FREE, 0);
}

// The NP pages from VA, V's (a region), their leaves made: 1, or 0 with no
// memory for one (a fork's copy, at its parent's addresses)
static int mmu_vput(struct vspace *vs, int va, int np, int v) {
    int i, k;
    i = (va - mmu_uoff) >> 12;
    if (i < 0 || i + np > vs->npages) return 0;
    if (mmu_vtabs(vs, i, np) < 0) return 0;
    mmu_vrange(vs, i, np, VR_SET, v);
    return 1;
}

// ... and the pages from VA that are V's (0: whoever's) no longer
static void mmu_vdel(struct vspace *vs, int va, int np, int v) {
    mmu_vrange(vs, (va - mmu_uoff) >> 12, np, VR_DEL, v);
}

// Pages from VA, N of them, said to be V's (0: handed out, nobody's), where
// they have leaves
static void mmu_setvpg(struct vspace *vs, int va, int n, int v) {
    mmu_vrange(vs, (va - mmu_uoff) >> 12, n, VR_RES, v);
}

// The books for a space of NP pages (up to MMU_VROOTS blocks of tops), handing out
// those from LO, and its first page handed out: 0 if there is not the
// memory (not under mmu_ulock). WHOLE:
// every leaf at once, in one block of the heap's, for good -- the window's,
// whose next-fit search goes round all of it (forktest: a leaf made for good
// at each part of it the search came to was the heap's use growing); a
// process's are made as they are used, and go with it.
// WHOLE: its first WHOLE pages' books all made at once (the window's zone),
// the rest as they are used.
static int mmu_vinit(struct vspace *vs, int np, int lo, int whole) {
    int *t, *m, *s;
    int p, k, ns, nt, nm, nl, a;
    memset((char *)vs, 0, sizeof(struct vspace));
    vs->npages = np;
    vs->whole = whole;
    ns = whole ? (whole + (1 << MMU_VSSH) - 1) >> MMU_VSSH : 1;
    nt = whole ? (whole + (1 << MMU_VTSH) - 1) >> MMU_VTSH : 1;
    nm = whole ? (whole + MMU_VMPAGES - 1) / MMU_VMPAGES : 1;
    nl = whole ? (whole + MMU_VLEAF - 1) / MMU_VLEAF : 1;
    if (((np - 1) >> MMU_VSSH) >= MMU_VROOTS ||
        !(p = (int)malloc((ns * MMU_VSUP + nt * MMU_VTOP + nm * (1 + MMU_VMID) + nl * MMU_VLEAF) * sizeof(int)))) return 0;
    memset((char *)p, 0, (ns * MMU_VSUP + nt * MMU_VTOP + nm * (1 + MMU_VMID) + nl * MMU_VLEAF) * sizeof(int));
    // (the blocks of tops first, then the tops, the mids, the leaves, each in place)
    a = p;
    k = 0;
    while (k < ns) { vs->vroot[k] = a; a = a + MMU_VSUP * sizeof(int); ++k; }
    k = 0;
    while (k < nt) {
        s = (int *)vs->vroot[k / MMU_VSUP];
        s[k % MMU_VSUP] = a;
        a = a + MMU_VTOP * sizeof(int);
        ++k;
    }
    k = 0;
    while (k < nm) {
        s = (int *)vs->vroot[k / (MMU_VTOP * MMU_VSUP)];
        t = (int *)s[(k / MMU_VTOP) % MMU_VSUP];
        t[k % MMU_VTOP] = a;
        a = a + (1 + MMU_VMID) * sizeof(int);
        ++k;
    }
    k = 0;
    while (k < nl) {
        m = mmu_vmid(vs, k * MMU_VLEAF);
        m[1 + (k % MMU_VMID)] = a;
        a = a + MMU_VLEAF * sizeof(int);
        ++k;
    }
    // (a process's first block, all three of page 0's: freed as one, mmu_vgone)
    vs->lo = lo;
    vs->top = np;
    vs->vnext = lo;
    mmu_vset(vs, 0, MMU_VRES);
    return 1;
}

// ... a process's gone with it: every block made for them back to the heap,
// under mmu_ulock (the record is the caller's to free after). Page 0's block
// of tops, top, mid and leaf are one block, the first.
static void mmu_vgone(struct vspace *vs) {
    int *s, *t, *m, *s0, *t0, *m0;
    int h, i, j, k;
    if (vs->whole) return;
    s0 = (int *)vs->vroot[0];
    t0 = s0 ? (int *)s0[0] : 0;
    m0 = t0 ? (int *)t0[0] : 0;
    h = 0;
    while (h < MMU_VROOTS) {
        if ((s = (int *)vs->vroot[h])) {
            i = 0;
            while (i < MMU_VSUP) {
                if ((t = (int *)s[i])) {
                    j = 0;
                    while (j < MMU_VTOP) {
                        if ((m = (int *)t[j])) {
                            k = 0;
                            while (k < MMU_VMID) {
                                if (m[1 + k] && !(m == m0 && !k)) free((char *)m[1 + k]);
                                ++k;
                            }
                            if (m != m0) free((char *)m);
                        }
                        ++j;
                    }
                    if (t != t0) free((char *)t);
                }
                ++i;
            }
            if (s != s0) free((char *)s);
        }
        ++h;
    }
    if (s0) free((char *)s0);
    memset((char *)vs->vroot, 0, MMU_VROOTS * sizeof(int));
}

// ---- user memory ----
//
// A region is whole pages, page-aligned, cut from one heap block (raw)
// N + 4095 bytes long -- or, a block a task asks for, none: its pages are
// frames from anywhere, each as it is first touched (mmu_lazy). Its
// bookkeeping is the kernel's, in an SL4B
// object, never in the pages themselves: a task can write those, and a
// header there would let it point the kernel's frees anywhere. Every
// page knows its region (mmu_pg, the kernel's map of all memory by page),
// which is how a free finds it and how a fault says whose an address is.
//
// UR_BLOCK   one allocation: an image's code or data, a stack, argv, or
//            a block a task asked for
// UR_CHUNK   pages a task's small blocks are cut from, a page at a time
// UR_SLAB    one page of a chunk, cut into blocks of one size
//
// A region is unowned (owner 0) from umalloc until mmu_adopt gives it to
// the task it was made for; only then is it mapped.
enum { UR_BLOCK = 1, UR_CHUNK = 2, UR_SLAB = 3 };
// Small blocks: 16 to 2048 bytes in eight sizes, from chunks of 16 pages
enum { UR_SMALL = 2048, UR_CLASSES = 8, UR_CHUNK_PAGES = 16 };

struct urgn {
    int kind;                  // UR_*
    int base;                  // the first page
    int npages;
    int raw;                   // the heap block to free; 0 for a slab
    int flags;                 // PTE_* it is mapped with
    struct task *owner;        // 0 until adopted
    int shared;                // a cached library's code: mapped, never freed
    int heap;                  // what the task asked for (or its entry page): freed with its heap
    int *dir;                  // the space it is mapped in, where its pages are named: its owner's, or a vfork parent's
    int guard;                 // its first page is a stack's guard: never mapped
    int code;                  // an image's code: read-only, but a C4KE program's (mmu_fault)
    int va;                    // its user address (base's, with no window)
    int swapped;               // its pages put out to the host's swap (their slots in their home: mmu_home)
    int lazy;                  // no memory of its own: each page a frame of its own from first use (mmu_lazy)
    int map;                   // a map's (mmap.c): each page made at its first use, as mmap.c says (mmu_mapregion)
    int canout;                // a block of what its task asked for, mapped: its pages may go out (MMU_RCAN)
    int canmove;               // a task's, mapped: its pages may be copied elsewhere in memory (MMU_RCAN)
    int *peer[2];              // spaces it is lent to, read-only (SYS_MAPFROM)
    int pva[2];                // ... and where each has it, its view (umapfrom)
    int *fk;                   // a fork's: how many of it and its copies there are (mmu_copy), or 0
    struct vspace *vs;         // the books it is in: its owner's, or the window's (plan-procspace P4)
    struct urgn *next;         // the owner's regions
    // UR_SLAB
    int size;                  // its blocks' size
    int nfree;
    int used[8];               // a bit a block, 256 at most
    struct urgn *snext;        // the owner's next slab of this size
    // UR_CHUNK: pages not yet made slabs
    int left;
};
// ... kept as what it says changes; its task's half is TF_PAGEOK
//
// A page may go out only if it is what the task asked for: the kernel uses an
// image, a stack and arguments between one trap and the next, and they could not
// come back when there is no room. But any page of a task's, once the kernel knows
// it by its user address (mmu_adopt), may be copied to another frame: the address
// stays, and nothing else knows. Not code shared with other spaces, nor a page a
// device has used (PTE_PIN). And not one page of code alone: the machine reads an
// opcode and its operand with one offset, so an opcode that is the last word of a
// page wants the next page next to it in memory, or the task faults for good
// (MMU_FK_SPLIT, docs/c4ix-mmu.md 5). Nor one page of a stack: libjs keeps a word
// either side of sp in one run of memory (its stack window), so with sp at a page's
// end and the next page's frame not next to it, the instruction faults on a page
// that is there, runs again, and faults again, for ever (test-c4ix-movable's
// mover, 2026-11-12). Code and stacks move whole (mmu_rerun, mmu_wholeof).
#define MMU_WHOLE(r) (((r)->flags & PTE_X) || (r)->guard)
#define MMU_RCAN(r) ((r)->canout = (r)->kind == UR_BLOCK && (r)->heap && !(r)->shared && !(r)->guard && !(r)->code && (!((r)->flags & PTE_X) || (r)->npages == 1) && (r)->dir && (r)->owner, (r)->canmove = ((r)->kind == UR_BLOCK || (r)->kind == UR_CHUNK) && !(r)->shared && (r)->dir && (r)->owner)
// (a shared map's object has no owner: each of its views' tasks is asked, mmu_objviews)
//
// Nor a page of a region that has a fork's copy, or is one, while another of
// them lives (their count: urgn.fk, mmu_forked), until it is alone again: a child that ends soon -- most do, at an exec -- had its
// pages, and its parent's, moved up the heap at every other task's end
// (forktest on threads: 41 blocks moved, where 3 were, and the heap's use
// not flat), as before plan-procspace P4, when the kernel's map had one of
// them and marked them all PTE_ALIAS.
#define MMU_FORKED(r) ((r)->fk && *(r)->fk > 1)
#define mmu_forked(r) MMU_FORKED(r)
#define mmu_canout(r) ((r) && (r)->canout && ((r)->map == 2 || TF_PAGEOK((r)->owner)) && !mmu_forked(r))
#define mmu_canmove(r) ((r) && (r)->canmove && (!MMU_WHOLE(r) || (r)->npages == 1) && ((r)->map == 2 || TF_PAGEOK((r)->owner)) && !mmu_forked(r))

// R into books VS (0: none, R going), under mmu_ulock: a process's count
// their regions, and those of a process gone go with the last of them. (A
// region of a vfork child's or a thread's is in its root's books, and may
// outlive it: a vfork child's stack, freed after its execve; mmu_task_done.)
static void mmu_vsto(struct urgn *r, struct vspace *vs) {
    struct vspace *o;
    o = r->vs;
    r->vs = vs;
    if (r->kind == UR_SLAB) return;
    if (vs && vs != &mmu_win) ++vs->held;
    if (o && o != &mmu_win && --o->held <= 0 && o->gone) {
        mmu_vgone(o);
        free((char *)o);
    }
}

static struct urgn *mmu_lastin;   // the block whose pages last came back (swap, mmu_bringin's log)
static struct urgn *mmu_runr;     // ... and the one whose pages are going out (mmu_out's log)
static int mmu_runn, mmu_runva, mmu_runshot, mmu_runlater, mmu_runon;
static int mmu_runid;             // ... its task, and the task's name, as they were when the run began
static char mmu_runname[32];
static int mmu_quiet;             // reclaim for mmu_kalloc, which the kernel's log itself calls: no log
static void mmu_runlog();
// Swap's lines, SWAP_LINES a second of the machine's clock and the rest
// counted: a build bigger than memory puts pages out at every fault, and
// a 64 KB log of nothing else has lost the line that said why a program
// stopped (umem_alloc's)
enum { SWAP_LINES = 4 };
static int mmu_lsec, mmu_lsaid, mmu_lhush;
static int mmu_say() {
    int s;
    s = __time() / 1000;
    if (s != mmu_lsec) {
        if (mmu_lhush) klog("swap: %d lines more of pages out and back in, not said\n", mmu_lhush);
        mmu_lsec = s;
        mmu_lsaid = 0;
        mmu_lhush = 0;
    }
    if (mmu_lsaid < SWAP_LINES) { ++mmu_lsaid; return 1; }
    ++mmu_lhush;
    return 0;
}

static struct sl4b_cache *mmu_rcache;
static int *mmu_pg;            // a page's region, by page number

static void mmu_setpg(struct urgn *r, int base, int n, struct urgn *v) {
    int k;
    k = 0;
    while (k < n) { mmu_pg[(base >> 12) + k] = (int)v; ++k; }
}

// R's pages of memory no longer its: only where they still say R. Its
// block may have gone back to the heap already -- every page moved or put
// out (mmu_move, mmu_pageout, mmu_contig) -- and be another region's now,
// whose pages these are (mmu_rgn, and so mmu_uva, must find that one)
static void mmu_unsetpg(struct urgn *r) {
    int k;
    k = 0;
    while (k < r->npages) {
        if (mmu_pg[(r->base >> 12) + k] == (int)r) mmu_pg[(r->base >> 12) + k] = 0;
        ++k;
    }
}

// Whose memory a task's region is: a vfork child allocates for its parent
static struct task *mmu_root_slow(struct task *t) {
    while (t->vfparent) t = t->vfparent;
    return t;
}
#define mmu_root(t) ((t) && (t)->vfparent ? mmu_root_slow(t) : (t))
static int *mmu_dir_of(struct task *t);
// T's space (mmu_dir_of), in the common case without a call: not a vfork
// child, its space made
#define MMU_DIR(t) (!(t)->vfparent && (t)->mmdir ? (int *)(t)->mmdir : mmu_dir_of(t))

// The region at P (in memory, or at its user address), or 0: at a user
// address in the zone, the window's books say; past it, T's (a vfork
// child's or a thread's: its root's), where T's books have that page handed
// out, and otherwise the window's -- a shared map's object made MAP_FIXED
// at a space's own addresses (mmu_viewat), or nothing.
static struct urgn *mmu_rgn_in(int p, struct task *t) {
    struct vspace *vs;
    int *w;
    if (mmu_uoff && p >= mmu_uoff) {
        if (p - mmu_uoff >= MMU_WINPAGES * MMU_PAGE) return 0;
        if (MMU_INZONE(p)) return MMU_VRGN(&mmu_win, p);
        // (MMU_VS written out: every free a program makes comes here)
        if (t && t->vfparent) t = mmu_root_slow(t);
        if (t && (vs = (struct vspace *)t->mmvs) && (w = mmu_vw(vs, (p - mmu_uoff) >> 12)) && *w)
            return *w == MMU_VRES ? 0 : (struct urgn *)*w;
        return MMU_VRGN(&mmu_win, p);
    }
    if (p < MMU_PAGE || p >= mmu_memsize) return 0;
    return (struct urgn *)mmu_pg[p >> 12];
}

// ... the running task's
static struct urgn *mmu_rgn(int p) {
    return mmu_rgn_in(p, sched_current());
}

// How far into R the address P is, memory's or user mode's
static int mmu_off(struct urgn *r, int p) {
    return mmu_uoff && p >= mmu_uoff ? p - r->va : p - r->base;
}

// A region's memory as user mode sees it, and a user address as memory has it
int mmu_uva(int p) {
    struct urgn *r;
    if (!mmu_uoff || !p || p >= mmu_uoff || !(r = mmu_rgn(p))) return p;
    return r->va + (p - r->base);
}

static int *mmu_curdir();

// ... the frame behind user address P as kernel mode reaches it now: through
// the running task's space, or the zone's map
int mmu_phys(int p) {
    int *e, *d;
    if (!mmu_uoff || p < mmu_uoff) return p;
    if (((d = mmu_curdir()) && (e = MMU_PTE0(d, p)) && (*e & PTE_P)) ||
        (mmu_zdir && (e = MMU_PTE0(mmu_zdir, p)) && (*e & PTE_P)))
        return (*e & ~(MMU_PAGE - 1)) | (p & (MMU_PAGE - 1));
    return p - mmu_uoff;
}

// Where a region nobody has is named: its books' space -- the zone's map
// for the window's, or the space of the task it is being made for
#define MMU_NDIR(r) ((r)->vs && (r)->vs->dir ? (r)->vs->dir : mmu_zdir)

// R in that map, or out of it
static void mmu_kmap(struct urgn *r, int on) {
    if (mmu_uoff) mmu_map(MMU_NDIR(r), r->va, r->base, r->npages * MMU_PAGE, on ? PTE_P | PTE_U | PTE_W : 0);
}

// ---- a page's home (plan-procspace P3, P4) ----
//
// What says where a page of a region is, is its home: the entry of the
// space the region is mapped in (its owner's, MMU_HOMEDIR) -- or, for what
// no one space has (a shared map's object, a library's code, a region
// nobody owns any more), the zone's map's (mmu_zdir); for one made for a
// task that is not its yet, the space it is being made in (MMU_NDIR). A small
// block's slab's page is its chunk's, in its owner's space. The entry has
// its frame, mapped (PTE_P); or, not present, its slot while the page is out
// on swap or has never been touched (PTE_SWAP, and PTE_ZERO for one never
// touched); or, not present and no slot, the frame of a page that is not to
// be mapped (a stack's guard, a map's page that is PROT_NONE, a page taken
// out of its space while it moves); or 0, nothing. Swap, the faults, the
// moves and the frees all go by it; kernel mode reaches a user address
// through the running task's own directory (UDIR, at each switch), where
// the engine finds a page out by its slot (kswap). So a table of a space is
// made before a page's home is written there: a page with no table for its
// home has none (mmu_rmap, mmu_pagein, mmu_mapin make them first).
#define MMU_HOMEDIR(r) ((r)->kind == UR_SLAB ? ((r)->owner ? MMU_DIR((r)->owner) : mmu_zdir) : \
    (r)->dir && (r)->dir != mmu_dir && (r)->map != 2 && (r)->owner ? (r)->dir : MMU_NDIR(r))
static int *mmu_home(struct urgn *r, int va) {
    int *d;
    d = MMU_HOMEDIR(r);
    return MMU_PTE0(d, va);
}
// ... the frame an entry names, mapped or not: 0 for none (out, or nothing)
#define MMU_EFRAME(e) ((*(e) & PTE_SWAP) && !(*(e) & PTE_P) ? 0 : *(e) & ~(MMU_PAGE - 1))
// A page a fork's copies share, read-only till one writes it: copy-on-write
// (mmu_cow, plan-procspace P7). The bit the engines knew as PTE_ALIAS, which
// they look at only with MMU_TDIR set, and nothing sets it since P4
#define PTE_COW PTE_ALIAS
static int mmu_cow(struct urgn *r, int va);
static int *mmu_fref;          // each frame's holders past the first (below)

// Is R's page at VA out?
static int mmu_isout(struct urgn *r, int va) {
    int *h;
    h = mmu_home(r, va);
    return h && !(*h & PTE_P) && (*h & PTE_SWAP);
}

// What a region is called by its users: its base, past its guard page
static int mmu_start(struct urgn *r) {
    return r->base + (r->guard ? MMU_PAGE : 0);
}


// T's address space: a vfork child's is its parent's, whose memory it
// is using; a kernel task has none. Made on first use, with the shared
// libraries' slot pages in it, and its books (none for it, and there is
// no space) -- or made before the task, for what is loaded for it
// (mmu_load_into), and given to it (mmu_space_take).
static int mmu_nslotpages;
static int mmu_slotva[8], mmu_slotpa[8];

// A space, its directory and (with the window) its books: 0 if there is
// not the memory
static struct vspace *mmu_space_make(int **dp) {
    struct vspace *vs;
    int *d;
    int k;
    if (!(d = (int *)mmu_dirpage())) return 0;
    vs = 0;
    if (mmu_uoff && (!(vs = (struct vspace *)malloc(sizeof(struct vspace))) || !mmu_vinit(vs, MMU_WINPAGES, MMU_ZPAGES, 0))) {
        if (vs) free((char *)vs);
        klock_take(mmu_ulock);
        mmu_dirpage_free((int)d);
        klock_drop(mmu_ulock);
        return 0;
    }
    if (vs) vs->dir = d;
    k = 0;
    while (k < mmu_nslotpages) { mmu_map(d, mmu_slotva[k], mmu_slotpa[k], MMU_PAGE, PTE_P | PTE_U); ++k; }
    *dp = d;
    return vs;
}

static int *mmu_dir_of(struct task *t) {
    struct vspace *vs;
    int *d;
    t = mmu_root(t);
    if (!t || t->privs != PRIV_USER) return mmu_dir;
    if (t->mmdir) return (int *)t->mmdir;
    d = 0;
    if (!(vs = mmu_space_make(&d)) && !d) return mmu_dir;
    t->mmvs = (int)vs;
    t->mmdir = (int)d;
    return d;
}

// The running task's space, kernel mode's way into user addresses (UDIR): 0
// for a kernel task, which has the zone's
static int *mmu_curdir() {
    struct task *t;
    if (!(t = sched_current()) || !(t = mmu_root(t)) || t->privs != PRIV_USER || !t->mmdir) return 0;
    return (int *)t->mmdir;
}

// ... and where there is no page for it, pages put out to make one
// (mmu_kalloc), as for a table (mmu_pte_out): what a task becoming a user
// task does (mmu_adopt), before it has frames of its own that would move.
// Without it, a space that could not be made was the kernel's own, empty
// directory, and the task's regions were mapped into that.
static int *mmu_dir_out(struct task *t) {
    int *d;
    int raw;
    if ((d = mmu_dir_of(t)) != mmu_dir || !(t = mmu_root(t)) || t->privs != PRIV_USER) return d;
    if (sizeof(int) == 8) {
        // a two-page directory from the room made, as mmu_dir_of makes one
        if (!(raw = (int)mmu_kalloc(3 * MMU_PAGE))) return d;
        free((char *)raw);
        return mmu_dir_of(t);
    }
    if (!(raw = (int)mmu_kalloc(2 * MMU_PAGE))) return d;
    mmu_pages_add(raw, 2);
    return mmu_dir_of(t);
}

// T is done with its space (task_destroy, and execve's old one): its
// tables go back to the page list. What was mapped in it is freed by name.
static void mmu_dir_free(int *d) {
    int *m;
    int k, j;
    if (!d || d == mmu_dir) return;
    // kernel mode here goes by the zone's map from now (the task's own
    // trap, an exit or execve, may still look before it switches)
    if (mmu_zdir && mmu_udirs[cpu_self->id] == (int)d) {
        mmu_udirs[cpu_self->id] = (int)mmu_zdir;
        *(int *)MMU_UDIR = (int)mmu_zdir;
    }
    // (with three levels, each mid table's tables, then it)
    k = 0;
    while (k < (MMU_L3 ? 512 : MMU_DENTS)) {
        if (d[k] & PTE_P) {
            if (MMU_L3) {
                m = (int *)(d[k] & ~(MMU_PAGE - 1));
                j = 0;
                while (j < 512) {
                    if (m[j] & PTE_P) { mmu_page_free(m[j] & ~(MMU_PAGE - 1)); --mmu_ntables; }
                    ++j;
                }
            }
            mmu_page_free(d[k] & ~(MMU_PAGE - 1));
            --mmu_ntables;
        }
        ++k;
    }
    mmu_dirpage_free((int)d);
}

// ---- lent memory outlives its owner by a moment ----
//
// A region lent to another space (SYS_MAPFROM) that its owner gives up --
// it exited and was reaped, or it freed the block -- leaves the owner's
// space at once, and the borrower's a second later (MMU_LENT_MS,
// mmu_lent_expire from task_reap). The desktop draws a window's frames
// from such pages until it sees by the pipe that the program has gone,
// and a blit it queued before then is read by the display after: with
// the pages out of its space at once, that read was the desktop's page
// fault, and it was killed (test-desktop after net &, where the shell
// reaped the game first: gate g4, 2026-12-27). Until then the region is
// nobody's (no owner, no space of its own), so the borrower's next
// SYS_MAPFROM of it is refused and that draw is black. Sixteen at most
// wait; past that one goes at once, as all of them did before.
#define MMU_LENT_MS 1000
#define MMU_LENT_MAX 16
static struct urgn *mmu_lentq[MMU_LENT_MAX];
static int mmu_lentat[MMU_LENT_MAX];
int mmu_nlent;

// Space D, with books VS, done with: its tables back to the page list, and
// its books, unless a region is in them still (mmu_vsto). What was mapped in
// it was freed by name.
static void mmu_space_end(int *d, struct vspace *vs) {
    int k;
    klock_take(mmu_ulock);
    // a borrower gone first: a waiting region forgets its space
    k = 0;
    while (k < mmu_nlent) {
        if (mmu_lentq[k]->peer[0] == d) mmu_lentq[k]->peer[0] = 0;
        if (mmu_lentq[k]->peer[1] == d) mmu_lentq[k]->peer[1] = 0;
        ++k;
    }
    mmu_dir_free(d);
    if (vs) vs->dir = 0;
    if (vs && vs->held > 0) { vs->gone = 1; vs = 0; }
    if (vs) mmu_vgone(vs);
    klock_drop(mmu_ulock);
    if (vs) free((char *)vs);
}

void mmu_task_done(struct task *t) {
    if (!mmu_on || !t->mmdir) return;
    mmu_space_end((int *)t->mmdir, (struct vspace *)t->mmvs);
    t->mmvs = 0;
    t->mmdir = 0;
}

// ---- a space made before its task (plan-procspace P4) ----
//
// A program is loaded -- its image, its libraries' data, its stack and
// arguments -- before the task that runs it is a user task, spawned or
// execve'd: so the space it will have is made first, and what the kernel
// makes for it meanwhile is made there (mmu_load_into: its addresses from
// that space's books, its home that space's map), and the space is the
// task's once it takes it (mmu_space_take) -- or ends, where the load failed
// (mmu_space_take, with no task). An execve's new image has a new space, the old one going
// whole (X5). 0 where there is no window (what is made is the heap's, as it
// was), or not the memory (then the running task's own, as before).
int mmu_space_new() {
    int *d;
    if (!mmu_on || !mmu_uoff) return 0;
    d = 0;
    return (int)mmu_space_make(&d);
}

static struct vspace *mmu_bootload;   // ... before there is a task (the first spawns)

// What the kernel makes for a task from now (umalloc, umalloc_stack) is made
// in space VS, 0 for the running task's own: what it was, returned, to put back
int mmu_load_into(int vs) {
    struct task *t;
    int o;
    if (!(t = sched_current())) { o = (int)mmu_bootload; mmu_bootload = (struct vspace *)vs; return o; }
    o = t->mmload;
    t->mmload = vs;
    return o;
}

// ... the books that is: the space loaded into, else the running user
// task's, else the window's (a kernel task's stack)
static struct vspace *mmu_loadvs() {
    struct task *t;
    if (!mmu_uoff) return &mmu_win;
    if (!(t = sched_current())) return mmu_bootload ? mmu_bootload : &mmu_win;
    if (t->mmload) return (struct vspace *)t->mmload;
    t = mmu_root(t);
    return t->privs == PRIV_USER && t->mmvs ? (struct vspace *)t->mmvs : &mmu_win;
}


// T's word, for this CPU's user mode: a 32-bit program's is the 32-bit
// engine's (plan-compat32). Written when it changes, at a switch, and at an
// execve that changes it
void mmu_wmode(struct task *t) {
    if (mmu_compat && t && mmu_wmodes[cpu_self->id] != (t->w32 ? 32 : 0)) {
        mmu_wmodes[cpu_self->id] = t->w32 ? 32 : 0;
        *(int *)MMU_WMODE = mmu_wmodes[cpu_self->id];
    }
}

// Kernel mode's way into user addresses on this CPU (MMU_UDIR): D, written
// when it changes
static void mmu_udir(int d) {
    if (mmu_udirs[cpu_self->id] != d) { mmu_udirs[cpu_self->id] = d; *(int *)MMU_UDIR = d; }
}

// Space D as kernel mode's way in, for a moment: where the kernel reaches,
// by its user address, a page of a task's that is out on swap, whoever is
// running (uspace_copy: the engine reads the host's copy by the slot D has,
// kswap). What was there is returned, for mmu_kreach_end to put back.
static int mmu_kreach(int *d) {
    int o;
    if (!mmu_on || !d) return 0;
    o = mmu_udirs[cpu_self->id];
    mmu_udir((int)d);
    return o;
}
static void mmu_kreach_end(int o) { if (o) mmu_udir(o); }

// The switch (loader_switch, at every one): the incoming task's space on
// this CPU, for user mode (PTBR) and for kernel mode's reach into user
// addresses (UDIR: plan-procspace P3, before which UDIR was always the
// kernel's map of every user address). A kernel task's UDIR is the zone's
// map; its PTBR is the last one in: it runs untranslated, and the user task
// it is likely to go back to finds its own still there. A user task whose
// space could not be made (mmu_dir, empty) has the zone's map too. (MMU_TDIR,
// the space a fork's copies were told apart by, is not written: none is
// marked, plan-procspace P4.)
void mmu_switch(struct task *t) {
    int d;
    cpu_self->okva = 0 - 1;
    if (!mmu_on) return;
    d = t && t->privs == PRIV_USER ? (int)MMU_DIR(t) : 0;
    if (mmu_zdir) mmu_udir(d && d != (int)mmu_dir ? d : (int)mmu_zdir);
    if (!d) return;
    mmu_loaded[cpu_self->id] = d;
    mmu_wmode(t);
    if (*(int *)MMU_PTBR != d) *(int *)MMU_PTBR = d;
    // A page went to swap from a space no CPU was running, perhaps this
    // one, which this CPU may still hold translations of: the TLB's
    // shootdown, at the one moment it matters, before the space runs
    else if (mmu_gen && mmu_seen[cpu_self->id] != mmu_gen) *(int *)MMU_FLUSH = 1;
    if (mmu_gen) mmu_seen[cpu_self->id] = mmu_gen;
    mmu_iopm(t);
}
// Page 0's windows for user task T, by its ids as they are now (U3): the
// CPU-local one for anybody; the display and the sound card for root and
// the seat's user; the devices' (disks, network card, hypervisor) for a
// task of root's that asked (SYS_IOPERM) -- so a program that asked as root
// and then became somebody else has them no more. Again wherever a running
// task's ids change (SYS_CRED, exec).
void mmu_iopm(struct task *t) {
    struct task *c;
    int d;
    if (!mmu_on || !t || t->privs != PRIV_USER) return;
    c = CRED(t);
    d = IOPM_LOCAL;
    if (!c->euid) d = MMU_IOPM_USER | (mmu_root(t)->iopm & IOPM_DEV);
    else if (c->ruid == seat_uid) d = MMU_IOPM_USER;
    if (*(int *)MMU_IOPM != d) *(int *)MMU_IOPM = d;
}

// SYS_IOPERM: c4bb's device registers for T (bits, IOPM_DEV), as Linux's
// ioperm gives a process its ports. persist asks, to write drive 1.
int mmu_ioperm(struct task *t, int bits) {
    t = mmu_root(t);
    if (!t || t->privs != PRIV_USER) return -1;
    t->iopm = bits & IOPM_DEV;
    if (mmu_on) mmu_switch(t);
    return 0;
}

static int mmu_raw(int np);
static int mmu_contig(struct urgn *r);

// SYS_MAPFROM: N bytes at VA, the memory of a task T started (or one its
// tasks did), readable in T's space too: the address there of VA's byte
// (umapfrom), or -1. The view is at an address of T's own (Q8b): every
// space hands out its own, so VA in T's space is likely T's own memory. All
// the regions the bytes are in have one view, a run of T's addresses handed
// out for them (MMU_VRES in T's books: nobody's, so T's frees find nothing
// there), and asked again, the same view: the desktop asks at each draw.
// Some of them lent to T already and some not, or lent with views apart:
// -1. What a compositor needs: the desktop draws a window's framebuffer,
// the program's own memory, by handing the display that address
// (GUI_BLIT8), which the display checks against the desktop's space. The
// pages are pinned, so they stay where they are, and leave T's space when
// their owner frees them (mmu_release). Without the MMU there is nothing
// to do, and the address is VA.
static int mmu_ancestor(struct task *a, struct task *t) {
    int n;
    n = 0;
    while (t && t != a && n < 64) { t = t->parent ? task_get(t->parent) : 0; ++n; }
    return t == a;
}

static void mmu_pin(struct urgn *r);

// The region at VA of a task T started (or one its tasks did) -- of A or
// one A started, A being T or one of those -- by their books: 0 if none of
// them has one there, or more than one does (a fork's copies, or two
// programs' memory: each space has its own addresses, whose is meant cannot
// be told)
static struct urgn *mmu_lender(struct task *t, struct task *a, int va) {
    struct task *x;
    struct urgn *r, *f;
    f = 0;
    x = task_first();
    while (x) {
        if (x != t && x->privs == PRIV_USER && !x->vfparent && x->mmvs &&
            (r = MMU_VRGN((struct vspace *)x->mmvs, va)) && mmu_ancestor(a, x)) {
            if (f) return 0;
            f = r;
        }
        x = x->next;
    }
    return f;
}

// The chunk slab S was cut from
static struct urgn *mmu_chunkof(struct urgn *s) {
    struct urgn *c;
    c = s->owner ? (struct urgn *)s->owner->urgns : 0;
    while (c && !(c->kind == UR_CHUNK && s->va >= c->va && s->va < c->va + c->npages * MMU_PAGE)) c = c->next;
    return c;
}
static int mmu_bringall(struct urgn *r);
static int mmu_bringin(struct urgn *r, int va);
static void mmu_frames_release(struct urgn *r, int *d);
static void mmu_release(struct urgn *r);
static int mmu_cnew(int raw, int base, int np, int used);
static int mmu_mapfault(struct task *t, struct urgn *r, int va, int info);
static int mmu_mapin(struct task *t, struct urgn *r, int va, int fl, int *d);
static int mmu_mapfl(struct urgn *r, int va);
static int mmu_objout(struct urgn *r, int va);
static void mmu_objaround(struct task *t, struct urgn *r, int va, int *d);
static int mmu_objmove(struct urgn *r, int va, struct fchunk *from, int out);

// The region of a task T started at VA (of A's, or of one A started) that T
// may see, or 0: a small block's page is its chunk's, which is what is lent
static struct urgn *mmu_lendable(struct task *t, struct task *a, int va) {
    struct urgn *r;
    if ((r = mmu_lender(t, a, va)) && r->kind == UR_SLAB) r = mmu_chunkof(r);
    if (!r || !r->owner || r->owner == t || !mmu_ancestor(t, r->owner) || !r->dir) return 0;
    // another user's, or a setuid program's (not dumpable, U2): root's to see alone
    if (!task_mayinto(t, r->owner)) return 0;
    return r;
}

int mmu_mapfrom(struct task *t, int va, int n, int pid) {
    struct urgn *r;
    struct task *a;
    int *d, *e;
    int end, k, p, s0, delta, lent, fresh, pv;
    // without the MMU there is no mapping to make, but the memory is lent
    // all the same: its owner keeps it until it is reaped (task_lend)
    if (!mmu_on) { task_lend(t, va, n); return va; }
    t = mmu_root(t);
    if (!t || t->privs != PRIV_USER || n <= 0 || !mmu_uoff) return 0 - 1;
    // whose: PID's, or one PID started (one T started), or any T started
    a = t;
    if (pid && (!(a = task_get(pid)) || a == t || !mmu_ancestor(t, a))) return 0 - 1;
    d = mmu_dir_of(t);
    end = va + n;
    // each region, and whether it is lent to T already, and where
    s0 = 0; delta = 0; lent = 0; fresh = 0;
    p = va & ~(MMU_PAGE - 1);
    while (p < end) {
        if (!(r = mmu_lendable(t, a, p))) return 0 - 1;
        if (!s0) s0 = r->va;
        k = r->peer[0] == d ? 0 : r->peer[1] == d ? 1 : 0 - 1;
        if (k >= 0) {
            if (lent && r->pva[k] - r->va != delta) return 0 - 1;
            delta = r->pva[k] - r->va;
            lent = 1;
        } else {
            if (r->peer[0] && r->peer[1]) return 0 - 1;   // lent to two already
            if (r->swapped && !mmu_bringall(r)) return 0 - 1;
            // (pages a fork's copies share: its own, which the view keeps, P7)
            k = 0;
            while (k < r->npages && mmu_cow(r, r->va + k * MMU_PAGE)) ++k;
            if (k < r->npages) return 0 - 1;
            fresh = 1;
        }
        p = r->va + r->npages * MMU_PAGE;
    }
    if (lent && fresh) return 0 - 1;
    if (lent) return va + delta;
    // a view for them all, in T's books
    klock_take(mmu_ulock);
    pv = mmu_valloc(MMU_VS(t), (p - s0) / MMU_PAGE);
    klock_drop(mmu_ulock);
    if (!pv) return 0 - 1;
    delta = pv - s0;
    p = va & ~(MMU_PAGE - 1);
    while (p < end && (r = mmu_lendable(t, a, p))) {
        k = r->peer[0] ? 1 : 0;
        r->peer[k] = d;
        r->pva[k] = r->va + delta;
        TF_SET(r->owner, TF_LENT);           // its frees take the kernel lock from now on
        mmu_pin(r);
        // page by page, wherever each is: one that has been out came
        // back into any frame. The frames as the lender's own space
        // has them (its home, plan-procspace P2 X2)
        k = 0;
        while (k < r->npages) {
            if ((e = mmu_home(r, r->va + k * MMU_PAGE)) && (*e & PTE_P))
                mmu_map(d, r->va + delta + k * MMU_PAGE, *e & ~(MMU_PAGE - 1), MMU_PAGE, PTE_P | PTE_U);
            ++k;
        }
        p = r->va + r->npages * MMU_PAGE;
    }
    return va + delta;
}

// A region of N bytes, unowned and unmapped: the kernel's until adopted.
// Its user address is from books VS -- the space of the task it is for, or
// the window's -- and it is in that space's map from the start (its home
// until it is given: mmu_rmap).
static struct urgn *mmu_region(int n, int kind, struct vspace *vs) {
    struct urgn *r;
    int raw, np;
    np = (n + MMU_PAGE - 1) / MMU_PAGE;
    if (np < 1) np = 1;
    if (!(r = (struct urgn *)sl4b_alloc(mmu_rcache))) return 0;
    if (!(raw = mmu_raw(np))) { sl4b_free(mmu_rcache, (char *)r); return 0; }
    r->kind = kind;
    r->raw = raw;
    r->base = (raw + MMU_PAGE - 1) & ~(MMU_PAGE - 1);
    r->npages = np;
    r->va = r->base;
    // user addresses that are physical stay where the tables reach: a block
    // the heap gave past that is not a task's (plan-bigva B1a; plan-bigva's
    // B3 puts the window above memory instead)
    if (!mmu_uoff && MMU_PAST(r->base + np * MMU_PAGE - 1)) {
        free((char *)raw);
        sl4b_free(mmu_rcache, (char *)r);
        return 0;
    }
    klock_take(mmu_ulock);
    // (made for a task, not yet its: the space it will be adopted into)
    r->vs = 0;
    mmu_vsto(r, vs);
    if (mmu_uoff && !(r->va = mmu_valloc(r->vs, np))) {
        mmu_vsto(r, 0);
        klock_drop(mmu_ulock);
        free((char *)raw);
        sl4b_free(mmu_rcache, (char *)r);
        return 0;
    }
    mmu_setpg(r, r->base, np, r);
    if (mmu_uoff) mmu_setvpg(r->vs, r->va, np, (int)r);
    klock_drop(mmu_ulock);
    // its frames, the block's record counting them (stage 9: swap moves
    // them a page at a time)
    if (mmu_uoff && !mmu_cnew(raw, r->base, np, 1)) {
        klock_take(mmu_ulock);
        mmu_setpg(r, r->base, np, 0);
        mmu_setvpg(r->vs, r->va, np, 0);
        mmu_vfree(r->vs, r->va, np);
        mmu_vsto(r, 0);
        klock_drop(mmu_ulock);
        free((char *)raw);
        sl4b_free(mmu_rcache, (char *)r);
        return 0;
    }
    if (mmu_uoff) mmu_fvaset(r->base, r->vs, r->va, np);
    mmu_kmap(r, 1);
    return r;
}

// A region of N bytes with no memory yet (umem_alloc's blocks): user
// addresses, and for each page a slot of swap's that the host has never
// written, which is a page of zeros (devices.js swapOp). So the first
// touch is a page fault like any other, and brings the page "back" into
// a frame of its own (mmu_fault, mmu_bringin), from wherever there is
// one; the kernel's reads of a page not touched yet are zeros, and its
// first write makes the host's copy. A task may ask for more than the
// machine has free, up to swap's size: what it uses is what it holds,
// and swap makes the room (mmu_clock). 0 with no window, or no swap. In
// books VS, its slots in their space's map.
static struct urgn *mmu_lazy(int n, struct vspace *vs) {
    struct urgn *r;
    int *e;
    int np, k, s;
    np = (n + MMU_PAGE - 1) / MMU_PAGE;
    if (!mmu_uoff || !mmu_swapok || np < 1 || mmu_sfree < np) return 0;
    // not where there is too little to page it in: two programs would put
    // each other's pages out for ever, where a heap block would have
    // failed and said so (a desktop boot in 12 MB went 32 billion cycles
    // without coming up); then the block is a heap block, or nothing
    if (mmu_pageroom() < MMU_MINROOM) return 0;
    if (!(r = (struct urgn *)sl4b_alloc(mmu_rcache))) return 0;
    r->kind = UR_BLOCK;
    r->npages = np;
    r->lazy = 1;
    klock_take(mmu_ulock);
    r->vs = 0;
    mmu_vsto(r, vs);
    if (!(r->va = mmu_valloc(r->vs, np))) { mmu_vsto(r, 0); klock_drop(mmu_ulock); sl4b_free(mmu_rcache, (char *)r); return 0; }
    mmu_setvpg(r->vs, r->va, np, (int)r);
    klock_drop(mmu_ulock);
    k = 0;
    while (k < np) {
        if (!(e = mmu_pte(MMU_NDIR(r), r->va + k * MMU_PAGE, 1)) || (s = mmu_salloc()) < 0) break;
        *e = (s << 12) | PTE_SWAP | PTE_ZERO;
        ++r->swapped;
        ++k;
    }
    if (k < np) { mmu_release(r); return 0; }
    return r;
}

// Map R into its owner's space: its pages' home there from now (mmu_home),
// and out of the zone's map. 0, and nothing changed, where there was no
// memory for a table that takes (pages put out to make one first,
// mmu_pte_out). A lazy region's pages are mapped one at a time as they come
// in; until then its space has each one's slot. A stack's guard page is
// named, not mapped: below the stack, so running off the end is a fault
// where it happens, not a write over whatever is below. Where the owner's
// space could not be made, R stays the zone's.
static int mmu_rmap(struct urgn *r, int flags) {
    int *e, *u, *d, *z;
    int k, j, n, va, pass;
    d = mmu_dir_of(r->owner);
    // where it is named until now: the zone's map, or (made in the space it
    // is for, as a program's image and heap are) the owner's own
    z = MMU_NDIR(r);
    if (d != mmu_dir && r->lazy) {
        // a lazy region's slots, a table at a time where the zone's map has
        // one (a map's has none: nothing is made until it is touched, and
        // a big map is thousands of pages): the tables first, all of them,
        // so that nothing is half moved, then the slots
        pass = 0;
        while (pass < 2) {
            k = 0;
            while (k < r->npages) {
                va = r->va + k * MMU_PAGE;
                n = MMU_PTES - ((va >> 12) & (MMU_PTES - 1));
                if (n > r->npages - k) n = r->npages - k;
                if (z && (e = MMU_PTE0(z, va))) {
                    if (!pass && z != d && !(sched_has_bkl() ? mmu_pte_out(d, va) : mmu_pte(d, va, 1))) return 0;
                    if (pass) {
                        u = mmu_pte(d, va, 0);
                        j = 0;
                        while (j < n) {
                            if (!(e[j] & PTE_P) && (e[j] & PTE_SWAP)) u[j] = e[j] & ~PTE_PIN;
                            if (z != d) e[j] = 0;
                            ++j;
                        }
                    }
                }
                k = k + n;
            }
            ++pass;
        }
    } else if (d != mmu_dir) {
        // the tables first, all of them (pages put out to make one only with
        // the kernel lock: not on SMP's light path), then each page
        k = 0;
        while (k < r->npages) {
            va = r->va + k * MMU_PAGE;
            if (!(sched_has_bkl() ? mmu_pte_out(d, va) : mmu_pte(d, va, 1))) return 0;
            k = k + MMU_PTES - ((va >> 12) & (MMU_PTES - 1));
        }
        k = 0;
        while (k < r->npages) {
            va = r->va + k * MMU_PAGE;
            u = mmu_pte(d, va, 0);
            *u = r->guard && !k ? r->base : (r->base + k * MMU_PAGE) | flags;
            if (z && z != d && (e = MMU_PTE0(z, va))) *e = 0;
            *(int *)MMU_INVLPG = va;
            ++k;
        }
    }
    r->dir = d;
    MMU_RCAN(r);
    return 1;
}

// R's frames, those it has (a block's own, not a lazy one's), in books VS
// from now: the reverse map's (mmu_frgn)
static void mmu_fvsset(struct urgn *r, struct vspace *vs) {
    int k;
    if (r->lazy || !mmu_fvs) return;
    k = 0;
    while (k < r->npages) {
        if (mmu_fva[(r->base >> 12) + k]) mmu_fvs[(r->base >> 12) + k] = (int)vs;
        ++k;
    }
}

// R, nobody's, made T's, mapped with FLAGS: 1, or 0 where it could not be
// mapped (still nobody's). Into its owner's books (MMU_VS); the window's
// keep its addresses, used.
static int mmu_give(struct urgn *r, struct task *t, int flags) {
    struct vspace *vs;
    r->owner = t;
    r->flags = flags;
    if (!mmu_rmap(r, flags)) { r->owner = 0; MMU_RCAN(r); return 0; }
    klock_take(mmu_ulock);
    r->next = (struct urgn *)t->urgns;
    t->urgns = (int)r;
    // (made in its space, as it almost always is: there already. One in the
    // zone stays in the window's books, whose addresses those are)
    if (mmu_uoff && !MMU_INZONE(r->va) && (vs = MMU_VS(t)) != r->vs && mmu_vput(vs, r->va, r->npages, (int)r)) {
        mmu_vdel(r->vs, r->va, r->npages, 0);
        mmu_vsto(r, vs);
        mmu_fvsset(r, vs);
    }
    klock_drop(mmu_ulock);
    return 1;
}

// A block of frames ("frames", below)
struct fchunk {
    int raw, base, npages;
    int nused;                 // frames in use
    int onlist;                // on mmu_fcfree
    int *bits;                 // a bit a free frame
    struct fchunk *next;       // the chunks with a free frame
    struct fchunk *anext;      // every chunk (mmu_reclaim)
    int tried;                 // mmu_reclaim's round that found it could not be freed
    int pool;                  // taken for single frames (mmu_fnew), not one region's
    int inblock;               // this record and its bits are in the block's own slack
};

static int mmu_poolbytes;      // the heap's bytes in blocks of single frames (mmu_fnew)
static int mmu_still();
static void mmu_unstill();
static int mmu_rerun(struct urgn *r, int raw);
static int mmu_shootdown(int d);

// R out of space D, its home there: each entry not present, still naming
// its frame or slot for mmu_frames_release to give back, and every other CPU
// running D told to forget them (0 if one did not answer)
static int mmu_unmapkeep(struct urgn *r, int *d) {
    int *u;
    int k, va;
    k = 0;
    while (k < r->npages) {
        va = r->va + k * MMU_PAGE;
        if ((u = MMU_PTE0(d, va)) && (*u & PTE_P)) { *u = *u & ~PTE_P; *(int *)MMU_INVLPG = va; }
        ++k;
    }
    if (smp_ncpu > 1) __c4_fadd((int)&mmu_mapgen, 1);
    else ++mmu_mapgen;
    return mmu_shootdown((int)d);
}

// A view's NP pages at VA in space D given back to its books: those of the
// task whose space D is (a borrower gone has none)
static void mmu_viewfree(int *d, int va, int np) {
    struct task *x;
    klock_take(mmu_ulock);
    x = task_first();
    while (x && !((int *)x->mmdir == d && x->mmvs)) x = x->next;
    if (x) mmu_vfree((struct vspace *)x->mmvs, va, np);
    klock_drop(mmu_ulock);
}

// R, lent and given up by its owner: out of the owner's space and off its
// list and books now, its pages the zone's (nobody's: their home is the
// zone's map at an address of the zone's, R's from now, and its record is
// in the window's books), out of the borrowers' at the next mmu_lent_expire
// a second on; their views stay where they are. 0 if it cannot wait (the
// queue is full, no room in the zone or no table for its pages in the
// zone's map, or a fork's copy of it lives: whose it is cannot be told): R
// goes now.
static int mmu_lent_keep(struct urgn *r) {
    struct urgn **pp;
    int *d, *e, *u;
    int k, va, za, f;
    d = MMU_HOMEDIR(r);
    if (d == mmu_zdir || MMU_FORKED(r)) return 0;
    klock_take(mmu_ulock);
    za = mmu_nlent < MMU_LENT_MAX ? mmu_valloc(&mmu_win, r->npages) : 0;
    klock_drop(mmu_ulock);
    if (!za) return 0;
    k = 0;
    while (k < r->npages && mmu_pte(mmu_zdir, za + k * MMU_PAGE, 1)) ++k;
    klock_take(mmu_ulock);
    if (k < r->npages || mmu_nlent >= MMU_LENT_MAX) {
        mmu_vfree(&mmu_win, za, r->npages);
        klock_drop(mmu_ulock);
        return 0;
    }
    pp = (struct urgn **)&r->owner->urgns;
    while (*pp && *pp != r) pp = &(*pp)->next;
    if (*pp) *pp = r->next;
    mmu_lentq[mmu_nlent] = r;
    mmu_lentat[mmu_nlent] = __time();
    ++mmu_nlent;
    // out of the owner's books, into the window's at ZA
    mmu_vdel(r->vs, r->va, r->npages, 0);
    mmu_vsto(r, &mmu_win);
    mmu_setvpg(&mmu_win, za, r->npages, (int)r);
    // its pages' home, the zone's from now, and the reverse map's books
    k = 0;
    while (k < r->npages) {
        va = r->va + k * MMU_PAGE;
        e = MMU_PTE0(mmu_zdir, za + k * MMU_PAGE);
        if ((u = MMU_PTE0(d, va))) {
            *e = *u & ~(PTE_A | PTE_D);
            if ((f = MMU_EFRAME(u)) && mmu_fva[f >> 12]) { mmu_fva[f >> 12] = za + k * MMU_PAGE; mmu_fvs[f >> 12] = (int)&mmu_win; }
            *u = 0;
            *(int *)MMU_INVLPG = va;
        } else *e = 0;
        ++k;
    }
    // (its views are where they were: each at its own address, pva)
    r->va = za;
    klock_drop(mmu_ulock);
    if (smp_ncpu > 1) __c4_fadd((int)&mmu_mapgen, 1);
    else ++mmu_mapgen;
    mmu_shootdown((int)d);
    r->dir = 0;
    r->owner = 0;
    MMU_RCAN(r);
    return 1;
}

// The regions whose second is up released (mmu_lent_keep): from task_reap,
// at a safe point
void mmu_lent_expire() {
    struct urgn *r;
    int k, now;
    if (!mmu_nlent) return;
    now = __time();
    k = 0;
    while (k < mmu_nlent) {
        if (now - mmu_lentat[k] >= MMU_LENT_MS) {
            klock_take(mmu_ulock);
            r = mmu_lentq[k];
            --mmu_nlent;
            mmu_lentq[k] = mmu_lentq[mmu_nlent];
            mmu_lentat[k] = mmu_lentat[mmu_nlent];
            klock_drop(mmu_ulock);
            mmu_release(r);
        } else ++k;
    }
}

static void mmu_release(struct urgn *r) {
    struct urgn **pp;
    struct fchunk *own;
    struct vspace *vs;
    int *ring, *d;
    int k;
    // lent out: the borrowers keep it a moment (mmu_lent_keep)
    if ((r->peer[0] || r->peer[1]) && r->owner && r->kind != UR_SLAB && mmu_lent_keep(r)) return;
    // out of the spaces it was lent to, which forget it before they next
    // run, and its view's addresses theirs again
    k = 0;
    while (k < 2) {
        if (r->peer[k]) {
            mmu_map(r->peer[k], r->pva[k], r->base, r->npages * MMU_PAGE, 0);
            mmu_viewfree(r->peer[k], r->pva[k], r->npages);
            r->peer[k] = 0;
            r->pva[k] = 0;
            ++mmu_gen;
        }
        ++k;
    }
    // where its pages are named, before anything changes (mmu_home)
    d = MMU_HOMEDIR(r);
    if (r->owner) {
        klock_take(mmu_ulock);
        pp = (struct urgn **)&r->owner->urgns;
        while (*pp && *pp != r) pp = &(*pp)->next;
        if (*pp) *pp = r->next;
        klock_drop(mmu_ulock);
        // out of its space, and out of every other CPU's translations of
        // that space before its frames can be anyone else's: a CPU that
        // ran it last (or runs it now, a thread of it) keeps them until
        // flushed, and mmu_switch does not flush a space it finds loaded
        // (tlbtest: a block freed on CPU 0 read on CPU 1, another task's
        // data in it, 2026-12-03). Its entries keep naming its frames and
        // slots, for mmu_frames_release below.
        if (r->kind != UR_SLAB && d != mmu_zdir) mmu_unmapkeep(r, d);
        r->dir = 0;
        MMU_RCAN(r);
    }
    // a display ring the task never detached: the host would go on
    // writing events into memory that is someone else's now. The host has
    // the ring by the space that set it (gui-device.js), which the kernel
    // cannot read back -- every user task may set it -- and every space has
    // its own addresses: R at the ring's address is as likely another
    // space's (a program's exit in the desktop's Terminal detached the
    // desktop's ring, and it had no keys after). So the ring goes here only
    // where its address is the zone's, the same in every space, or there is
    // no window; otherwise the host drops it itself when it finds the ring's
    // page is not the one it was (the entries emptied above)
    if (host_has(C4IX_I_GUI)) {
        ring = (int *)C4IX_GUI_RING;
        if (*ring && *ring >= r->va && *ring < r->va + r->npages * MMU_PAGE &&
            (!mmu_uoff || (MMU_INZONE(*ring) && d == mmu_zdir))) *ring = 0;
    }
    klock_take(mmu_ulock);
    // its own block of frames, if it still is (every page of it moved or
    // put out, the block went back to the heap: mmu_unsetpg)
    own = 0;
    if (r->kind != UR_SLAB && mmu_uoff && !r->lazy && mmu_pg[r->base >> 12] == (int)r)
        own = (struct fchunk *)mmu_fc[r->base >> 12];
    if (r->kind != UR_SLAB) {
        if (!r->lazy) mmu_unsetpg(r);
        // out of its books (a chunk: its slabs' pages too), its addresses
        // still handed out (below)
        if (mmu_uoff) mmu_setvpg(r->vs, r->va, r->npages, 0);
    }
    klock_drop(mmu_ulock);
    // its frames back to their blocks (a block goes to the heap when none
    // of its frames is in use), or with no window, its block
    if (r->kind != UR_SLAB) {
        if (mmu_uoff) mmu_frames_release(r, d);
        else if (r->raw) free((char *)r->raw);
    }
    // Its addresses last, with nothing of it left in any map. A program's
    // free takes no kernel lock (sched_light): handed out before that,
    // another CPU's malloc had them, and the entries it had just made for
    // its own block were taken for this one's, emptied and their slots
    // freed -- a c4sc in a -j 3 build killed "not mapped" at its block's
    // first page, 512 pages with slots and the first with none.
    if (r->kind != UR_SLAB && mmu_uoff && (vs = r->vs)) {
        klock_take(mmu_ulock);
        mmu_vfree(vs, r->va, r->npages);
        klock_drop(mmu_ulock);
    }
    // its block, still the heap's for frames lent to other pages, is a
    // block of single frames now: its free ones serve first, it counts as
    // room to page in, and mmu_freeblock may move what is left out of it
    if (own && (struct fchunk *)mmu_fc[r->base >> 12] == own && !own->pool) {
        own->pool = 1;
        mmu_poolbytes = mmu_poolbytes + own->npages * MMU_PAGE + MMU_PAGE - 1;
    }
    if (mmu_lastin == r) mmu_lastin = 0;
    if (mmu_runr == r) mmu_runlog();
    klock_take(mmu_ulock);
    mmu_vsto(r, 0);
    // one fewer of a fork's (the last frees the count)
    if (r->fk && --*r->fk > 0) r->fk = 0;
    klock_drop(mmu_ulock);
    if (r->fk) free((char *)r->fk);
    sl4b_free(mmu_rcache, (char *)r);
}


// An execve's leftovers, each CPU's: the regions of its task that are not
// in its new space -- the stack its handler stands on, in its own old space
// or its vfork parent's or its thread leader's -- and its old space, freed
// at this CPU's next trap (mmu_retired), as the old stack was (sched.c). By
// name they could not be: the new space may have a region at that address.
static struct urgn *mmu_retq[CPU_MAX];
static struct vspace *mmu_retsp[CPU_MAX];
// ... an old space that still has regions in it -- a thread's stack whose
// task is not reaped yet -- waits for them (its directory their home)
static struct vspace *mmu_endq;

// Space VS is T's from now (task_spawn_priv; execve, before mmu_adopt, its
// old image, heap and arguments freed). T 0: nobody takes it, the load
// failed (what was made in it freed first), and it ends.
void mmu_space_take(struct task *t, int vsp) {
    struct vspace *vs, *ov;
    struct urgn *r, **pp;
    int c, k;
    if (!(vs = (struct vspace *)vsp)) return;
    if (!t) { mmu_space_end(vs->dir, vs); return; }
    c = cpu_self->id;
    klock_take(mmu_ulock);
    pp = (struct urgn **)&t->urgns;
    while ((r = *pp)) {
        if (r->vs != vs) { *pp = r->next; r->next = mmu_retq[c]; mmu_retq[c] = r; }
        else pp = &r->next;
    }
    // (its heap's were freed: nothing is cut from them again)
    t->uchunk = 0;
    k = 0;
    while (k < UR_CLASSES) { t->uslab[k] = 0; ++k; }
    if ((ov = (struct vspace *)t->mmvs) && ov != vs) { ov->rnext = mmu_retsp[c]; mmu_retsp[c] = ov; }
    t->mmvs = (int)vs;
    t->mmdir = (int)vs->dir;
    klock_drop(mmu_ulock);
    // kernel mode's way into its addresses, the new space's from here
    if (t == sched_current()) mmu_udir((int)vs->dir);
}

// The old spaces waiting whose last region has gone, ended
static void mmu_endwait() {
    struct vspace *v, **pp;
    while (mmu_endq) {
        klock_take(mmu_ulock);
        pp = &mmu_endq;
        while ((v = *pp) && v->held > 0) pp = &v->rnext;
        if (v) *pp = v->rnext;
        klock_drop(mmu_ulock);
        if (!v) return;
        v->rnext = 0;
        mmu_space_end(v->dir, v);
    }
}

// This CPU's execve's leftovers freed: at its next trap (sched.c), off the
// old stack; and old spaces waiting for their regions, ended once they have none
void mmu_retired() {
    struct urgn *r, *n;
    struct vspace *v, *nv;
    int c;
    c = cpu_self->id;
    if (!mmu_retq[c] && !mmu_retsp[c]) { if (mmu_endq) mmu_endwait(); return; }
    klock_take(mmu_ulock);
    r = mmu_retq[c]; mmu_retq[c] = 0;
    v = mmu_retsp[c]; mmu_retsp[c] = 0;
    klock_drop(mmu_ulock);
    while (r) {
        n = r->next;
        r->next = 0;
        // out of its space as its owner's release would take it (its owner
        // has let it go: nobody's, its home its books' space), then freed
        if (r->kind != UR_SLAB && r->dir && r->dir != mmu_dir) mmu_unmapkeep(r, r->dir);
        r->owner = 0;
        r->dir = 0;
        MMU_RCAN(r);
        mmu_release(r);
        r = n;
    }
    // the old spaces, once nothing is in them; those waiting, again
    klock_take(mmu_ulock);
    while (v) { nv = v->rnext; v->rnext = mmu_endq; mmu_endq = v; v = nv; }
    klock_drop(mmu_ulock);
    mmu_endwait();
}

// N bytes the kernel fills for a task that has not got them yet: an
// image, a stack, argv. Page-aligned, and the kernel's until mmu_adopt.
int umalloc(int n) {
    struct urgn *r;
    if (!mmu_on) return (int)umem_block(n);
    if (!(r = mmu_region(n, UR_BLOCK, mmu_loadvs()))) return 0;
    return r->base;
}

// A library's code that is -fpic, which every space that loads it shares:
// moved into the zone, where its address is the same in every space (the
// loader learns it is -fpic once it has read it). P, umalloc's block of N
// bytes, freed; the new block's address, or 0 where there is no room (P
// freed all the same).
int umalloc_tozone(int p, int n) {
    struct urgn *r;
    if (!mmu_on || !mmu_uoff || !p) return p;
    if ((r = mmu_rgn(p)) && r->vs == &mmu_win) return p;
    if (!(r = mmu_region(n, UR_BLOCK, &mmu_win))) { ufree(p); return 0; }
    memcpy((char *)r->base, (char *)p, n);
    ufree(p);
    return r->base;
}

// N bytes of stack, with a guard page below them that is never mapped
int umalloc_stack(int n) {
    struct urgn *r;
    if (!mmu_on) return (int)umem_block(n);
    if (!(r = mmu_region(n + MMU_PAGE, UR_BLOCK, mmu_loadvs()))) return 0;
    r->guard = 1;
    MMU_RCAN(r);
    return r->base + MMU_PAGE;
}

// A umalloc'd region given back, or a kernel block: T's, by T's books --
// a task's stack, image and arguments are freed by name, and by another
// task (the reaper), or at another trap (an execve's old stack). T 0:
// nobody's, a region not given to any task yet.
void utfree(struct task *t, int p) {
    struct urgn *r;
    if (!p) return;
    if (!mmu_on) { kmem_free((char *)p); return; }
    if ((r = mmu_rgn_in(p, t)) && r->kind == UR_BLOCK && !r->map && mmu_off(r, p) == (r->guard ? MMU_PAGE : 0)) {
        if (!r->shared) mmu_release(r);
        return;
    }
    // T's own, in another's books: a vfork child's stack, its root's then,
    // freed after its execve made it a space of its own (sched_stale_stack)
    if (t && mmu_uoff && p >= mmu_uoff) {
        klock_take(mmu_ulock);
        r = (struct urgn *)t->urgns;
        while (r && !(r->kind == UR_BLOCK && r->va + (r->guard ? MMU_PAGE : 0) == p)) r = r->next;
        klock_drop(mmu_ulock);
        if (r && !r->shared) { mmu_release(r); return; }
    }
    // (a user address that is none of T's: nothing of the kernel's either)
    if (mmu_uoff && p >= mmu_uoff) return;
    // not the MMU's: the heap's, or the kernel arena's (an idle task's stack)
    kmem_free((char *)p);
}

void ufree(int p) {
    utfree(sched_current(), p);
}

// A cached library's code: in every space that loads the library
// (mmu_adopt maps it), and never freed
void umem_share(int p) {
    struct urgn *r;
    if (!mmu_on || !(r = mmu_rgn(p))) return;
    r->shared = 1;
    MMU_RCAN(r);
    r->flags = PTE_P | PTE_U | PTE_X;
}

// P is T's image's code (mmu_fault)
static void mmu_code(struct task *t, int p) {
    struct urgn *r;
    if (p && (r = mmu_rgn_in(p, t)) && !mmu_off(r, p)) { r->code = 1; MMU_RCAN(r); }
}

// Give P, if it is an unowned region, to T, mapped with FLAGS; a shared
// one is mapped into T's space as it is everyone's. (P is memory's address
// of what was made for T; adopted again, T's user address.)
static void mmu_take(struct task *t, int p, int flags) {
    struct urgn *r;
    if (!p || !(r = mmu_rgn_in(p, t)) || r->kind != UR_BLOCK || mmu_off(r, p) != (r->guard ? MMU_PAGE : 0)) return;
    if (r->shared) { mmu_map(mmu_dir_of(t), r->va, r->base, r->npages * MMU_PAGE, r->flags); return; }
    if (r->owner) return;
    mmu_give(r, t, flags);
}

// A new environment for T as it runs (sys.c sys_setenv): the vector and
// strings task_strvec made, T's now, and known by their user addresses
void mmu_adopt_env(struct task *t, int *vec, int *data) {
    if (!mmu_on || !t || t->privs != PRIV_USER) return;
    mmu_take(t, *vec, PTE_P | PTE_U | PTE_W);
    mmu_take(t, *data, PTE_P | PTE_U | PTE_W);
    if (mmu_uoff) { *vec = mmu_uva(*vec); *data = mmu_uva(*data); }
}

// What the kernel made for T while it was being made, now T's: its stack,
// its image and its libraries' data, its arguments and environment.
// Called when T becomes a user task (task_spawn_priv), when a vfork child
// is made, and after execve.
void mmu_adopt(struct task *t) {
    struct vspace *vs;
    int *l, *x;
    int k, code;
    if (!mmu_on || !t || t->privs != PRIV_USER) return;
    mmu_dir_out(t);
    // a 32-bit program's addresses end at 2 GB (its ints; plan-compat32): what
    // its space hands out from now is below (its image, stack and arguments
    // were, next-fit from its lowest)
    if (sizeof(int) == 8 && t->w32 && (vs = (struct vspace *)mmu_root(t)->mmvs) && vs->top > (MMU_W32END - mmu_uoff) / MMU_PAGE)
        vs->top = (MMU_W32END - mmu_uoff) / MMU_PAGE;
    // A frame forged before it was a user task (sched_forge) has memory's
    // addresses in it -- its stack, its argv, its entry -- which user mode
    // is about to use: its own addresses for them
    if (t->sv == SV_FRAME && t->sv_sp && t->sv_sp < mmu_uoff) {
        x = (int *)t->sv_sp;
        x[3] = mmu_uva(x[3]);
        x[5] = mmu_uva(x[5]);
        t->sv_sp = mmu_uva(t->sv_sp);
    }
    // code may be run and read, not written; data may not be run
    code = PTE_P | PTE_U | PTE_X;
    mmu_code(t, t->img_code);
    if (t->img_libs) {
        l = (int *)t->img_libs;
        k = 0;
        while (k < t->img_nlibs) { mmu_code(t, l[3 * k]); ++k; }
    }
    mmu_take(t, t->stack, PTE_P | PTE_U | PTE_W);
    mmu_take(t, t->argv_vec, PTE_P | PTE_U | PTE_W);
    mmu_take(t, t->argv_data, PTE_P | PTE_U | PTE_W);
    mmu_take(t, t->env_vec, PTE_P | PTE_U | PTE_W);
    mmu_take(t, t->env_data, PTE_P | PTE_U | PTE_W);
    mmu_take(t, t->img_code, code);
    mmu_take(t, t->img_data, PTE_P | PTE_U | PTE_W);
    if (t->img_libs) {
        l = (int *)t->img_libs;
        k = 0;
        while (k < t->img_nlibs) {
            mmu_take(t, l[3 * k], code);
            mmu_take(t, l[3 * k + 1], PTE_P | PTE_U | PTE_W);
            ++k;
        }
    }
    // From here the kernel knows them by their user addresses, which do not
    // change, and which it reaches through its map as readily: what memory is
    // behind them may move (MMU_RCAN). (Adopted again, a user address is its own.)
    if (mmu_uoff) {
        t->stack = mmu_uva(t->stack);
        t->argv_vec = mmu_uva(t->argv_vec);
        t->argv_data = mmu_uva(t->argv_data);
        t->env_vec = mmu_uva(t->env_vec);
        t->env_data = mmu_uva(t->env_data);
        t->img_code = mmu_uva(t->img_code);
        t->img_data = mmu_uva(t->img_data);
        if (t->img_libs) {
            l = (int *)t->img_libs;
            k = 0;
            while (k < t->img_nlibs) {
                l[3 * k] = mmu_uva(l[3 * k]);
                l[3 * k + 1] = mmu_uva(l[3 * k + 1]);
                ++k;
            }
        }
    }
}

// A block of N bytes for task T to use (SYS_SBRK, and malloc behind
// protected mode): up to UR_SMALL bytes from a slab of its own, more as
// a region of its own
static int mmu_cls(int n) {
    int c, k;
    c = 16; k = 0;
    while (c < n) { c = c + c; ++k; }
    return k;
}

// A page of T's chunk for a slab of blocks of 16 << K bytes. Two threads
// of one heap may want one at once: the page is taken from the chunk
// under mmu_ulock (a decrement), and a chunk made when the last is used
// up is made with no lock held -- mmu_region may want the kernel's, and
// a syscall holding that may want mmu_ulock -- and put in under it. Two
// threads making one each keep both: the second is a chunk all the same.
static struct urgn *mmu_newslab(struct task *t, int k) {
    struct urgn *c, *s, *nc;
    int *e;
    int pg, moved;
    pg = 0 - 1;
    while (pg < 0) {
        klock_take(mmu_ulock);
        c = (struct urgn *)t->uchunk;
        if (c && c->left) { pg = c->npages - c->left; --c->left; }
        klock_drop(mmu_ulock);
        if (pg >= 0) break;
        if (!(nc = mmu_region(UR_CHUNK_PAGES * MMU_PAGE, UR_CHUNK, MMU_VS(t)))) return 0;
        nc->left = nc->npages;
        nc->heap = 1;
        mmu_give(nc, t, PTE_P | PTE_U | PTE_W);
        klock_take(mmu_ulock);
        c = (struct urgn *)t->uchunk;
        if (!c || !c->left) t->uchunk = (int)nc;
        klock_drop(mmu_ulock);
    }
    if (!(s = (struct urgn *)sl4b_alloc(mmu_rcache))) return 0;
    s->kind = UR_SLAB;
    s->heap = 1;
    s->vs = c->vs;
    s->va = c->va + pg * MMU_PAGE;
    // Its frame is the chunk's page -- unless that page has moved (a
    // chunk's pages may: mmu_move), when it is wherever the page is now,
    // and the page list is not this slab's to write: the chunk's block
    // goes back to the heap once all its pages have moved, and is another
    // region's then. Written there, the slab took over a frame of
    // libc.c4s's code, where the loader found the address of every later
    // program's calls into it (busybox at two CPUs, 2026-12-05).
    s->base = c->base + pg * MMU_PAGE;
    moved = 0;
    // (a fork's copy of a chunk: where its own space has the page)
    if (mmu_uoff && (e = mmu_home(c, s->va)) && (*e & PTE_P) && (*e & ~(MMU_PAGE - 1)) != s->base) {
        s->base = *e & ~(MMU_PAGE - 1);
        moved = 1;
    }
    s->npages = 1;
    s->owner = t;
    s->canmove = 1;
    s->size = 16 << k;
    s->nfree = MMU_PAGE / s->size;
    klock_take(mmu_ulock);
    if (!moved) mmu_pg[s->base >> 12] = (int)s;
    // (in its chunk's books: its owner's)
    if (mmu_uoff) mmu_setvpg(s->vs, s->va, 1, (int)s);
    s->next = (struct urgn *)t->urgns;
    t->urgns = (int)s;
    s->snext = (struct urgn *)t->uslab[k];
    t->uslab[k] = (int)s;
    klock_drop(mmu_ulock);
    return s;
}

int umem_alloc(struct task *t, int n) {
    struct urgn *r, *s;
    int k, i, w, b, c[12];
    t = mmu_root(t);
    if (n < 0 || n > MMU_WINPAGES * MMU_PAGE) return 0;
    // a block of its own: with swap, no memory until it is used (mmu_lazy)
    if (n > UR_SMALL) {
        if (!(r = mmu_lazy(n, MMU_VS(t))) && !(r = mmu_region(n, UR_BLOCK, MMU_VS(t)))) {
            // said (dmesg), with what there was: a program that stops out
            // of memory with megabytes free has its reason here
            mmu_counts(c);
            klog("mmu: task %d (%s): no memory for a block of %d KB: room to page in %d KB, %d KB of swap free, the heap's biggest block %d KB\n",
                t->id, t->name, n / 1024, mmu_pageroom() / 1024, mmu_sfree * 4, c[5] < 0 ? c[5] : c[5] / 1024);
            return 0;
        }
        r->heap = 1;
        // (a lazy block's slots in its space too: no memory for the tables, no block)
        if (!mmu_give(r, t, PTE_P | PTE_U | PTE_W)) { mmu_release(r); return 0; }
        return r->va;
    }
    k = mmu_cls(n);
    // a slab with room, found under the lock and taken from under it: two
    // threads of one heap may want its last block at once. A slab made
    // when there is none (mmu_newslab) is looked in again under the lock
    while (1) {
        klock_take(mmu_ulock);
        s = (struct urgn *)t->uslab[k];
        while (s && !s->nfree) s = s->snext;
        if (s) break;
        klock_drop(mmu_ulock);
        if (!mmu_newslab(t, k)) return 0;
    }
    i = 0;
    while (i < MMU_PAGE / s->size) {
        w = s->used[i >> 5];
        b = 1 << (i & 31);
        if (w == -1) { i = (i | 31) + 1; continue; }
        if (!(w & b)) break;
        ++i;
    }
    s->used[i >> 5] = s->used[i >> 5] | (1 << (i & 31));
    --s->nfree;
    klock_drop(mmu_ulock);
    // memory a task gets is zeroed: the last owner's bytes are not its
    memset((char *)(s->va + i * s->size), 0, s->size);
    return s->va + i * s->size;
}

// P from T's blocks back; anything that is not one of them is left alone
// (a task cannot free what is not its own)
void umem_free(struct task *t, int p) {
    struct urgn *r;
    int i;
    t = mmu_root(t);
    // (a map's region is mmap.c's to give back: free() of a map does nothing)
    if (!p || !(r = mmu_rgn_in(p, t)) || r->owner != t || r->map) return;
    if (r->kind == UR_SLAB) {
        i = mmu_off(r, p) / r->size;
        if (i * r->size != mmu_off(r, p)) return;
        klock_take(mmu_ulock);
        if (r->used[i >> 5] & (1 << (i & 31))) {
            r->used[i >> 5] = r->used[i >> 5] & ~(1 << (i & 31));
            ++r->nfree;
        }
        klock_drop(mmu_ulock);
        return;
    }
    if (r->kind == UR_BLOCK && !mmu_off(r, p)) mmu_release(r);
}

// How many bytes T's block at P holds -- its slab's block size, or a big
// block's whole pages -- or -1 when P is not the start of a block of T's
// heap that is in use: realloc's old size (task_urealloc)
int umem_size(struct task *t, int p) {
    struct urgn *r;
    int i, n;
    t = mmu_root(t);
    if (!p || !(r = mmu_rgn_in(p, t)) || r->owner != t || !r->heap || r->map) return -1;
    if (r->kind == UR_SLAB) {
        i = mmu_off(r, p) / r->size;
        if (i * r->size != mmu_off(r, p)) return -1;
        klock_take(mmu_ulock);
        n = (r->used[i >> 5] & (1 << (i & 31))) ? r->size : -1;
        klock_drop(mmu_ulock);
        return n;
    }
    if (r->kind == UR_BLOCK && !mmu_off(r, p)) return r->npages * MMU_PAGE;
    return -1;
}

// T's heap, at its end or its execve (task_drop_image): its blocks, the
// chunks and slabs its small ones came from, and its entry page. Its
// image, stack and arguments are freed by name. ALL: everything it still
// owns, whatever it is (task_destroy, last).
void umem_free_all(struct task *t, int all) {
    struct urgn *r, **pp;
    if (!mmu_on) return;
    pp = (struct urgn **)&t->urgns;
    while ((r = *pp)) {
        if (!all && !r->heap) { pp = &r->next; continue; }
        if (r->kind == UR_SLAB) {
            klock_take(mmu_ulock);
            *pp = r->next;
            klock_drop(mmu_ulock);
            sl4b_free(mmu_rcache, (char *)r);
        } else mmu_release(r);
    }
    t->uchunk = 0;
    memset((char *)t->uslab, 0, UR_CLASSES * sizeof(int));
}

// What T holds, in bytes (ps's memory column)
int umem_bytes(struct task *t) {
    struct urgn *r;
    int b;
    b = 0;
    klock_take(mmu_ulock);
    r = (struct urgn *)t->urgns;
    while (r) { if (r->kind != UR_SLAB) b = b + r->npages * MMU_PAGE; r = r->next; }
    klock_drop(mmu_ulock);
    return b;
}

// ---- a user task's first instructions ----
//
// A task used to start in task_shim, kernel code that read its
// constructors from its struct. User mode can do neither now, so the
// same sequence goes in a page of its own, as boot.js writes the
// machine's first one. The forged frame (sched_forge) has argv, argc and
// the entry above a return address, so this is a function of three:
//
//      ENT 0
//      IMM 0; PSH; JSR ctor; ADJ 1         each constructor, in order
//      LEA 3; LI; PSH; LEA 2; LI; PSH      argc, argv
//      JSRS 4; ADJ 2                       the entry, through its slot
//      PSH                                 its result, under the rest
//      JSR dtor                            each destructor, in reverse
//      IMM SYS_EXIT; PSH; OPCD             exit(result)
//      JMP .                               (exit does not come back)
enum {
    OPC_LEA = 0, OPC_IMM = 1, OPC_JMP = 2, OPC_JSR = 3, OPC_ENT = 6, OPC_ADJ = 7,
    OPC_LI = 9, OPC_PSH = 13, OPC_OPCD = 48, OPC_JSRS = 62
};

static void mmu_ueput(int p, int wb, int v);
int mmu_user_entry(struct task *t) {
    struct urgn *r;
    int *c;
    int i, n, wb, at, base;
    if (!mmu_on || t->privs != PRIV_USER || t->sv != SV_FRAME) return 1;
    n = 24 + 7 * t->img_ncons + 2 * t->img_ndes;
    if (!(r = mmu_region(n * sizeof(int), UR_BLOCK, MMU_VS(t)))) return 0;
    // in the task's own word: a 32-bit program's are 4 bytes (plan-compat32)
    wb = t->w32 ? 4 : sizeof(int);
    base = r->base;
    at = 0;
#define UE(v) (mmu_ueput(base + wb * at, wb, v), ++at)
    UE(OPC_ENT); UE(0);
    c = (int *)t->img_cons;
    i = 0;
    while (i < t->img_ncons) {
        UE(OPC_IMM); UE(0); UE(OPC_PSH);
        UE(OPC_JSR); UE(c[i]); UE(OPC_ADJ); UE(1);
        ++i;
    }
    UE(OPC_LEA); UE(3); UE(OPC_LI); UE(OPC_PSH);
    UE(OPC_LEA); UE(2); UE(OPC_LI); UE(OPC_PSH);
    UE(OPC_JSRS); UE(4); UE(OPC_ADJ); UE(2);
    UE(OPC_PSH);
    c = (int *)t->img_des;
    i = t->img_ndes;
    while (i) { --i; UE(OPC_JSR); UE(c[i]); }
    UE(OPC_IMM); UE(SYS_EXIT); UE(OPC_PSH); UE(OPC_OPCD);
    UE(OPC_JMP); UE(mmu_uva(base + wb * (at - 1)));
#undef UE
    r->heap = 1;
    mmu_give(r, t, PTE_P | PTE_U | PTE_X);
    t->sv_pc = mmu_uva(r->base);
    return 1;
}

// a word of WB bytes at P (the kernel's address of a region): the entry page's
static void mmu_ueput(int p, int wb, int v) {
    char *b;
    if (wb == sizeof(int)) { *(int *)p = v; return; }
    b = (char *)p;
    b[0] = v; b[1] = v >> 8; b[2] = v >> 16; b[3] = v >> 24;
}

// A 32-bit program's first words in its own word (plan-compat32 C2),
// once mmu_adopt and mmu_user_entry have made them in the kernel's: its
// forged frame (sched_forge: bp, the return, task_lost, argv, argc, the
// entry) and the vector of its arguments, each 4 bytes, in place. 1, or 0
// T's frame and vector are T's: read and written in its space, whoever
// starts it -- the spawner, or T itself at an execve (plan-procspace P2)
static int mmu_ueput4(struct task *t, int va, int v) {
    int w[1];
    w[0] = v;                  // its low 4 bytes, first in memory
    return uspace_write(t, va, (char *)w, 4);
}
int mmu_compat_start(struct task *t) {
    int x[6];
    int w[1];
    int f, v, i, n;
    if (!t->w32 || t->sv != SV_FRAME) return 1;
    f = t->sv_sp;
    if (!uspace_read(t, f, (char *)x, 6 * sizeof(int))) return 0;
    i = 0;
    while (i < 6) { if (!mmu_ueput4(t, f + 4 * i, x[i])) return 0; ++i; }
    // argv: its pointers, the null after them too, 8 bytes each to 4
    if ((v = x[3])) {
        n = 0;
        while (uspace_read(t, v + n * sizeof(int), (char *)w, sizeof(int)) && w[0]) ++n;
        i = 0;
        while (i <= n) {
            if (!uspace_read(t, v + i * sizeof(int), (char *)w, sizeof(int)) || !mmu_ueput4(t, v + 4 * i, w[0])) return 0;
            ++i;
        }
    }
    return 1;
}
// ---- the shared libraries' data slots ----

// A new page of slots, into every space there is
static void mmu_slotall(int va, int pa) {
    struct task *t;
    t = task_first();
    while (t) {
        if (t->mmdir) mmu_map((int *)t->mmdir, va, pa, MMU_PAGE, PTE_P | PTE_U);
        t = t->next;
    }
}
//
// A -fpic library reads the address of the running task's copy of its
// data from a word the scheduler sets (loader_switch). User mode reads
// it, and must not write it: the slots are a page of their own, mapped
// readable into every space. (Under SMP they are the CPU-local window's.)
static int mmu_slotpage, mmu_nslots;

int mmu_slot() {
    struct urgn *r;
    if (!mmu_slotpage || mmu_nslots == MMU_PAGE / sizeof(int)) {
        if (mmu_nslotpages == 8 || !(r = mmu_region(MMU_PAGE, UR_BLOCK, &mmu_win))) return 0;
        r->shared = 1;
        r->flags = PTE_P | PTE_U;
        mmu_slotpage = r->base;
        mmu_nslots = 0;
        mmu_slotva[mmu_nslotpages] = r->va;
        mmu_slotpa[mmu_nslotpages] = r->base;
        ++mmu_nslotpages;
        mmu_slotall(r->va, r->base);
    }
    ++mmu_nslots;
    return mmu_slotpage + (mmu_nslots - 1) * sizeof(int);
}

static int mmu_fetch(struct task *t, int va);

// ---- checking what a task hands the kernel ----
//
// The boundary (docs/c4ix-users.md, "The boundary"): every address and
// length a program gives the kernel goes through one of these, and nothing
// in the kernel follows one that has not. What the kernel reads more than
// once, or decides by -- a path, a vector of arguments, a record of ids --
// is copied first (ustrcopy, uveccopy, copyin) and the copy used: another
// thread of the program's, on another CPU, may change the original while the
// call runs. What it only moves -- the bytes of a read or a write -- is
// checked, and moved where it lies.
//
// Checked memory stays the task's for the rest of the call: a syscall has
// the kernel lock, and what takes memory out of a space has it too. A
// program's free takes none (sched_light), but that of one with threads,
// or with memory lent to another task, does.
//
// Could T use the N bytes at P (for writing, if W)? The task's own page
// tables say: a syscall must not be a way round them. None are anybody's;
// fewer than none are nobody's.
int uaccess(int p, int n, int w) {
    struct task *t;
    int *d, *e;
    int va, end, need;
    if (n <= 0) return n == 0;
    if (!mmu_on || !(t = sched_current()) || t->privs != PRIV_USER) return 1;
    end = p + n;
    if (p < mmu_uoff + MMU_PAGE || end < p || end > mmu_uoff + (mmu_uoff ? MMU_WINPAGES * MMU_PAGE : mmu_memsize) || MMU_PAST(end - 1)) return 0;
    need = PTE_P | PTE_U | (w ? PTE_W : 0);
    va = p & ~(MMU_PAGE - 1);
    d = MMU_DIR(t);
    while (va < end) {
        // (a page a fork's copies share, to be written: its own copy first, P7)
        if (w && (e = MMU_PTE0(d, va)) && (*e & PTE_COW) && !mmu_cow(mmu_rgn_in(va, t), va)) return 0;
        if ((!(e = MMU_PTE0(d, va)) || (*e & need) != need) &&
            (!mmu_fetch(t, va) || !(e = MMU_PTE0(d, va)) || (*e & need) != need)) return 0;
        va = va + MMU_PAGE;
    }
    return 1;
}

// ... COUNT things of SIZE bytes each there: a count whose bytes a word does
// not hold is refused, not wrapped
int uaccessn(int p, int count, int size, int w) {
    if (count < 0 || count > MMU_WINPAGES * MMU_PAGE / size) return 0;
    return uaccess(p, count * size, w);
}

// N bytes from the task's memory into the kernel's, and the other way: 1,
// or 0 where they are not its to read, or to write
int copyin(char *to, int from, int n) {
    if (!uaccess(from, n, 0)) return 0;
    memcpy(to, (char *)from, n);
    return 1;
}
int copyout(int to, char *from, int n) {
    if (!uaccess(to, n, 1)) return 0;
    memcpy((char *)to, from, n);
    return 1;
}

// ---- another task's memory (plan-procspace P2) ----
//
// N bytes at user address VA in T's space, to or from the kernel's BUF, for
// kernel code that is not running as T: whoever looks at a sleeping task's
// ring, a spawner writing the frame of a task it made. Page by page, by T's
// own records: each page in a region T may use there (its own, its root's,
// a shared library's code, or one not adopted yet), copied by its frame, as
// its home has it (mmu_home: T's space, or the zone's map). A page with no
// frame -- out on swap, or never touched -- is reached by its user address
// through its home's space (mmu_kreach), whose host copy the engine reads
// (kswap): whoever is running, its own UDIR may not have it. Nothing is
// brought in, so the tick may ask. An address below the window is memory's
// own (the kernel's, or a block not given to any task yet). 1, or 0 where T
// has no such memory.
static int uspace_copy(struct task *t, int va, char *buf, int n, int w) {
    struct urgn *r;
    int *h;
    int f, run, o;
    if (n <= 0) return 1;
    if (!mmu_on || !mmu_uoff || va < mmu_uoff) {
        if (w) memcpy((char *)va, buf, n); else memcpy(buf, (char *)va, n);
        return 1;
    }
    while (n > 0) {
        run = MMU_PAGE - (va & (MMU_PAGE - 1));
        if (run > n) run = n;
        if (!(r = mmu_rgn_in(va, t)) || (r->owner && r->owner != mmu_root(t) && !r->shared)) return 0;
        // by its home (mmu_home): its frame, mapped or not (written: its own
        // copy first, where a fork's copies share it)
        if (!(h = mmu_home(r, va & ~(MMU_PAGE - 1))) || !*h) return 0;
        if (w && (*h & PTE_COW) && (!mmu_cow(r, va) || !(h = mmu_home(r, va & ~(MMU_PAGE - 1))))) return 0;
        if ((f = MMU_EFRAME(h))) {
            f = f | (va & (MMU_PAGE - 1));
            if (w) memcpy((char *)f, buf, run); else memcpy(buf, (char *)f, run);
        } else {
            // out: the host's copy, by its user address through its home's
            // space, whoever is running (kswap)
            o = mmu_kreach(MMU_HOMEDIR(r));
            if (w) memcpy((char *)va, buf, run); else memcpy(buf, (char *)va, run);
            mmu_kreach_end(o);
        }
        va = va + run; buf = buf + run; n = n - run;
    }
    return 1;
}
int uspace_read(struct task *t, int va, char *buf, int n) { return uspace_copy(t, va, buf, n, 0); }
int uspace_write(struct task *t, int va, char *buf, int n) { return uspace_copy(t, va, buf, n, 1); }

// Are the N bytes at P in T's memory still? Asked of what a task gave the
// kernel to look at while it sleeps (SYS_EVWAIT's ring), by whoever looks: a
// thread of T's may have freed it since. (No page brought in: one that is out
// is read through T's space, uspace_copy.)
int mmu_still_has(struct task *t, int p, int n) {
    struct urgn *r;
    if (!mmu_on || t->privs != PRIV_USER) return 1;
    return (r = mmu_rgn_in(p, t)) && (r->owner == mmu_root(t)) && mmu_off(r, p) + n <= r->npages * MMU_PAGE;
}

// The arguments at P: mmu_mapgen read before the tables are, so that an unmap
// after this look changes what the next one compares (UARGS_OK)
int uaccess_args(int p) {
    int g;
    g = mmu_mapgen;
    if (!uaccess(p, 3 * sizeof(int), 0)) return 0;
    cpu_self->okva = p & ~(MMU_PAGE - 1);
    cpu_self->okgen = g;
    return 1;
}

// ... a string: its length, as far as MAX, or -1 where it runs into what is
// not the task's before that
int ustrnlen(char *s, int max) {
    struct task *t;
    int *d, *e;
    int n, p, va, lim, end;
    if (!mmu_on || !(t = sched_current()) || t->privs != PRIV_USER) {
        n = 0;
        while (n < max && s[n]) ++n;
        return n;
    }
    // a page checked once, then its bytes
    d = MMU_DIR(t);
    p = (int)s;
    end = p + max;
    if (max <= 0) return 0;
    if (end < p) end = 0x7fffffff;
    while (p < end) {
        if (p < mmu_uoff + MMU_PAGE || p >= mmu_uoff + (mmu_uoff ? MMU_WINPAGES * MMU_PAGE : mmu_memsize)) return -1;
        va = p & ~(MMU_PAGE - 1);
        if ((!(e = MMU_PTE0(d, va)) || (*e & (PTE_P | PTE_U)) != (PTE_P | PTE_U)) &&
            (!mmu_fetch(t, va) || !(e = MMU_PTE0(d, va)) ||
             (*e & (PTE_P | PTE_U)) != (PTE_P | PTE_U))) return -1;
        lim = va + MMU_PAGE;
        if (lim > end) lim = end;
        while (p < lim && *(char *)p) ++p;
        if (p < lim) return p - (int)s;
    }
    return max;
}
int ustrlen(char *s) { return ustrnlen(s, 0x7fffffff); }

// The string at S copied into D, which has room for MAX bytes with its 0:
// its length; -1 where it is not the task's, -2 where it does not fit
int ustrcopy(char *d, char *s, int max) {
    int n;
    if ((n = ustrnlen(s, max)) < 0) return n;
    if (n == max) return 0 - 2;
    memcpy(d, s, n);
    d[n] = 0;
    return n;
}

// The vector V of N strings (N < 0: up to a null pointer), and each, copied
// into one block of the kernel's: the pointers, a null one after them, then
// the strings. *OUT is the block, the caller's to free, 0 where there is no
// vector at all. How many; -1 where it or one of them is not the task's,
// -12 (ENOMEM) without the memory for it. Two looks, the pointers first, so
// that what is measured is what is copied: a string that grew meanwhile is
// cut where it was.
enum { UVEC_MAX = 65536, UVEC_BYTES = 8388608 };
// the K'th pointer of a task's vector at V: a 32-bit program's are 4 bytes
// (plan-compat32), sign-extended as its words are
static int uvp(char **v, int k, int ws) {
    char *b;
    int x;
    if (ws != 4) return (int)v[k];
    b = (char *)v + 4 * k;
    x = (b[0] & 255) | ((b[1] & 255) << 8) | ((b[2] & 255) << 16) | ((b[3] & 255) << 24);
    if (x & 0x80000000L) x = x | (0 - 1 - 0xFFFFFFFFL);
    return x;
}
int uveccopy(char **v, int n, int *out) {
    char **d, **o;
    char *p;
    int k, len, bytes, ws;
    struct task *t;
    *out = 0;
    if (!v) return 0;
    if (n > UVEC_MAX) return 0 - 1;
    ws = (t = sched_current()) && t->w32 ? 4 : sizeof(int);
    if (n < 0) {
        n = 0;
        while (1) {
            if (n == UVEC_MAX || !uaccess((int)v + n * ws, ws, 0)) return 0 - 1;
            if (!uvp(v, n, ws)) break;
            ++n;
        }
    } else if (!uaccess((int)v, n * ws, 0)) return 0 - 1;
    if (!(d = (char **)vfs_malloc((2 * n + 1) * sizeof(int)))) return 0 - 12;
    k = 0;
    while (k < n) { d[k] = (char *)uvp(v, k, ws); ++k; }
    d[n] = 0;
    // each one's length, kept past the pointers until the block is made
    bytes = 0;
    k = 0;
    while (k < n) {
        len = d[k] ? ustrnlen(d[k], UVEC_BYTES) : 0;
        if (len < 0 || (bytes = bytes + len + 1) > UVEC_BYTES) { free((char *)d); return 0 - 1; }
        ((int *)d)[n + 1 + k] = len;
        ++k;
    }
    if (!(p = (char *)vfs_malloc((n + 1) * sizeof(int) + bytes))) { free((char *)d); return 0 - 12; }
    *out = (int)p;
    o = (char **)p;
    p = p + (n + 1) * sizeof(int);
    k = 0;
    while (k < n) {
        len = ((int *)d)[n + 1 + k];
        if (len) memcpy(p, d[k], len);
        p[len] = 0;
        o[k] = d[k] ? p : 0;
        p = p + len + 1;
        ++k;
    }
    o[n] = 0;
    free((char *)d);
    return n;
}

// N bytes of the kernel's at P, copied into the running task's own
// memory for it to read: what the C4KE layer hands a program that its
// kernel would have handed it a pointer into itself for. Freed with the
// task, or by its free().
char *ucopy(char *p, int n) {
    char *d;
    if (!(d = (char *)umem_alloc(sched_current(), n))) return 0;
    memcpy(d, p, n);
    return d;
}

// ---- turning it on ----

// This CPU: a stack for traps from user mode, the directory, and on.
// CPU 0 from mmu_init; the others as they start (sched.c smp_ap).
void mmu_cpu(int k) {
    int s;
    if (!mmu_on) return;
    if (!(s = (int)malloc(MMU_KSTACK))) {
        kputs("c4ix: panic: no memory for a trap stack\n");
        exit(-1);
    }
    mmu_kstack[k] = s;
    if (mmu_dir2) *(int *)MMU_DIRPAGES = 2;   // each CPU's MMU walks them so (mmu_init)
    // ... or three levels, user addresses to the window's end
    if (MMU_L3) { *(int *)MMU_LEVELS = 3; *(int *)MMU_VEND = mmu_uoff ? mmu_uoff + MMU_WINPAGES * MMU_PAGE : 0; }
    *(int *)MMU_KSP = s + MMU_KSTACK;
    *(int *)MMU_PTBR = (int)mmu_dir;   // until the first user task
    // Page 0: the display, the sound card, and the CPU-local window to
    // read (the libraries' data slots) but not to write: it is the
    // kernel's struct cpu. Not the ROM, so that a null pointer's read is a
    // fault (the TLEV word there still runs). c4bb's devices only for a
    // task that asks (SYS_IOPERM). docs/c4ix-mmu.md 7.
    *(int *)MMU_IOPM = MMU_IOPM_USER;
    *(int *)MMU_UWIN = mmu_uoff;
    // (until the first user task: then each switch's, mmu_switch)
    *(int *)MMU_UDIR = (int)mmu_zdir;
    mmu_udirs[k] = (int)mmu_zdir;
    *(int *)MMU_CTL = 1;
    klog("mmu: CPU %d translating user mode, its traps on a %d KB stack at 0x%08x\n",
        k, MMU_KSTACK / 1024, s);
}

static void mmu_swapinit();

// Where the window of user addresses starts: 256 MB, or past memory that
// reaches further, at the next 256 MB from its end (c4pc with all of a PC's
// memory). The window must end by 0x80000000: addresses are ints, and the
// kernel tells a user address by its being at or above mmu_uoff. 0: memory
// is too big for a window above it (user addresses are physical)
// (memory that reaches past MMU_WLAST has none: at 64 bits with one-page
// directories, 768 MB, the window's 256 MB under their 1 GB; else 1.75 GB)
// (with three levels, any memory: the window is above it, to 512 GB, and
// there is no identity case -- plan-procspace P5)
#define MMU_WLAST (sizeof(int) == 8 && !mmu_dir2 ? MMU_UWIN_LAST : 0x70000000)
static int mmu_wbase(int memsize) {
    if (memsize <= MMU_UWIN_BASE) return MMU_UWIN_BASE;
    if (memsize > MMU_WLAST && !MMU_L3) return 0;
    return (memsize + MMU_UWIN_BASE - 1) / MMU_UWIN_BASE * MMU_UWIN_BASE;
}

// At boot, before anything runs in user mode
void mmu_init() {
    int n, base;
    if (!host_has(C4IX_I_MMU)) return;
    mmu_memsize = *(int *)MMU_MEMSIZE;
    mmu_npages = mmu_memsize / MMU_PAGE;
    if ((mmu_rcache = sl4b_cache_create("urgn", sizeof(struct urgn), 32))) mmu_rcache->moves = 1;
    if (!mmu_rcache ||
        !(mmu_pg = (int *)malloc(mmu_npages * sizeof(int))) ||
        !(mmu_tc = (int *)malloc(mmu_npages * sizeof(int)))) {
        klog("mmu: no memory for its tables; left off\n");
        return;
    }
    memset((char *)mmu_tc, 0, mmu_npages * sizeof(int));
    // the machine walks two-page directories at 64 bits, if it says so
    // when asked (c4pc's MMU_DIRPAGES); else one, and the old rules
    // (with the engine's mark, 0x100: an older one's page 0 is memory
    // there, which reads back what was written)
    if (sizeof(int) == 8) { *(int *)MMU_DIRPAGES = 2; mmu_dir2 = *(int *)MMU_DIRPAGES == (MMU_DIRMARK | 2); }
    // ... and three levels, if it walks them (MMU_LEVELS): one-page
    // directories then (plan-procspace P5)
    if (sizeof(int) == 8) {
        *(int *)MMU_LEVELS = 3;
        if ((mmu_l3 = *(int *)MMU_LEVELS == (MMU_DIRMARK | 3))) { mmu_dir2 = 0; *(int *)MMU_DIRPAGES = 1; }
        else *(int *)MMU_LEVELS = 2;
    }
    mmu_reach = sizeof(int) == 4 ? 0 : MMU_L3 ? MMU_REACH64 * 512 : MMU_REACH64 << mmu_dir2;
    if (!(mmu_dir = (int *)mmu_dirpage())) {
        klog("mmu: no memory for its tables; left off\n");
        return;
    }
    memset((char *)mmu_pg, 0, mmu_npages * sizeof(int));
    // user addresses from 256 MB, or the next 256 MB past memory: the
    // window's books and the zone's map of it, with tables for a 128th of
    // memory (and a page more: the block is not page-aligned)
    if ((base = mmu_wbase(mmu_memsize))) {
        // the window: to 1 GB, two levels' reach at 64 bits and the end the
        // engine's translation arrays cover at either word; 256 MB at least
        mmu_winpages = mmu_wend(base) ? (mmu_wend(base) - base) / MMU_PAGE : MMU_WINMIN;
        if (mmu_winpages < MMU_WINMIN) mmu_winpages = MMU_WINMIN;
        n = mmu_npages / 128;
        if (n < MMU_CHUNK) n = MMU_CHUNK;
        if (n > MMU_WINPAGES / MMU_PTES) n = MMU_WINPAGES / MMU_PTES;
        n = n + 1;
        // the zone: a quarter of it, 64 MB at least and 1 GB at most
        // (plan-procspace Q8a, P5), the window's books' alone; each space
        // hands out the rest. Under 2 GB where the window starts there, a
        // quarter of what is below 2 GB: a 32-bit task's end (MMU_W32END)
        mmu_zpages = sizeof(int) == 8 && base < MMU_W32END && MMU_WINPAGES > (MMU_W32END - base) / MMU_PAGE ? (MMU_W32END - base) / MMU_PAGE / 4 : MMU_WINPAGES / 4;
        if (mmu_zpages > MMU_ZMAX) mmu_zpages = MMU_ZMAX;
        if (mmu_zpages < MMU_ZMIN) mmu_zpages = MMU_ZMIN;
        // (its books are the whole window's, for a shared map MAP_FIXED
        // outside the zone, at a space's own addresses: mmu_viewat)
        if (!mmu_vinit(&mmu_win, MMU_WINPAGES, 1, MMU_ZPAGES) ||
            !(mmu_zdir = (int *)mmu_dirpage()) || !mmu_kfill(n)) {
            klog("mmu: no memory for its tables; left off\n");
            return;
        }
        mmu_win.dir = mmu_zdir;
        mmu_win.top = MMU_ZPAGES;
        if (!(mmu_fc = (int *)malloc(mmu_npages * sizeof(int))) ||
            !(mmu_fva = (int *)malloc(mmu_npages * sizeof(int))) ||
            !(mmu_fvs = (int *)malloc(mmu_npages * sizeof(int)))) {
            klog("mmu: no memory for its tables; left off\n");
            return;
        }
        memset((char *)mmu_fc, 0, mmu_npages * sizeof(int));
        memset((char *)mmu_fva, 0, mmu_npages * sizeof(int));
        memset((char *)mmu_fvs, 0, mmu_npages * sizeof(int));
        // each frame's holders past the first (copy-on-write, P7): none, and
        // a fork copies everything, where there is no memory for them
        if ((mmu_fref = (int *)malloc(mmu_npages * sizeof(int)))) memset((char *)mmu_fref, 0, mmu_npages * sizeof(int));
        mmu_uoff = base;
    }
    mmu_on = 1;
    klog("mmu: 4 KB pages, %d of them; each user task has a space of its own, its own pages and the shared code\n",
        mmu_npages);
    if (mmu_uoff) klog("mmu: user addresses are %d MB from 0x%08x, none of them the kernel's or physical\n", MMU_WINPAGES / 256, mmu_uoff);
    else klog("mmu: memory reaches past 0x%08x: user addresses are physical ones\n", MMU_WLAST);
    if (MMU_L3) klog("mmu: three levels of tables, a space to %d GB\n", mmu_reach >> 30);
    // one program's data: half the window, and no less than it always had
    // (loader.c; --data-max MB changes it, init.c)
    if (mmu_uoff && MMU_WINPAGES / 2 * MMU_PAGE > loader_memmax) loader_memmax = MMU_WINPAGES / 2 * MMU_PAGE;
    if (!mmu_uoff && MMU_PAST(mmu_memsize - 1)) klog("mmu: user memory stays below 0x%08x, where the page tables reach\n", MMU_REACH64 << mmu_dir2);
    mmu_cpu(0);
    // 32-bit programs (plan-compat32): where the machine has the 32-bit
    // engine for a task's user mode, MMU_WMODE takes 32 (c4pcw64.elf,
    // c4pc-host64w); elsewhere it reads 0, or is not there at all
    if (sizeof(int) == 8) {
        *(int *)MMU_WMODE = 32;
        mmu_compat = *(int *)MMU_WMODE == 32;
        *(int *)MMU_WMODE = 0;
        // (none where the window is above 2 GB, a 32-bit task's end: all of
        // a big machine's memory, plan-procspace Q5)
        if (mmu_compat && mmu_uoff >= MMU_W32END) { mmu_compat = 0; klog("mmu: user addresses start past 2 GB: no 32-bit programs\n"); }
        if (mmu_compat) klog("mmu: 32-bit programs run beside 64-bit ones (MMU_WMODE)\n");
    }
    mmu_swapinit();
}

// ---- faults ----

// Whose memory VA is, for the fault's message
static void mmu_whose(int va, char *buf) {
    struct urgn *r;
    char *s;
    int i;
    r = mmu_rgn(va);
    if (va < MMU_PAGE) s = "page 0";
    else if (va >= mmu_memsize && (!mmu_uoff || va < mmu_uoff || va >= mmu_uoff + MMU_WINPAGES * MMU_PAGE)) s = "beyond memory";
    else if (mmu_uoff && va >= mmu_uoff && !r) s = "nobody's";
    else if (r && r->shared) s = "shared library code";
    else if (r && r->owner && r->guard && mmu_off(r, va) < MMU_PAGE) {
        s = "the stack guard of task ";
        i = 0;
        while (*s) { buf[i] = *s; ++s; ++i; }
        s = r->owner->name;
        while (*s && i < 44) { buf[i] = *s; ++s; ++i; }
        buf[i] = 0;
        return;
    }
    else if (r && r->owner) {
        s = "task ";
        i = 0;
        while (*s) { buf[i] = *s; ++s; ++i; }
        s = r->owner->name;
        while (*s && i < 40) { buf[i] = *s; ++s; ++i; }
        buf[i] = 0;
        return;
    }
    else if (r) s = "the kernel's, for a task being made";
    else if (mmu_phys(va) < *(int *)C4IX_HEAP_BASE) s = "the kernel's image";
    else s = "the kernel's heap";
    i = 0;
    while (*s) { buf[i] = *s; ++s; ++i; }
    buf[i] = 0;
}

// A device's access to a page its task's space has, refused as the page moved
// (mmu_fault): may it run again? Yes, unless the same task's access to the same
// page has been so refused DMA_TRIES times running on this CPU, each within
// DMA_TRYMS of the last: then the device can never use the address, whatever
// the space says (a page another space has, a frame past memory), and running
// it again would fault for ever. A move is over by the time the access runs
// again (it is done with the kernel lock held, which the fault waited for),
// so a page truly in transit is refused once, or twice if moved again.
enum { DMA_TRIES = 8, DMA_TRYMS = 1000 };
static struct task *mmu_dmat[CPU_MAX];
static int mmu_dmava[CPU_MAX], mmu_dman[CPU_MAX], mmu_dmams[CPU_MAX];
static int mmu_dmaagain(struct task *t, int va) {
    int c, now;
    c = cpu_self->id;
    now = __time();
    va = va & ~(MMU_PAGE - 1);
    if (mmu_dmat[c] == t && mmu_dmava[c] == va && now - mmu_dmams[c] < DMA_TRYMS) ++mmu_dman[c];
    else { mmu_dmat[c] = t; mmu_dmava[c] = va; mmu_dman[c] = 1; }
    mmu_dmams[c] = now;
    if (mmu_dman[c] > DMA_TRIES) {
        kprintf("c4ix: task %d (%s): a device refused its page at 0x%08x %d times running, though its space has it\n",
            t->id, t->name, va, DMA_TRIES);
        mmu_dmat[c] = 0;
        return 0;
    }
    return 1;
}

// A user task took a page fault (TRAP_SEGV): its memory back from swap,
// or say what it was, and kill it
void mmu_fault(struct task *t, int va) {
    int info, pc;
    char *what;
    char whose[64];
    struct urgn *r;
    struct task *root;
    int *e, *u, *d;
    int k, n;
    info = *(int *)MMU_FINFO;
    pc = *(int *)MMU_FPC;
    // past what the tables reach: nothing of anybody's is there
    if (t && MMU_PAST(va)) {
        kprintf("c4ix: task %d (%s): an access at 0x%08x, past what its page tables reach; killed\n", t->id, t->name, va);
        t->killsig = C4IX_SIGSEGV;
        TF_SET(t, TF_SIG);
        task_exit(-1);
        return;
    }
    // A device's use of a block of its own that is not one run of memory
    // -- a block's pages are frames from anywhere once they have been out
    // or were never touched -- the display's ring, say: the block made one
    // run, and the access runs again
    // (a page that is out is brought in below, as for the task's own
    // access: only a refusal of pages that are in -- not one run -- is this)
    r = t ? mmu_rgn_in(va, t) : 0;
    root = mmu_root(t);
    if (r && (info & MMU_FK_DMA) && (info & MMU_FK_PRESENT) && r->owner == root && mmu_contig(r)) return;
    // A store to a page a fork's copies share (PTE_COW): its own copy, and the
    // access runs again -- the task's, or a device's for it (plan-procspace P7)
    if (r && (info & MMU_FK_WRITE) && r->owner == root && !r->map && (e = mmu_home(r, va & ~(MMU_PAGE - 1))) &&
        (*e & PTE_P) && (*e & PTE_COW)) {
        if (mmu_cow(r, va)) return;
        kprintf("c4ix: task %d (%s): no memory for its own copy of a page it shares at 0x%08x; killed\n", t->id, t->name, va);
        t->killsig = C4IX_SIGSEGV;
        TF_SET(t, TF_SIG);
        task_exit(-1);
        return;
    }
    // A map's page (mmap.c): made, brought back or mapped as its map says, or,
    // where the map says no -- a hole munmap left, PROT_NONE, a store to a page
    // not to be written -- the task is killed below, as for any fault
    // (a device's touch of a map's page that is not there too: made, or
    // brought back, as for the task)
    if (r && r->map && (r->owner == root || r->map == 2) && !((info & MMU_FK_DMA) && (info & MMU_FK_PRESENT))) {
        if ((k = mmu_mapfault(t, r, va, info)) > 0) return;
        // no frame, and nothing could go out for one (swap full): shared
        // file maps' clean pages given back now (mm_shednow), and again --
        // for the task's own touch, at its trap's start; not a device's,
        // which may come in the middle of a call
        n = 0;
        while (k < 0 && !(info & MMU_FK_DMA) && n < 4 && mm_shednow() > 0) { k = mmu_mapfault(t, r, va, info); ++n; }
        if (k > 0) return;
        if (k < 0) {
            kprintf("c4ix: task %d (%s): no memory for its map's page at 0x%08x; killed\n", t->id, t->name, va);
            t->killsig = C4IX_SIGSEGV;
            TF_SET(t, TF_SIG);
            task_exit(-1);
            return;
        }
        r = 0;
    }
    // Its own memory, on swap or not touched yet: in, and the instruction
    // runs again (faults are precise). With no room for it even after
    // putting out what else could go, the task cannot go on.
    if (r && r->owner == root && mmu_isout(r, va)) {
        k = mmu_bringin(r, va);
        n = 0;
        while (!k && !(info & MMU_FK_DMA) && n < 4 && mm_shednow() > 0) { k = mmu_bringin(r, va); ++n; }
        if (k) return;
        kprintf("c4ix: task %d (%s): its memory at 0x%08x is on swap, and there is no room for it; killed\n",
            t->id, t->name, va);
        t->killsig = C4IX_SIGSEGV;
        TF_SET(t, TF_SIG);
        task_exit(-1);
        return;
    }
    // Its own page, in memory, that its space names but has not mapped: one a
    // move took out of it and could not put back (mmu_rerun, a CPU that did
    // not answer) -- or a shared library's code, not mapped in its space when
    // it was given it, where there was no memory for a table (mmu_take:
    // innerbench -Tln 40 had one c4m killed so, "not mapped"). Never a
    // stack's guard page, nor a map's page (a PROT_NONE one is named so too:
    // mmu_mapfault above has said no to it).
    d = 0;
    if (r && r->owner == root && !r->map) d = r->dir;
    else if (r && r->shared) d = mmu_dir_of(t);
    if (d && d != mmu_dir && !(r->guard && mmu_off(r, va) < MMU_PAGE) && (e = mmu_home(r, va)) && MMU_EFRAME(e) &&
        !((u = MMU_PTE0(d, va)) && (*u & PTE_P))) {
        if (!(u = mmu_pte_out(d, va))) {
            kprintf("c4ix: task %d (%s): its page at 0x%08x is in memory, and there is no memory for a table to map it in; killed\n",
                t->id, t->name, va);
            t->killsig = C4IX_SIGSEGV;
            TF_SET(t, TF_SIG);
            task_exit(-1);
            return;
        }
        // (pages put out to make the table may have been this one: then
        // the access faults again, and brings it in)
        if ((e = mmu_home(r, va)) && (k = MMU_EFRAME(e))) {
            *u = k | r->flags | (u == e ? *e & PTE_PIN : 0);
            *(int *)MMU_INVLPG = va;
        }
        return;
    }
    // Its page, and its space has it, with what this access needs: it was on its
    // way somewhere when the access faulted. A CPU moving a page takes it out of
    // the space while it copies (mmu_move) with the kernel lock held, which this
    // CPU then waited for, and by now it is back. This CPU forgets what it knew of
    // the page -- a fetch that found nothing leaves "cannot run there" behind it --
    // and the instruction runs again. Never for an operand split from its opcode
    // (MMU_FK_SPLIT): the page is there, and running again would fault for ever.
    // A device's access too (MMU_FK_DMA), where it found no page at all: the
    // display reading a blit's pixels for a task on another CPU while this
    // one moved them (mmu_compact, as persist exited: splash killed, "a
    // device's read of ... not mapped", gate g31). Its access is the task's
    // load or store of the device's register, made again as any other. Not
    // where the device found the page and refused it (MMU_FK_PRESENT: not one
    // run, or not to be written), which its space having it does not mend;
    // and only so many times running for the same page (mmu_dmaagain), so
    // that an address the device can never use still ends in the kill below.
    // (A small block's region maps nothing itself: its page is in its owner's
    // space, which is the task's.)
    if (!d && r && r->owner == root) d = mmu_dir_of(t);
    if (d && d != mmu_dir && !(info & MMU_FK_SPLIT) && !((info & MMU_FK_DMA) && (info & MMU_FK_PRESENT)) &&
        (u = MMU_PTE0(d, va))) {
        k = PTE_P | PTE_U | ((info & MMU_FK_WRITE) ? PTE_W : 0) | ((info & MMU_FK_FETCH) ? PTE_X : 0);
        if ((*u & k) == k && (!(info & MMU_FK_DMA) || mmu_dmaagain(t, va))) { *(int *)MMU_INVLPG = va; return; }
    }
    // A C4KE program writing its own code: C4KE's ps patches itself. The
    // page it writes is made writable, that page alone, and the store
    // runs again (faults are precise: the trap returns to the
    // instruction); the rest of its text stays read-only. C4IX's own
    // programs never do this, and are killed for it below.
    if (r && t->ckabi && (info & MMU_FK_WRITE) && !(info & MMU_FK_DMA) && r->code &&
        r->owner == root && r->dir && (e = MMU_PTE0(r->dir, va)) &&
        (*e & (PTE_P | PTE_U)) == (PTE_P | PTE_U) && !(*e & (PTE_W | PTE_COW))) {
        *e = *e | PTE_W;
        *(int *)MMU_INVLPG = va;
        klog("mmu: task %d (%s), a C4KE program, writes its own code: the page at 0x%08x made writable\n",
            t->id, t->name, va & ~(MMU_PAGE - 1));
        return;
    }
    if (info & MMU_FK_DMA) what = (info & MMU_FK_WRITE) ? "a device's write to" : "a device's read of";
    else what = (info & MMU_FK_WRITE) ? "write to" : (info & MMU_FK_FETCH) ? "jump to" : "read of";
    mmu_whose(va, whose);
    kprintf("c4ix: task %d (%s): page fault: %s 0x%08x (%s, %s) at pc 0x%08x; killed\n",
        t ? t->id : -1, t ? t->name : "?", what, va, whose,
        (info & MMU_FK_SPLIT) ? "an operand not next to its opcode in memory" :
        (info & MMU_FK_PRESENT) ? "not allowed" : "not mapped", pc);
    if (t) { t->killsig = C4IX_SIGSEGV; TF_SET(t, TF_SIG); }
    task_exit(-1);
}

// ---- frames ----
//
// With user addresses of their own (mmu_uoff), user memory is frames: the
// pages of heap blocks, a region's own block (an image, a stack) until
// swap puts a page out, or blocks of single frames, taken from the heap's
// top, that any page touched or coming back gets one of. A block's record
// counts its frames in use wherever they are mapped, and a block with none
// in use goes back to the heap. So swap moves a page at a time: a page put
// out gives its frame to a page coming in, and a block whose pages have
// all gone gives the heap its memory. (Without a window of user addresses
// the old way stands: a region is its heap block, freed with it, and
// there is no swap.)
static struct fchunk *mmu_fcfree, *mmu_fcall;
static int mmu_round;          // mmu_reclaim's rounds
// Pages of a block taken for single frames: a big one where the heap has
// one run that long, else a small one. Any frame serves any page, so a
// big block's free frames are as good as a new block's, and the fewer
// blocks the user's frames are in, the fewer holes they cut between the
// kernel's long-lived blocks (its RAM files).
enum { FC_SMALL = 16, FC_BIG = 256 };
// the host's swap (below): its registers, and a page through them
enum { SWAP_ADDR = 0x11c, SWAP_CMD = 0x158, SWAP_OUT = 1, SWAP_IN = 2, SWAP_DROP = 3, SWAP_RESET = 4, SWAP_HIGH = 5, SWAP_LARGEST = 6 };
static int mmu_sop(int op, int slot, int pa);
static void mmu_sput(int s);

// A block's record and its bits go in the block: a block of NP pages is NP
// pages and a page less a byte, so there are 2 KB of slack before or after its
// aligned pages, which nobody else can use. From the heap, they were two small
// blocks of the kernel's among programs' memory: after innerbench -Tln 40 the
// record of a block of frames, 32 bytes, kept in the middle of the heap for as
// long as the block lived, and free memory in two pieces round it. (Not for a
// region's own block of many pages, whose bits outgrow the slack: those are
// freed with the region, which is not for long.)
static int mmu_cnew(int raw, int base, int np, int used) {
    struct fchunk *c;
    int k, n, need, in;
    n = (np + 31) / 32;
    need = sizeof(struct fchunk) + n * sizeof(int);
    in = 1;
    if (need <= base - raw) c = (struct fchunk *)raw;
    else if (need <= raw + np * MMU_PAGE + MMU_PAGE - 1 - (base + np * MMU_PAGE)) c = (struct fchunk *)(base + np * MMU_PAGE);
    else in = 0;
    if (in) c->bits = (int *)((int)c + sizeof(struct fchunk));
    else {
        if (!(c = (struct fchunk *)malloc(sizeof(struct fchunk)))) return 0;
        if (!(c->bits = (int *)malloc(n * sizeof(int)))) { free((char *)c); return 0; }
    }
    c->inblock = in;
    memset((char *)c->bits, used ? 0 : 255, n * sizeof(int));
    c->raw = raw;
    c->base = base;
    c->npages = np;
    c->nused = used ? np : 0;
    c->onlist = 0;
    c->next = 0;
    c->tried = 0;
    // (a record from the heap may be a freed one's: mmu_fput counts a pool
    // block's bytes off as it goes)
    c->pool = 0;
    k = 0;
    while (k < np) { mmu_fc[(base >> 12) + k] = (int)c; ++k; }
    klock_take(mmu_flock);
    c->anext = mmu_fcall;
    mmu_fcall = c;
    if (!used) { c->next = mmu_fcfree; mmu_fcfree = c; c->onlist = 1; }
    klock_drop(mmu_flock);
    return (int)c;
}

// Which user address each frame from PA on is (the next NP), and in which
// space (VS); 0: none
static void mmu_fvaset(int pa, struct vspace *vs, int va, int np) {
    int k;
    k = 0;
    while (k < np) {
        mmu_fva[(pa >> 12) + k] = va ? va + k * MMU_PAGE : 0;
        mmu_fvs[(pa >> 12) + k] = va ? (int)vs : 0;
        ++k;
    }
}

// The region whose page frame I (a page of memory's number) is, by the
// reverse map (mmu_fva, mmu_fvs: the books its region is in): 0 for none.
static struct urgn *mmu_frgn(int i) {
    struct vspace *vs;
    int va;
    if (!(va = mmu_fva[i]) || !(vs = (struct vspace *)mmu_fvs[i]) || va < mmu_uoff || va - mmu_uoff >= vs->npages * MMU_PAGE) return 0;
    return MMU_VRGN(vs, va);
}

// ---- copy-on-write (plan-procspace P7) ----
//
// A fork's copy of a heap block, an image's data, its arguments and its code
// is the parent's frames, not copies of them (mmu_cowcopy): each is mapped in
// both spaces, read-only, and counted (mmu_fref: how many regions hold it
// past the first), and a writable one is marked PTE_COW. A store to one --
// the task's own, a device's, or the kernel's for it (uaccess, uspace_copy)
// -- takes a copy of its own first (mmu_cow), and the last to hold a frame
// has it to write. Code is never written, so it stays shared, one run of
// frames, as the engine wants it (MMU_WHOLE); but a C4KE program's, which it
// may write, is copied at the fork, as a stack is, and so is a block a
// device has pinned or another task borrows. While a fork's copies live their
// pages neither go out nor move (mmu_forked), so a shared frame's reverse map
// (mmu_fva, mmu_fvs) may name any of them; where it names one that has gone
// it is emptied (mmu_fputv), and that frame stays where it is until its
// region goes.

// A frame back to its block; a block with none in use, back to the heap
static void mmu_fput(int pa) {
    struct fchunk *c, **pp;
    int i, k;
    if (!(c = (struct fchunk *)mmu_fc[pa >> 12])) return;
    mmu_fva[pa >> 12] = 0;
    mmu_fvs[pa >> 12] = 0;
    klock_take(mmu_flock);
    i = (pa - c->base) >> 12;
    if (c->bits[i >> 5] & (1 << (i & 31))) { klock_drop(mmu_flock); return; }
    c->bits[i >> 5] = c->bits[i >> 5] | (1 << (i & 31));
    --c->nused;
    if (!c->onlist) { c->next = mmu_fcfree; mmu_fcfree = c; c->onlist = 1; }
    if (c->nused) { klock_drop(mmu_flock); return; }
    pp = &mmu_fcfree;
    while (*pp && *pp != c) pp = &(*pp)->next;
    if (*pp) *pp = c->next;
    pp = &mmu_fcall;
    while (*pp && *pp != c) pp = &(*pp)->anext;
    if (*pp) *pp = c->anext;
    k = 0;
    // the block's pages are the heap's again, nobody's region (a region
    // whose pages all moved or went out lives on elsewhere: mmu_unsetpg)
    while (k < c->npages) { mmu_fc[(c->base >> 12) + k] = 0; mmu_pg[(c->base >> 12) + k] = 0; ++k; }
    klock_drop(mmu_flock);
    if (c->pool) mmu_poolbytes = mmu_poolbytes - (c->npages * MMU_PAGE + MMU_PAGE - 1);
    mmu_nofnew = 0;
    // (its books last, if they are not in it: the block's address is in them)
    if (c->inblock) free((char *)c->raw);
    else {
        free((char *)c->raw);
        free((char *)c->bits);
        free((char *)c);
    }
}

static int mmu_clock(int keep, int want);

// What memory on demand has to page in: the heap, less its sixteenth for
// the kernel and less what the kernel and the regions of their own hold
// (in use, but for the blocks of single frames, and the frames of
// programs' own blocks that are free, their pages out: mmu_ftake lends
// them when there is nothing else)
int mmu_pageroom() {
    struct fchunk *c;
    int used, size, lend;
    used = *(int *)C4IX_HEAP_USED;
    size = *(int *)C4IX_HEAP_END - *(int *)C4IX_HEAP_BASE;
    lend = 0;
    klock_take(mmu_flock);
    c = mmu_fcfree;
    while (c) { if (!c->pool) lend = lend + (c->npages - c->nused) * MMU_PAGE; c = c->next; }
    klock_drop(mmu_flock);
    return size - size / 16 - (used - mmu_poolbytes - lend);
}

// Is there room in the heap for another block of NP frames, leaving the
// kernel its sixteenth? Past that, frames come from pages put out.

static int mmu_roomy(int np) {
    int used, size;
    used = *(int *)C4IX_HEAP_USED;
    size = *(int *)C4IX_HEAP_END - *(int *)C4IX_HEAP_BASE;
    return used + (np + 1) * MMU_PAGE < size - size / 16;
}

// A new block of frames, a big one if it fits: 0 if none does. From the
// heap's top (SWAP_HIGH), where the kernel's own blocks, which come from
// its bottom, are not: user memory and the kernel's grow toward each
// other, and a block of frames freed leaves a hole next to others, not
// between two RAM files.
static int mmu_fnew(int room) {
    struct fchunk *c;
    int raw, np;
    np = FC_BIG;
    while (1) {
        raw = 0;
        if (room || mmu_roomy(np)) {
            if (mmu_swapok) mmu_sop(SWAP_HIGH, 1, 0);
            raw = (int)malloc(np * MMU_PAGE + MMU_PAGE - 1);
            if (mmu_swapok) mmu_sop(SWAP_HIGH, 0, 0);
        }
        if (raw) {
            if ((c = (struct fchunk *)mmu_cnew(raw, (raw + MMU_PAGE - 1) & ~(MMU_PAGE - 1), np, 0))) {
                c->pool = 1;
                mmu_poolbytes = mmu_poolbytes + np * MMU_PAGE + MMU_PAGE - 1;
                return 1;
            }
            free((char *)raw);
            return 0;
        }
        if (np == FC_SMALL) return 0;
        np = FC_SMALL;
    }
    return 0;
}

// A free frame of a block there is already, not SKIP, for the page at VA of VS:
// of a block taken for single frames (POOL), or of any; of those, the one
// with the most frames in use, so that the emptiest give theirs up and go
// back to the heap whole. 0 if there is none.
//
// A program's own block (mmu_region: its image, its stack, a block the
// heap had in one run) has free frames where its pages went out, and they
// serve another's page only when no block of single frames has one and
// the heap has no room for another: one that did would keep the block --
// all of it, the heap's in one run -- after its program had gone, for as
// long as the page it was lent to lived (a shell's, the desktop's).
static int mmu_ftake(struct vspace *vs, int va, struct fchunk *skip, int pool) {
    struct fchunk *c, *best, **pp;
    int i;
    klock_take(mmu_flock);
    while (1) {
        best = 0;
        pp = &mmu_fcfree;
        while ((c = *pp)) {
            if (c->nused >= c->npages) { *pp = c->next; c->onlist = 0; continue; }
            if (c != skip && (!pool || c->pool) && (!best || c->nused > best->nused)) best = c;
            pp = &c->next;
        }
        if (!(c = best)) { klock_drop(mmu_flock); return 0; }
        i = 0;
        while (i < c->npages && !c->bits[i >> 5]) i = i + 32;
        while (i < c->npages && !(c->bits[i >> 5] & (1 << (i & 31)))) ++i;
        if (i < c->npages) break;
        // (counted as having one free, but none is: not on the list)
        c->nused = c->npages;
    }
    c->bits[i >> 5] = c->bits[i >> 5] & ~(1 << (i & 31));
    ++c->nused;
    if (c->nused == c->npages) {
        pp = &mmu_fcfree;
        while (*pp && *pp != c) pp = &(*pp)->next;
        if (*pp) *pp = c->next;
        c->onlist = 0;
    }
    klock_drop(mmu_flock);
    mmu_fva[(c->base >> 12) + i] = va;
    mmu_fvs[(c->base >> 12) + i] = (int)vs;
    return c->base + i * MMU_PAGE;
}

// ... and, but for a page brought in only because it follows the one a
// fault wanted (EVICT 0), from pages put out
// A frame given up by a region in books VS: one holder fewer where a fork's
// copies share it (it stays, and its reverse map forgets VS), else back to its
// block (mmu_fput)
static void mmu_fputv(int pa, struct vspace *vs) {
    int i;
    i = pa >> 12;
    if (mmu_fref && mmu_fref[i]) {
        klock_take(mmu_flock);
        if (mmu_fref[i]) {
            --mmu_fref[i];
            if (mmu_fvs[i] == (int)vs) { mmu_fva[i] = 0; mmu_fvs[i] = 0; }
            klock_drop(mmu_flock);
            return;
        }
        klock_drop(mmu_flock);
    }
    mmu_fput(pa);
}

static int mmu_fget(struct vspace *vs, int va, int keep, int evict) {
    int f, room;
    room = 0;
    while (1) {
        if ((f = mmu_ftake(vs, va, 0, 1))) return f;
        // (the heap had no block: not asked again for every frame, which is
        // 2 refused mallocs and 6 of its registers, until a block has gone
        // back or load control's next look: mmu_balance)
        if (room || !mmu_nofnew) {
            if (mmu_fnew(room)) continue;
            if (!room) mmu_nofnew = 1;
        }
        if ((f = mmu_ftake(vs, va, 0, 0))) return f;
        if (evict && vfs_reclaim(FC_BIG * MMU_PAGE)) continue;
        if (!evict) return 0;
        if (mmu_clock(keep, SWAP_AHEAD)) continue;
        // nothing could go: the kernel's sixteenth, as a last resort
        if (room) return 0;
        room = 1;
    }
    return 0;
}

// R's frames back, and its slots: each page as its home in space D has it
// (MMU_HOMEDIR, as it was), the entry emptied
static void mmu_frames_release(struct urgn *r, int *d) {
    int *e;
    int k, f;
    k = 0;
    while (k < r->npages) {
        if ((e = MMU_PTE0(d, r->va + k * MMU_PAGE))) {
            if (!(*e & PTE_P) && (*e & PTE_SWAP)) { mmu_sop(SWAP_DROP, *e >> 12 & 0xfffff, 0); mmu_sput(*e >> 12 & 0xfffff); }
            else if ((f = *e & ~(MMU_PAGE - 1))) mmu_fputv(f, r->vs);
            *e = 0;
        }
        ++k;
    }
}

// R's page at VA, marked PTE_COW, made its own to write: a copy of the frame
// a fork's copies share, or that frame, where the others have let it go. 0:
// no memory for the copy. (The copy is made before the count is, while
// nobody writes the frame: the last holder writes it only once this one has
// counted itself out.)
static int mmu_cow(struct urgn *r, int va) {
    int *e;
    int f, g, i, own, fl;
    va = va & ~(MMU_PAGE - 1);
    if (!r || !mmu_fref || !(e = mmu_home(r, va)) || !(*e & PTE_P) || !(*e & PTE_COW)) return 1;
    f = *e & ~(MMU_PAGE - 1);
    i = f >> 12;
    g = 0;
    if (mmu_fref[i] && !(g = mmu_fget(r->vs, va, va, 1))) return 0;
    if (g) memcpy((char *)g, (char *)f, MMU_PAGE);
    klock_take(mmu_flock);
    own = !mmu_fref[i];
    if (!own) {
        --mmu_fref[i];
        if (mmu_fvs[i] == (int)r->vs) { mmu_fva[i] = 0; mmu_fvs[i] = 0; }
    }
    klock_drop(mmu_flock);
    fl = (*e & (MMU_PAGE - 1) & ~(PTE_COW | PTE_A | PTE_D)) | PTE_W;
    if (own) {
        if (g) mmu_fput(g);
        if (!mmu_fva[i]) { mmu_fva[i] = va; mmu_fvs[i] = (int)r->vs; }
        *e = f | fl;
        *(int *)MMU_INVLPG = va;
        return 1;
    }
    *e = g | (fl & ~PTE_PIN);
    *(int *)MMU_INVLPG = va;
    // (another CPU running this space -- a thread -- forgets the old frame)
    if (smp_ncpu > 1) mmu_shootdown((int)MMU_HOMEDIR(r));
    return 1;
}

// ---- swap ----
//
// When the heap has no block for a region, or there is no frame for a page
// coming back, pages of idle tasks are put out to the host's swap, a page
// to a slot, and their frames are free; a task that touches one again
// takes a page fault, and it comes back into any free frame (mmu_fault),
// at the same user address, with the pages after it that went out too.
// The host keeps the pages (libjs, devices.js SWAP_*: memory beyond the
// arena, forgotten with the machine) behind registers of their own, so
// nothing a task does with the drives comes between swap's stores, and
// nothing is left behind on any drive.
//
// A page put out stays in its space, not present, with its slot in the
// entry (PTE_SWAP: its home, mmu_home): the kernel, which might follow a
// pointer into it that it did not check first, reads and writes the host's
// copy there (libjs's user window does), and never lands on whatever has
// the page's old frame now.
//
// Which go: pages of what tasks asked for (umem_alloc), not their images,
// stacks or arguments -- the asking task's too, since a page the kernel
// reaches through the window may move between its loads and stores
// (libjs looks it up each time, and finds the host's copy of one that is
// out), and a syscall that waits is run again when its task wakes, and
// checks its pointers again (uaccess brings back what they name). Not a
// page a device has used (PTE_PIN, which the host sets in the entry of
// the space it walked, the page's home): the display's framebuffer
// and rings, a drive's buffer. Which of those: a clock's (mmu_clock), going
// round memory's frames, the pages nobody has used since its hand last
// passed going first (PTE_A).
static int *mmu_sbits;         // slots in use, a bit each
static int mmu_snext;

// One page through the host's swap: OP on SLOT, at PA in memory
static int mmu_sop(int op, int slot, int pa) {
    int r;
    klock_take(mmu_flock);
    *(int *)SWAP_ADDR = pa;
    *(int *)SWAP_CMD = op | (slot << 4);
    r = *(int *)SWAP_CMD;
    klock_drop(mmu_flock);
    return r;
}

// Without the MMU a program's memory cannot move, and it may outlive what the kernel
// allocates around it. So it comes from the top of the heap and the kernel's from
// the bottom, as with the MMU (mmu_raw), and free memory is the room between them:
// when the programs have gone, it is in one piece. On a host that keeps the heap and can
// be asked (libjs); elsewhere, the heap's choice. One program that stays, started
// when the top was full, stays where it landed: nothing can be done about that here.
char *umem_block(int n) {
    char *p;
    if (!host_has(C4IX_I_C4MJS)) return vfs_malloc(n);
    mmu_sop(SWAP_HIGH, 1, 0);
    p = vfs_malloc(n);
    mmu_sop(SWAP_HIGH, 0, 0);
    return p;
}

static int mmu_salloc() {
    int i, n;
    klock_take(mmu_flock);
    i = mmu_snext; n = 0;
    while (n < mmu_swapslots) {
        if (i >= mmu_swapslots) i = 0;
        if (!(mmu_sbits[i >> 5] & (1 << (i & 31)))) {
            mmu_sbits[i >> 5] = mmu_sbits[i >> 5] | (1 << (i & 31));
            mmu_snext = i + 1;
            --mmu_sfree;
            klock_drop(mmu_flock);
            return i;
        }
        // a word of slots all in use at once
        if (mmu_sbits[i >> 5] == -1) { n = n + 32 - (i & 31); i = (i | 31) + 1; continue; }
        ++i; ++n;
    }
    klock_drop(mmu_flock);
    return -1;
}

static void mmu_sput(int s) {
    klock_take(mmu_flock);
    mmu_sbits[s >> 5] = mmu_sbits[s >> 5] & ~(1 << (s & 31));
    ++mmu_sfree;
    klock_drop(mmu_flock);
}

static void mmu_swapinit() {
    if (!mmu_uoff || !host_has(C4IX_I_C4MJS)) {
        klog("swap: none (%s)\n", mmu_uoff ? "the host keeps no pages" : "user addresses are physical");
        return;
    }
    // what the host keeps, emptied: a new boot's swap is empty
    *(int *)SWAP_CMD = SWAP_RESET;
    if ((mmu_swapslots = *(int *)SWAP_CMD) <= 0 || !(mmu_sbits = (int *)malloc((mmu_swapslots + 31) / 32 * sizeof(int)))) {
        klog("swap: none (the host keeps no pages)\n");
        return;
    }
    memset((char *)mmu_sbits, 0, (mmu_swapslots + 31) / 32 * sizeof(int));
    mmu_sfree = mmu_swapslots;
    mmu_swapok = 1;
    klog("swap: the host keeps up to %d MB of pages put out, a page at a time\n", mmu_swapslots / 256);
}

// May R's pages go? What a task asked for, mapped in its space, of a task
// that is going on: the asking one, an idle one, or one another CPU is
// running, which is told to forget them first (mmu_pageout's shootdown)
// The page at VA of R out to the host, its frame free: 0 if it cannot go
static int mmu_shootdown(int d);

static int mmu_pageout(struct urgn *r, int va) {
    int *e, *d;
    int f, s, old;
    // its home (mmu_home): mapped there, not a device's
    if (!(e = mmu_home(r, va)) || !(*e & PTE_P) || (*e & PTE_PIN) || mmu_sfree < 1) return 0;
    d = MMU_HOMEDIR(r);
    f = *e & ~(MMU_PAGE - 1);
    s = mmu_salloc();
    // out of its space -- a CPU running it forgets it now (the IPI below),
    // and each other that has it loaded before it runs it again (mmu_gen)
    // -- and its slot in its place
    old = *e;
    *e = 0;
    *(int *)MMU_INVLPG = va;
    // another CPU running the space may have the page in its TLB: it
    // forgets it, and says so, before the copy (so no store of its lands
    // after) and before the frame goes to anyone else
    if (d != mmu_zdir && !mmu_shootdown((int)d)) {
        *e = old;
        mmu_sop(SWAP_DROP, s, 0);
        mmu_sput(s);
        return 0;
    }
    if (mmu_sop(SWAP_OUT, s, f) < 0) {
        *e = old;
        mmu_sput(s);
        klog("swap: the host would not keep a page; swap off\n");
        mmu_swapok = 0;
        return 0;
    }
    *e = (s << 12) | PTE_SWAP;
    ++r->swapped;
    ++mmu_gen;
    ++mmu_swapouts;
    mmu_fput(f);
    return 1;
}

// The page at VA of R back from the host, into any free frame (a page
// never touched comes back as zeros): 0 if there is none. Of the pages
// from KEEP, which are coming in with it, none goes to make room; and
// none at all but for the page a fault wants (EVICT). It comes in as used
// (PTE_A): the instruction that wanted it has not run yet, and the clock
// is to give it its turn, not take it back first -- the instruction may
// want another page too, which putting this one out to bring in would go
// round for ever.
static int mmu_pagein(struct urgn *r, int va, int keep, int evict) {
    int *h;
    int f, s, fl;
    // out, its home says (its space's entry, or the zone's map's: mmu_home),
    // where its slot is, so the table is there already
    if (!(h = mmu_home(r, va)) || (*h & PTE_P) || !(*h & PTE_SWAP)) return 1;
    if (!(f = mmu_fget(r->vs, va, keep, evict))) return 0;
    // (the word again: taking a frame does not put this page out, but reads
    // it after, as it was read before)
    h = mmu_home(r, va);
    s = *h >> 12 & 0xfffff;
    mmu_sop(SWAP_IN, s, f);
    mmu_sput(s);
    // as its region has it: a map's as its map says (mmap.c; PROT_NONE, its
    // frame named, not mapped), an object's in the zone's map, whose views
    // map it as they touch it
    if (r->map == 2 || MMU_HOMEDIR(r) == mmu_zdir) *h = f | PTE_P | PTE_U | PTE_W;
    else if (r->map) *h = (fl = mmu_mapfl(r, va)) ? f | fl | PTE_A : f;
    else *h = f | r->flags | PTE_A;
    *(int *)MMU_INVLPG = va;
    --r->swapped;
    ++mmu_swapins;
    return 1;
}

// The page at VA of R back, and up to SWAP_AHEAD - 1 after it that are out
// too, while there are frames free for them (a program goes through its
// memory in order more often than not, but when memory is short a page it
// may never want is not worth one it does): 0 if the page itself could
// not come back
static int mmu_bringin(struct urgn *r, int va) {
    int *e;
    int k, n, end, fresh, c0;
    va = va & ~(MMU_PAGE - 1);
    fresh = (e = mmu_home(r, va)) && (*e & PTE_ZERO);
    c0 = __c4_cycles();
    if (!mmu_pagein(r, va, va, 1)) { mmu_pgcyc = mmu_pgcyc + (__c4_cycles() - c0); return 0; }
    n = 1;
    end = r->va + r->npages * MMU_PAGE;
    k = va + MMU_PAGE;
    while (n < SWAP_AHEAD && k < end && mmu_isout(r, k) && mmu_pagein(r, k, va, 0)) { ++n; k = k + MMU_PAGE; }
    // (load control's measure, mmu_balance)
    mmu_pgcyc = mmu_pgcyc + (__c4_cycles() - c0);
    // said once for a block while its pages come back, not for each
    // sixteen: the log is 64 KB. A page's first touch is not news.
    if (fresh) ++mmu_firsts;
    else if (r != mmu_lastin) {
        if (mmu_say())
            klog("swap: %d KB of task %d (%s) at 0x%08x back in, the rest of its block as it is touched\n",
                n * 4, r->owner ? r->owner->id : 0, r->owner ? r->owner->name : "a shared map", va);
        mmu_lastin = r;
    }
    return 1;
}

// Every page of R back
static int mmu_bringall(struct urgn *r) {
    int k;
    k = 0;
    while (r->swapped && k < r->npages) {
        if (mmu_isout(r, r->va + k * MMU_PAGE) && !mmu_bringin(r, r->va + k * MMU_PAGE)) return 0;
        ++k;
    }
    return 1;
}

// A page fault or a syscall's pointer at VA, T's own memory out: back. A
// map's page, made or brought back as its map says (none: a hole, PROT_NONE)
static int mmu_fetch(struct task *t, int va) {
    struct urgn *r;
    struct task *root;
    int fl;
    root = mmu_root(t);
    if ((r = mmu_rgn_in(va, t)) && r->map && (r->owner == root || r->map == 2)) {
        va = va & ~(MMU_PAGE - 1);
        return (fl = mm_pgflags(root, va)) > 0 && mmu_mapin(root, r, va, fl, r->map == 2 ? mmu_dir_of(root) : r->dir);
    }
    if (!r || r->owner != root || !mmu_isout(r, va)) return 0;
    return mmu_bringin(r, va);
}

// ---- mmap's pages (mmap.c; plan-mmap.md M2, M3) ----
//
// Under the window a map is a region of its own: user addresses, no memory,
// and in its home an empty entry for each page, neither present nor
// out. Nothing is made until a page is touched. Then -- a fault, or a
// syscall's pointer into it (mmu_fetch) -- mmap.c says what the page is to
// the task that touched it (mm_pgflags: its PROT as the entry's bits, 0 for
// PROT_NONE, -1 for none at all: a hole) and fills a frame for it (mm_pgfill:
// zeros, or the file's bytes). The entry in the task's space has the page's
// PROT, so a store to a read-only page faults, and the fault is refused.
//
// A private map's region is its task's (map 1): its pages go out to swap and
// come back, and move, as a heap block's do; a page a munmap took is empty
// again, and so is one MAP_FIXED or MADV_DONTNEED made anew. A fork copies it
// as it copies the rest (mmu_copy): a hole stays a hole, and a page not
// touched yet is zeros in the child -- so before it, a map of a file has its
// pages read in (mm_prefork).
//
// A shared map's region is nobody's (map 2: mmap.c's object, one for each
// file mapped shared, or for each MAP_SHARED|MAP_ANONYMOUS map): its frames
// are in the zone's map once, and each task that maps it -- the maps are
// its views -- has them mapped in its own space as it touches them, at the
// same addresses, with its own view's PROT. So every process sees every
// other's stores at once, as on Linux, and a fork's child has the parent's
// views, not copies. Its pages neither go out nor move: every space that has
// one would have to be told (plan-mmap.md, "Going out").
int mmu_window() { return mmu_on && mmu_uoff; }

// A map's region of N bytes: T's (its root's), or nobody's (T 0: a shared
// map's object); at AT, where those addresses are free (MAP_FIXED), or
// anywhere (AT 0). Its address, or 0. An object made anywhere leaves the
// window's next addresses after it alone for a while (MMU_OBJGAP: the next
// region is put past them), so that it has room to grow into (mmu_objgrow).
// A task's map of MMU_BIGMAP pages or more goes at the window's top
// (mmu_valloc_top), the rest where next-fit puts them
enum { MMU_OBJGAP = 4096, MMU_BIGMAP = 4096 };
static int mmu_mapnew(struct task *t, int n, int at) {
    struct urgn *r;
    int np;
    if (!mmu_on || !mmu_uoff) return 0;
    np = (n + MMU_PAGE - 1) / MMU_PAGE;
    if (np < 1 || np > MMU_WINPAGES || !(r = (struct urgn *)sl4b_alloc(mmu_rcache))) return 0;
    r->kind = UR_BLOCK;
    r->npages = np;
    r->lazy = 1;
    r->map = t ? 1 : 2;
    // (its addresses from its owner's books, an object's from the window's:
    // the zone's, at the same address in every space that views it)
    r->vs = 0;
    klock_take(mmu_ulock);
    mmu_vsto(r, t ? MMU_VS(t) : &mmu_win);
    if (at) r->va = mmu_vtake(r->vs, at, np) ? at : 0;
    else if (t && np >= MMU_BIGMAP) r->va = mmu_valloc_top(r->vs, np);
    else if ((r->va = mmu_valloc(r->vs, np)) && !t && r->vs->vnext + MMU_OBJGAP < r->vs->top) r->vs->vnext = r->vs->vnext + MMU_OBJGAP;
    if (!r->va) { mmu_vsto(r, 0); klock_drop(mmu_ulock); sl4b_free(mmu_rcache, (char *)r); return 0; }
    mmu_setvpg(r->vs, r->va, np, (int)r);
    klock_drop(mmu_ulock);
    // a task's: what it asked for, its pages may go out, and it goes with its heap
    if (t) { r->heap = 1; mmu_give(r, mmu_root(t), PTE_P | PTE_U | PTE_W); }
    // an object's: its pages go out and move, every view's space told (mmu_objout)
    else { r->canout = 1; r->canmove = 1; }
    return r->va;
}
int mmu_mapregion(struct task *t, int n) { return t ? mmu_mapnew(t, n, 0) : 0; }

// A view of a shared map's object in T's space at VA, N bytes: an object in
// the zone is at its addresses in every space already; one made MAP_FIXED at
// a space's own addresses (mmu_mapnew's AT past the zone) has them in T's
// books too, the object's, so that T hands none of them out while it views
// it -- 1, or 0 where T has something of its own there (and no view). ON 0:
// the view gone, and those addresses T's to hand out again. Two views of one
// such object that overlap in one space are one there: the first to go
// takes the addresses.
int mmu_viewat(struct task *t, int va, int n, int on) {
    struct urgn *o;
    struct vspace *vs;
    int *w;
    int i, k, np;
    if (!mmu_window() || MMU_INZONE(va) || !(t = mmu_root(t)) || !(vs = (struct vspace *)t->mmvs)) return 1;
    if (!(o = MMU_VRGN(&mmu_win, va)) || o->map != 2) return on ? 0 : 1;
    i = (va - mmu_uoff) >> 12;
    np = (n + (va & (MMU_PAGE - 1)) + MMU_PAGE - 1) / MMU_PAGE;
    if (!on) {
        klock_take(mmu_ulock);
        mmu_vdel(vs, va & ~(MMU_PAGE - 1), np, (int)o);
        klock_drop(mmu_ulock);
        return 1;
    }
    if (i < vs->lo || i + np > vs->npages) return 0;
    klock_take(mmu_ulock);
    while (!(k = mmu_vtabs(vs, i, np))) ;
    if (k > 0) {
        k = 0;
        while (k < np && (!(w = mmu_vw(vs, i + k)) || !*w || *w == (int)o)) ++k;
        if (k == np) mmu_vrange(vs, i, np, VR_SET, (int)o);
        k = k == np;
    } else k = 0;
    klock_drop(mmu_ulock);
    return k;
}
int mmu_objregion(int n, int at) { return mmu_mapnew(0, n, at); }
// An object's region at VA grown to NP pages, into the addresses after it,
// where they are free: 1, else 0 (its views' addresses stay where they are)
int mmu_objgrow(int va, int np) {
    struct urgn *r;
    int k;
    if (!(r = mmu_rgn_in(va, 0)) || r->map != 2 || r->va != va || np > MMU_WINPAGES) return 0;
    if (np <= r->npages) return 1;
    k = np - r->npages;
    klock_take(mmu_ulock);
    if (!mmu_vtake(r->vs, r->va + r->npages * MMU_PAGE, k)) { klock_drop(mmu_ulock); return 0; }
    mmu_setvpg(r->vs, r->va + r->npages * MMU_PAGE, k, (int)r);
    r->npages = np;
    klock_drop(mmu_ulock);
    return 1;
}
// T's private map's region split at VA, its pages from there a region of
// their own (MAP_FIXED of a shared map into part of it: mmap.c): 1, or 0
// where it cannot be (a fork's copies share it, it is lent, or not T's)
int mmu_mapsplit(struct task *t, int va) {
    struct urgn *r, *n;
    int *e;
    int k, out;
    if (!(r = mmu_rgn_in(va, t)) || r->map != 1 || r->owner != mmu_root(t) || r->peer[0] || r->peer[1] || mmu_forked(r)) return 0;
    if (va == r->va) return 1;
    if (!(n = (struct urgn *)sl4b_alloc(mmu_rcache))) return 0;
    memcpy((char *)n, (char *)r, sizeof(struct urgn));
    n->fk = 0;
    n->va = va;
    n->npages = (r->va + r->npages * MMU_PAGE - va) / MMU_PAGE;
    // its pages out on swap, the tail's own count
    out = 0;
    k = 0;
    while (k < n->npages) {
        if (mmu_isout(r, va + k * MMU_PAGE)) ++out;
        ++k;
    }
    n->swapped = out;
    klock_take(mmu_ulock);
    r->npages = r->npages - n->npages;
    r->swapped = r->swapped - out;
    n->next = r->next;
    r->next = n;
    n->vs = 0;
    mmu_vsto(n, r->vs);
    mmu_setvpg(n->vs, n->va, n->npages, (int)n);
    klock_drop(mmu_ulock);
    MMU_RCAN(n);
    return 1;
}
// ... an object's let go of: every view of it gone, out of every space
void mmu_objfree(int va) {
    struct urgn *r;
    if ((r = mmu_rgn_in(va, 0)) && r->map == 2) mmu_release(r);
}
// ... T's private map's, its last page unmapped (mmap.c; free() of a map
// leaves it: umem_free)
void mmu_mapfree(struct task *t, int va) {
    struct urgn *r;
    if ((r = mmu_rgn_in(va, t)) && r->map == 1 && r->owner == mmu_root(t) && r->va == va) mmu_release(r);
}

// The entry bits R's page at VA has (mm_pgflags), 0 for none: not to be mapped
static int mmu_mapfl(struct urgn *r, int va) {
    int fl;
    fl = mm_pgflags(r->owner, va);
    return fl > 0 ? fl : 0;
}

// R's page at VA mapped in the space D with FL, made where it has nothing
// yet as T's map has it: 0 if there is not the memory. Its home (mmu_home)
// is its owner's space -- D, for a task's own map -- or, for an object's,
// the zone's map, where it is mapped for the kernel; D is then a view's
// space (0: none, the kernel's own reach, mmu_mapkern). FL 0: named in its
// home, not mapped (PROT_NONE: mmap.c's own reach of it, by its frame).
static int mmu_mapin(struct task *t, struct urgn *r, int va, int fl, int *d) {
    int *e, *u, *h;
    int f;
    // out: back first
    if (mmu_isout(r, va) && !mmu_bringin(r, va)) return 0;
    // the tables first, where making one may put pages out; then its frame
    // (as mmu_pagein)
    h = MMU_HOMEDIR(r);
    if (!(h == mmu_zdir ? mmu_pte(h, va, 1) : mmu_pte_out(h, va))) return 0;
    if (d && d != h && fl && !mmu_pte_out(d, va)) return 0;
    e = mmu_pte(h, va, 0);
    if (!*e) {
        if (!(f = mmu_fget(r->vs, va, va, 1))) return 0;
        // (the file not read: no memory to read it through, or the disk's
        // refusal; the page not had, as with no frame)
        if (!mm_pgfill(t, va, (char *)f)) { mmu_fput(f); return 0; }
        e = mmu_pte(h, va, 0);
        *e = h == mmu_zdir ? f | PTE_P | PTE_U | PTE_W : f;
    }
    // (put out again while a table was made)
    else if (!(*e & PTE_P) && (*e & PTE_SWAP)) { if (!mmu_bringin(r, va)) return 0; e = mmu_pte(h, va, 0); }
    f = *e & ~(MMU_PAGE - 1);
    // its own space's entry: mapped with FL, or named
    if (h == d) {
        if (fl) *e = f | fl | PTE_A | (*e & PTE_PIN);
        else if (!(*e & PTE_P)) *e = f;
    }
    // a view's
    else if (d && (u = fl ? mmu_pte(d, va, 0) : MMU_PTE0(d, va))) *u = fl ? f | fl | PTE_A : 0;
    *(int *)MMU_INVLPG = va;
    // an object's: the pages after it that are in memory mapped in this space
    // too, as its view has them (not marked used: the clock may still take
    // them), so that a task reading through a shared map does not fault on
    // every page another brought in
    if (r->map == 2 && d && fl) mmu_objaround(t, r, va, d);
    return 1;
}

// T's fault at VA in R, a map's region: 1, it may run again; 0, refused (a
// hole, PROT_NONE, a store to a page not to be written, a jump); -1, no memory
static int mmu_mapfault(struct task *t, struct urgn *r, int va, int info) {
    struct task *root;
    int fl;
    va = va & ~(MMU_PAGE - 1);
    root = mmu_root(t);
    fl = mm_pgflags(root, va);
    if (fl <= 0 || ((info & MMU_FK_WRITE) && !(fl & PTE_W)) || (info & MMU_FK_FETCH)) return 0;
    // (a device's too: it walks the task's space, as kernel mode does)
    return mmu_mapin(root, r, va, fl, r->map == 2 ? mmu_dir_of(root) : r->dir) ? 1 : 0 - 1;
}

// The page at VA of a map where the kernel can reach it, by its frame
// (mmu_kva): made, or brought back, whatever its PROT (mmap.c's own reads
// and writes of it). T's map; or an object's page (T 0, or T's view of it).
// 0: it cannot be (a hole, no memory)
int mmu_mapkern(struct task *t, int va) {
    struct urgn *r;
    int *e, fl;
    va = va & ~(MMU_PAGE - 1);
    if (!(r = mmu_rgn_in(va, t)) || !r->map) return 0;
    if (r->map == 2) {
        if ((e = mmu_home(r, va)) && (*e & PTE_P)) return 1;
        return mmu_mapin(t, r, va, 0, 0);
    }
    if (r->owner != mmu_root(t) || (fl = mm_pgflags(r->owner, va)) < 0) return 0;
    if ((e = mmu_home(r, va)) && MMU_EFRAME(e)) return 1;
    return mmu_mapin(r->owner, r, va, fl, r->dir);
}

// ... and its kernel's address there: the frame's, and VA's place in it
int mmu_kva(struct task *t, int va) {
    struct urgn *r;
    int *e, f;
    if (!mmu_mapkern(t, va) || !(r = mmu_rgn_in(va, t)) || !(e = mmu_home(r, va & ~(MMU_PAGE - 1))) || !(f = MMU_EFRAME(e))) return 0;
    return f | (va & (MMU_PAGE - 1));
}

// Has the map's page at VA anything in it: 1 a frame, 2 a slot (it is out),
// 0 nothing (never made, or made empty again). T's map, or an object's (T
// may be 0)
int mmu_mapstate(struct task *t, int va) {
    struct urgn *r;
    int *e;
    if (!(r = mmu_rgn_in(va, t)) || !r->map || !(e = mmu_home(r, va))) return 0;
    if (MMU_EFRAME(e)) return 1;
    return mmu_isout(r, va) ? 2 : 0;
}

// N bytes of T's private map at VA made empty again, as never touched: out of
// its space, their frames and slots back (munmap, MAP_FIXED, MADV_DONTNEED).
// Not an object's: 0, and mmap.c does without
int mmu_mapdrop(struct task *t, int va, int n) {
    struct urgn *r;
    int *u;
    int k, s, f;
    if (!(r = mmu_rgn_in(va, t)) || r->map != 1 || !r->dir) return 0;
    // out of its space first, every CPU running it told, their entries still
    // naming them; then given back
    k = va;
    while (k < va + n) {
        if ((u = MMU_PTE0(r->dir, k)) && (*u & PTE_P)) *u = *u & ~PTE_P;
        *(int *)MMU_INVLPG = k;
        k = k + MMU_PAGE;
    }
    mmu_shootdown((int)r->dir);
    k = va;
    while (k < va + n) {
        if ((u = MMU_PTE0(r->dir, k))) {
            if (*u & PTE_SWAP) {
                s = *u >> 12 & 0xfffff;
                mmu_sop(SWAP_DROP, s, 0);
                mmu_sput(s);
                --r->swapped;
            } else if ((f = *u & ~(MMU_PAGE - 1))) mmu_fput(f);
            *u = 0;
        }
        k = k + MMU_PAGE;
    }
    ++mmu_gen;
    return 1;
}

// T's map's pages at VA, N bytes, mapped in its space with FL from now
// (mprotect; 0, not at all: PROT_NONE, a hole, or an object's view gone).
// Pages not in its space yet take it when they come (mmu_mapin)
void mmu_mapprot(struct task *t, int va, int n, int fl) {
    struct urgn *r;
    int *u, *d;
    int k, f;
    if (!(r = mmu_rgn_in(va, t)) || !r->map) return;
    d = r->map == 2 ? mmu_dir_of(t) : r->dir;
    if (!d || d == mmu_dir) return;
    k = va;
    while (k < va + n) {
        // (a page out has its slot there, not a frame: mmu_home)
        if ((u = MMU_PTE0(d, k)) && (f = MMU_EFRAME(u))) {
            // a task's own map's entry is its page's home, and keeps naming
            // its frame (a view's is the object's, in the zone's map); a
            // device's pin stays
            if (fl) *u = f | fl | (*u & (PTE_A | PTE_D | PTE_PIN));
            else *u = r->map == 1 ? f | (*u & PTE_PIN) : 0;
            *(int *)MMU_INVLPG = k;
        }
        k = k + MMU_PAGE;
    }
    mmu_shootdown((int)d);
    ++mmu_gen;
}

// ---- a shared map's object's pages, out and moved (plan-mmap.md M4) ----
//
// An object's page is in every space of its views that has touched it. So it
// goes out, or moves, as one task's does, but with every one of those spaces
// told: their entries saved and emptied, each space shot down (a CPU running
// it forgets the page before its frame changes), then the frame put out or
// copied, and a moved page's entries written again with its new frame. The
// spaces are its views' tasks', from mmap.c's list of them (mm_objspaces),
// which only changes with the kernel lock held, as this runs. A page with
// more than MMU_OBJVIEWS spaces, or one of a view whose task may not page
// now (TF_PAGEOK), stays where it is. What changed in a page is its sum's to
// say (mmap.c), not its D bits: a page that went out and came back is
// written back as one that did not.
enum { MMU_OBJVIEWS = 32 };
static int mmu_objkept;        // pages that stayed for having more spaces than that

// The spaces with VA in them (up to MMU_OBJVIEWS) into D: how many, or -1
// where it may not go now (more of them, or a view's task that may not page)
static int mmu_objviews(int va, int **d) {
    int n;
    if ((n = mm_objspaces(va, d, MMU_OBJVIEWS)) < 0 && !(mmu_objkept++ & 1023) && mmu_say())
        klog("mmu: shared map pages kept in memory: more than %d spaces map them, or one may not page now (%d so far)\n", MMU_OBJVIEWS, mmu_objkept);
    return n;
}

// Its views' entries for VA saved in OLD and emptied, and every space shot
// down: 1; or all put back, 0. Not one a device has used through a view
// (PTE_PIN there: a task's device, or kernel mode's in that task's trap,
// whose UDIR is its own space, plan-procspace P3): 0, nothing changed
static int mmu_objunmap(int va, int **d, int n, int *old) {
    int *u;
    int k;
    k = 0;
    while (k < n) { if ((u = MMU_PTE0(d[k], va)) && (*u & PTE_PIN)) return 0; ++k; }
    k = 0;
    while (k < n) {
        u = MMU_PTE0(d[k], va);
        old[k] = u ? *u : 0;
        if (u) *u = 0;
        ++k;
    }
    *(int *)MMU_INVLPG = va;
    k = 0;
    while (k < n && mmu_shootdown((int)d[k])) ++k;
    if (k == n) { ++mmu_gen; return 1; }
    k = 0;
    while (k < n) { if ((u = MMU_PTE0(d[k], va))) *u = old[k]; ++k; }
    return 0;
}

// Up to MMU_AROUND pages of R after VA, in memory and not in the space D
// yet, mapped there as T's view of them says
enum { MMU_AROUND = 15 };
static void mmu_objaround(struct task *t, struct urgn *r, int va, int *d) {
    int *e, *u;
    int k, a, fl;
    k = 1;
    while (k <= MMU_AROUND) {
        a = va + k * MMU_PAGE;
        if (a >= r->va + r->npages * MMU_PAGE || !(e = MMU_PTE0(mmu_zdir, a)) || !(*e & PTE_P) || (*e & PTE_PIN)) return;
        if (!(u = MMU_PTE0(d, a))) return;
        if (!(*u & PTE_P)) {
            if ((fl = mm_pgflags(t, a)) <= 0) return;
            *u = (*e & ~(MMU_PAGE - 1)) | fl;
        }
        ++k;
    }
}

// The object page at VA of R out to the host, if nobody has used it since
// the clock's hand last passed (PTE_A in any view's entry: cleared in all,
// and it stays): 1 if it went
static int mmu_objout(struct urgn *r, int va) {
    int *d[MMU_OBJVIEWS];
    int old[MMU_OBJVIEWS];
    int *e, *u;
    int n, k, used, f, s;
    if (!(e = MMU_PTE0(mmu_zdir, va)) || !(*e & PTE_P) || (*e & PTE_PIN) || mmu_sfree < 1) return 0;
    if ((n = mmu_objviews(va, d)) < 0) return 0;
    used = 0;
    k = 0;
    while (k < n) {
        if ((u = MMU_PTE0(d[k], va)) && (*u & PTE_A)) { *u = *u & ~PTE_A; used = 1; }
        ++k;
    }
    if (used) { *(int *)MMU_INVLPG = va; return 0; }
    f = *e & ~(MMU_PAGE - 1);
    if ((s = mmu_salloc()) < 0) return 0;
    if (!mmu_objunmap(va, d, n, old)) { mmu_sput(s); return 0; }
    // (whether it goes out as it was: write-back need not bring it back)
    mm_pgout(va, (char *)f);
    if (mmu_sop(SWAP_OUT, s, f) < 0) {
        k = 0;
        while (k < n) { if ((u = MMU_PTE0(d[k], va))) *u = old[k]; ++k; }
        mmu_sput(s);
        klog("swap: the host would not keep a page; swap off\n");
        mmu_swapok = 0;
        return 0;
    }
    *e = (s << 12) | PTE_SWAP;
    ++r->swapped;
    ++mmu_swapouts;
    mmu_fput(f);
    return 1;
}

// Is swap short: under a quarter of its slots free (mm_shed)
int mmu_swapshort() { return mmu_swapok && mmu_sfree < mmu_swapslots / 4; }

// The object page at VA given back where nobody has used it since the last
// look (PTE_A, cleared in every view as it goes) and it is as its file has
// it (mm_pgclean): every view's entry emptied and its space shot down first,
// so that no store lands between the look and the drop; then its frame back,
// and the kernel's entry empty, to be read from the file again at its next
// touch. Only from mm_shed, at a trap's start: the kernel reaches a page that
// is out through the host's copy, but one dropped has none, so it must not
// go where a syscall has a pointer into it in hand. 1 if it went
int mmu_objdrop(int va) {
    int *d[MMU_OBJVIEWS];
    int old[MMU_OBJVIEWS];
    struct urgn *r;
    int *e, *u;
    int n, k, used, f;
    if (!(r = mmu_rgn_in(va, 0)) || r->map != 2) return 0;
    if (!(e = MMU_PTE0(mmu_zdir, va)) || !(*e & PTE_P) || (*e & PTE_PIN)) return 0;
    if ((n = mmu_objviews(va, d)) < 0) return 0;
    used = 0;
    k = 0;
    while (k < n) {
        if ((u = MMU_PTE0(d[k], va)) && (*u & PTE_A)) { *u = *u & ~PTE_A; used = 1; }
        ++k;
    }
    if (used) { *(int *)MMU_INVLPG = va; return 0; }
    f = *e & ~(MMU_PAGE - 1);
    if (!mmu_objunmap(va, d, n, old)) return 0;
    if (!mm_pgclean(va, (char *)f)) {
        k = 0;
        while (k < n) { if ((u = MMU_PTE0(d[k], va))) *u = old[k]; ++k; }
        return 0;
    }
    *e = 0;
    ++mmu_gen;
    mmu_fput(f);
    return 1;
}

// The object page at VA of R into a free frame of another block than FROM,
// every view's entry written again with it; or, with none free and OUT, out
// (mmu_move's, for an object's page): 0 if neither
static int mmu_objmove(struct urgn *r, int va, struct fchunk *from, int out) {
    int *d[MMU_OBJVIEWS];
    int old[MMU_OBJVIEWS];
    int *e, *u;
    int n, k, f, g;
    if (!(e = MMU_PTE0(mmu_zdir, va)) || !(*e & PTE_P) || (*e & PTE_PIN)) return 0;
    if (!(g = mmu_ftake(r->vs, va, from, 1)) && (!out || !(g = mmu_ftake(r->vs, va, from, 0)))) return out ? mmu_objout(r, va) : 0;
    if ((n = mmu_objviews(va, d)) < 0 || !mmu_objunmap(va, d, n, old)) { mmu_fput(g); return 0; }
    f = *e & ~(MMU_PAGE - 1);
    memcpy((char *)g, (char *)f, MMU_PAGE);
    *e = g | (*e & (MMU_PAGE - 1));
    k = 0;
    while (k < n) {
        if (old[k] && (u = MMU_PTE0(d[k], va))) *u = g | (old[k] & (MMU_PAGE - 1));
        ++k;
    }
    *(int *)MMU_INVLPG = va;
    ++mmu_gen;
    ++mmu_moves;
    mmu_fput(f);
    return 1;
}

// What went out of one block, said once for up to a MB of it, and when
// pages of another block go, or the block is freed: the log is 64 KB, and
// a program bigger than memory puts pages out at every fault
// (the task and its name kept from the run's start: the run is said
// later, when the region or its task may be gone; nothing said while
// mmu_kalloc reclaims, which klog reaches as its file grows -- a klog
// inside a klog)
static void mmu_runlog() {
    if (mmu_runr && mmu_runn && !mmu_quiet && mmu_say())
        klog("swap: %d KB of task %d (%s) at 0x%08x out%s\n", mmu_runn * 4, mmu_runid, mmu_runname, mmu_runva,
            mmu_shootdowns != mmu_runshot ? ", the CPU running it told to forget them first (an IPI)" :
            mmu_shootlater == mmu_runlater ? "" : mmu_runon ? ", the CPU running it, in the kernel, told to forget them on its way back" :
            ", the CPU that ran it last told to forget them before it runs it again");
    mmu_runr = 0;
    mmu_runn = 0;
}

// The page at VA of R out, as part of a run for the log: 0 if it could not go
static int mmu_out(struct urgn *r, int va) {
    int k;
    if (r != mmu_runr || mmu_runn >= 256) {
        mmu_runlog();
        mmu_runr = r; mmu_runva = va; mmu_runshot = mmu_shootdowns; mmu_runlater = mmu_shootlater;
        mmu_runon = r->owner->oncpu;
        mmu_runid = r->owner->id;
        k = 0;
        while (k < 31 && r->owner->name[k]) { mmu_runname[k] = r->owner->name[k]; ++k; }
        mmu_runname[k] = 0;
    }
    if (!mmu_pageout(r, va)) return 0;
    ++mmu_runn;
    // allocation takes the kernel lock from now, where swap runs (sched_light)
    mmu_short = 1;
    return 1;
}

// Swap's clock: up to WANT pages put out, how many went. The hand goes
// round memory's frames, and each in use is the page the reverse map says
// it is (mmu_frgn: whichever space that is, plan-procspace P3); a page used
// since the hand last passed (PTE_A, set in its space's entry as the MMU
// fills a translation) is passed over, its bit cleared and the translation
// forgotten so that a use sets it again, and the first that has not been
// used goes -- any task's, the asking one's too (mmu_canout). Never one of
// the SWAP_AHEAD pages from KEEP, which are coming in, nor one a device has
// used (PTE_PIN). Two turns round memory find one if any can go: the first
// clears what the second finds.
static int mmu_clock(int keep, int want) {
    struct vspace *vs;
    struct urgn *r;
    int *e, *d;
    int i, n, seen, va;
    if (!mmu_swapok || !sched_has_bkl()) return 0;
    // (allocation takes the kernel lock from the first page out: said before it,
    // and whoever is on the light path off it)
    if (!mmu_short && mmu_still()) { mmu_short = 1; mmu_unstill(); }
    n = 0; seen = 0;
    while (n < want && seen < 2 * mmu_npages) {
        if (mmu_chand < 1 || mmu_chand >= mmu_npages) mmu_chand = 1;
        i = mmu_chand;
        mmu_chand = i + 1;
        ++seen;
        // a frame of a block of frames that a user page has (mmu_fput
        // forgets its address as it is freed)
        if (!mmu_fc[i] || !(va = mmu_fva[i]) || (va >= keep && va < keep + SWAP_AHEAD * MMU_PAGE)) continue;
        // (mmu_frgn and mmu_home written out: the hand passes
        // thousands of frames for each page that goes)
        vs = (struct vspace *)mmu_fvs[i];
        r = vs && va >= mmu_uoff && va - mmu_uoff < vs->npages * MMU_PAGE ? MMU_VRGN(vs, va) : 0;
        if (!mmu_canout(r)) {
            // the rest of the region's own block, which is all R's
            while (r && mmu_chand < mmu_npages && mmu_pg[mmu_chand] == (int)r) { ++mmu_chand; ++seen; }
            continue;
        }
        // the page's frame still, as its home has it (mmu_home), mapped there
        // and not a device's
        d = MMU_HOMEDIR(r);
        if (!(e = MMU_PTE0(d, va)) || !(*e & PTE_P) || (*e & PTE_PIN) || (*e & ~(MMU_PAGE - 1)) != i << 12) continue;
        // a shared map's page: mapped in each of its views' spaces
        if (r->map == 2) { if (mmu_objout(r, va)) ++n; continue; }
        if (*e & PTE_A) {
            *e = *e & ~PTE_A;
            *(int *)MMU_INVLPG = va;
        } else if (mmu_out(r, va)) ++n;
    }
    return n;
}

// The page at VA of R into a free frame of another block than FROM, at the
// same user address -- a copy, no swap -- or, with none free, out (OUT; or
// without it, only into a block of single frames, and never out): 0 if it
// could do neither. As a page put out leaves its space, so this one does
// while it is copied: a CPU running it forgets it first, and each other
// that has the space loaded before it next runs it (mmu_gen).
static int mmu_move(struct urgn *r, int va, struct fchunk *from, int out) {
    int *e, *d;
    int f, g, old;
    // a shared map's object's: every space that has the page names it
    if (r->map == 2) return mmu_objmove(r, va, from, out);
    // its home (a small block's region's: its chunk's, in its owner's space)
    d = MMU_HOMEDIR(r);
    if (!(e = MMU_PTE0(d, va)) || !(*e & PTE_P) || (*e & PTE_PIN)) return 0;
    if (!(g = mmu_ftake(r->vs, va, from, 1)) && (!out || !(g = mmu_ftake(r->vs, va, from, 0)))) return out && mmu_canout(r) ? mmu_out(r, va) : 0;
    f = *e & ~(MMU_PAGE - 1);
    old = *e;
    *e = 0;
    *(int *)MMU_INVLPG = va;
    if (d != mmu_zdir && !mmu_shootdown((int)d)) { *e = old; mmu_fput(g); return 0; }
    memcpy((char *)g, (char *)f, MMU_PAGE);
    *e = g | (old & (MMU_PAGE - 1));
    *(int *)MMU_INVLPG = va;
    ++mmu_gen;
    ++mmu_moves;
    if (!r->canout) ++mmu_moved;
    mmu_fput(f);
    return 1;
}

// No other CPU is on the light path, nor comes onto it, until mmu_unstill: it
// frees and allocates without the kernel lock, so moving a page there could be
// the page it clears for a malloc, or a region its free is taking. 0 if that
// cannot be had: not on the light path itself, nor without the kernel lock. And
// a CPU on the light path may be waiting for the kernel lock this one has
// (a slab for a region's record), so the wait is bounded, and the caller goes
// without.
enum { STILL_SPINS = 400000 };
static int mmu_still() {
    int k, n;
    if (cpu_self->light || !sched_has_bkl()) return 0;
    if (smp_ncpu > 1) __c4_fadd((int)&mmu_moving, 1);
    else ++mmu_moving;
    if (mmu_moving > 1) return 1;
    k = 0;
    while (k < smp_ncpu) {
        n = 0;
        while (sched_lightcpu[k] && n < STILL_SPINS) ++n;
        if (sched_lightcpu[k]) {
            if (smp_ncpu > 1) __c4_fadd((int)&mmu_moving, 0 - 1);
            else --mmu_moving;
            return 0;
        }
        ++k;
    }
    return 1;
}

static void mmu_unstill() {
    if (smp_ncpu > 1) __c4_fadd((int)&mmu_moving, 0 - 1);
    else --mmu_moving;
}

// Can every page in block C move? Never the pages from KEEP.
static int mmu_movable(struct fchunk *c, int keep) {
    struct urgn *r;
    int *e;
    int k, va, ok;
    ok = 1;
    k = 0;
    while (ok && k < c->npages) {
        if (!(c->bits[k >> 5] & (1 << (k & 31)))) {
            va = mmu_fva[(c->base >> 12) + k];
            r = mmu_frgn((c->base >> 12) + k);
            ok = mmu_canmove(r) && !(va >= keep && va < keep + SWAP_AHEAD * MMU_PAGE) &&
                (e = mmu_home(r, va)) && (*e & PTE_P) && !(*e & PTE_PIN);
        }
        ++k;
    }
    return ok;
}

// Every page of block C moved (mmu_move, OUT as it has it), or as many
// as would go; the block is freed with its last frame
static void mmu_empty(struct fchunk *c, int out) {
    struct urgn *r;
    int k, va, n;
    k = 0;
    while (k < c->npages) {
        // nothing of the block is read after its last frame
        va = (c->bits[k >> 5] & (1 << (k & 31))) ? 0 : mmu_fva[(c->base >> 12) + k];
        n = c->nused;
        if (va && (r = mmu_frgn((c->base >> 12) + k)) && !mmu_move(r, va, c, out)) return;
        if (va && n == 1) return;
        ++k;
    }
}

// A frame block freed whole (the clock's choice is no use when the heap
// needs one run of memory), its pages moved to free frames of other
// blocks, or put out where there are none: of the blocks whose pages can
// all go, the one with the fewest in use; 0 if there is none. Never the
// pages from KEEP.
static int mmu_freeblock(int keep) {
    struct fchunk *c, *best;
    best = 0;
    c = mmu_fcall;
    while (c) {
        if (c->nused && c->tried != mmu_round && (!best || c->nused < best->nused)) {
            if (mmu_movable(c, keep)) best = c;
            else c->tried = mmu_round;
        }
        c = c->anext;
    }
    if (!best) return 0;
    best->tried = mmu_round;
    mmu_empty(best, 1);
    return 1;
}

// ---- compaction ----
//
// A block of single frames goes back to the heap only with its last frame,
// and a page coming back from swap takes whichever frame is free: once a
// crowd of programs has gone, what is left -- the shells', the desktop's --
// is a few pages to a block, across dozens of blocks, with the heap's free
// memory in pieces between them (the desktop after innerbench -Tln 40 in
// 32 MB: 60 blocks, 7 MB, 4 MB of it in use, and nothing free more than
// 1.1 MB in one run). So when a task is done (task_destroy), the emptiest
// block of single frames whose pages the others have free frames for has
// them copied there (mmu_move, no swap), and goes back to the heap; then
// the next, while one fits. Each block so freed is one fewer, and its
// memory is the heap's top again, where blocks of frames come from.
//
// And what is left moves up. A block made when the heap was full is wherever
// there was room, and the last one left has no other to go into: after four
// programs of 16 MB, a block of the shell's pages, 9 MB up, kept free memory in
// two pieces for as long as the shell ran. With room above it, a block just big
// enough is taken there and the pages copied: nothing else can tell, a user
// address being all a program has of them.
enum { COMPACT_MAX = 64, RAISE_MAX = 4 };     // blocks freed, and raised, at a time, at most

// The region of code, or the stack, that block C is, every page of it in its place,
// and free to move as one: 0 if it is anything else
static struct urgn *mmu_wholeof(struct fchunk *c) {
    struct urgn *r;
    int *e;
    int k, va;
    r = mmu_frgn(c->base >> 12);
    if (!r || r->kind != UR_BLOCK || !MMU_WHOLE(r) || r->shared || !r->dir || !r->owner || !TF_PAGEOK(r->owner) ||
        r->peer[0] || r->peer[1] || r->base != c->base || r->npages != c->npages || c->nused != c->npages || mmu_forked(r)) return 0;
    k = 0;
    while (k < r->npages) {
        // (a stack's guard: named, not mapped)
        e = mmu_home(r, r->va + k * MMU_PAGE);
        if (!e || (*e & PTE_PIN) || !((*e & PTE_P) || (r->guard && !k && !(*e & PTE_SWAP))) || (*e & ~(MMU_PAGE - 1)) != r->base + k * MMU_PAGE) return 0;
        ++k;
    }
    return r;
}

// Code or a stack in block C moved whole to a block higher in the heap: 0 if there
// is none
static int mmu_wholeup(struct urgn *r, struct fchunk *c) {
    int raw, np;
    np = r->npages;
    if (!(raw = mmu_mhigh(np * MMU_PAGE + MMU_PAGE - 1))) return 0;
    if (raw <= c->raw) { free((char *)raw); return 0; }
    if (!mmu_rerun(r, raw)) return 0;
    mmu_moves = mmu_moves + np;
    mmu_moved = mmu_moved + np;
    return 1;
}

// The block lowest in the heap whose pages can all move has them moved to a new
// one above it, of single frames, whatever it was; if it is code, whole: 0 if none can
static int mmu_raise() {
    struct fchunk *c, *low, *nb;
    struct urgn *r;
    int raw, np;
    low = 0;
    c = mmu_fcall;
    while (c) {
        if (c->nused && c->tried != mmu_round && (!low || c->raw < low->raw)) {
            if (mmu_movable(c, 0) || mmu_wholeof(c)) low = c;
            else c->tried = mmu_round;
        }
        c = c->anext;
    }
    if (!low) return 0;
    low->tried = mmu_round;
    if ((r = mmu_wholeof(low))) return mmu_wholeup(r, low);
    np = (low->nused + FC_SMALL - 1) / FC_SMALL * FC_SMALL;
    if (np > low->npages) np = low->npages;
    if (!(raw = mmu_mhigh(np * MMU_PAGE + MMU_PAGE - 1))) return 0;
    if (raw <= low->raw) { free((char *)raw); return 0; }
    if (!(nb = (struct fchunk *)mmu_cnew(raw, (raw + MMU_PAGE - 1) & ~(MMU_PAGE - 1), np, 0))) { free((char *)raw); return 0; }
    nb->pool = 1;
    mmu_poolbytes = mmu_poolbytes + np * MMU_PAGE + MMU_PAGE - 1;
    mmu_empty(low, 0);
    return 1;
}

static void mmu_compact() {
    struct fchunk *c, *best;
    int spare, n, was, k;
    if (!mmu_uoff || !mmu_fcall || !mmu_still()) return;
    ++mmu_round;
    n = 0;
    was = mmu_moved;
    while (n < COMPACT_MAX) {
        spare = 0;
        c = mmu_fcall;
        while (c) { if (c->pool) spare = spare + c->npages - c->nused; c = c->anext; }
        best = 0;
        c = mmu_fcall;
        while (c) {
            if (c->pool && c->nused && c->tried != mmu_round && c->nused <= spare - (c->npages - c->nused) &&
                (!best || c->nused < best->nused)) {
                if (mmu_movable(c, 0)) best = c;
                else c->tried = mmu_round;
            }
            c = c->anext;
        }
        if (!best) break;
        best->tried = mmu_round;
        k = mmu_moves;
        mmu_empty(best, 0);
        if (mmu_moves == k) break;
        ++n;
    }
    if (n) klog("mmu: %d blocks of frames given back to the heap, their pages moved to others\n", n);
    n = 0;
    while (n < RAISE_MAX && mmu_raise()) ++n;
    mmu_unstill();
    if (n) klog("mmu: %d blocks moved up the heap, %d pages of images, stacks and small blocks among them\n", n, mmu_moved - was);
}

// ---- load control ----
//
// Swap lets a task have more memory than there is, and every task that:
// forty c4m's in 32 MB, a few MB each, ran, their pages going out and
// coming back as they took turns. Fifty did not: each one's pages were out
// before its turn came round again, every turn went on bringing them back,
// and nothing finished -- 446,000 pages in and out in six minutes of the
// machine's time, the CPUs taking turns at the kernel lock to do it. So
// when bringing pages back is most of what the machine does, a task is
// held: it is not run (sched_mine), its pages go out as the clock finds
// them unused, and the others have the memory. Measured over each LOAD_MS
// of the machine's clock, the cycles spent bringing pages back
// (mmu_bringin) against those the busiest CPU ran (sched_busiest): more than
// half, and one more is held; less than an eighth, and one is let go. Not
// against what the clock says a CPU has: on threads, in the browser, a CPU that
// says 400 MHz runs a fraction of it, so paging that took all it had looked
// like a twentieth, nothing was held, and fifty c4m's never finished. Held for HOLD_MS, a task is let
// go anyway, and if paging is still too much, another is held in its place
// -- the one that has run longest since it was last held: so the held
// take turns, and none waits for good. A task done lets one go.
// Which is held: a user task ready to run, while one other at least is;
// never one with a window on the display (a GUI ring: the desktop, a
// game), a favoured one (nice), or one with a signal to take.
enum { HOLD_MS = 30000 };

void mmu_letgo(struct task *t) {
    if (!t->held) return;
    t->held = 0;
    TF_CLR(t, TF_HELD);
    sched_wake = 1;
    t->letgo = __time();
    --mmu_nheld;
    klog("mmu: task %d (%s) let go, %d held\n", t->id, t->name, mmu_nheld);
}

// The task held longest, 0 if none is
static struct task *mmu_oldest() {
    struct task *t, *o;
    o = 0;
    t = task_head;
    while (t && mmu_nheld) {
        if (t->held && (!o || t->held - o->held < 0)) o = t;
        t = t->next;
    }
    return o;
}

void mmu_balance() {
    struct task *t, *v;
    int now, dt, hi, lo, n, busy;
    now = __time();
    dt = now - mmu_lwin;
    mmu_lwin = now;
    mmu_nofnew = 0;
    busy = sched_busiest();
    // (a window of the machine idle, or the first: calm)
    hi = dt <= 4 * MMU_LOAD_MS && mmu_pgcyc > busy / 2;
    lo = dt > 4 * MMU_LOAD_MS || mmu_pgcyc < busy / 8;
    mmu_pgcyc = 0;
    // the one held longest, if paging is light or it has been held long enough
    if ((v = mmu_oldest()) && (lo || now - v->held >= HOLD_MS)) mmu_letgo(v);
    if (!hi) return;
    // one more held: of those that may be, the one let go longest ago
    n = 0;
    v = 0;
    t = task_head;
    while (t) {
        if (TF_HOLDOK(t)) {
            ++n;
            if (!v || t->letgo - v->letgo < 0) v = t;
        }
        t = t->next;
    }
    if (!v || n < 2) return;
    v->held = now ? now : 1;
    TF_SET(v, TF_HELD);
    ++mmu_nheld;
    klog("mmu: paging is most of what the machine does: task %d (%s) held, %d held\n", v->id, v->name, mmu_nheld);
}

// A task done (task_destroy): its memory is free -- a block of frames
// whose pages fit in the others' is emptied into them (mmu_compact) -- and
// one held is let go. (Under the kernel lock, preemption masked: a kernel
// task reaps too -- init -- and a page must not be used while it moves.)
void mmu_gone() {
    struct task *o;
    mmu_tidying = 1;
    if (!mmu_on) return;
    sched_lock();
    mmu_compact();
    if ((o = mmu_oldest())) mmu_letgo(o);
    sched_unlock();
}

// A heap block of N bytes, putting out frame blocks whole to make room
// while there are any that can go (a block's memory is the heap's again
// once all its frames are free): 0 if even then there is none. Never the
// pages from KEEP.
static int mmu_reclaim(int n, int keep, int high) {
    int raw;
    if (!mmu_swapok || !mmu_still()) return 0;
    ++mmu_round;
    while (!(raw = high ? mmu_mhigh(n) : (int)malloc(n))) {
        if (!mmu_freeblock(keep)) break;
    }
    mmu_unstill();
    return raw;
}

// A heap block for NP pages, dropping files' cached bytes (vfs.c) and then
// putting pages out to make room; and whether memory is short now
// (mmu_short: allocation takes the kernel lock, where swap may run). A
// cached file is the cheaper to give up: its bytes are on the host
// already, where a page put out is written.
//
// From the heap's top, as blocks of frames are (mmu_fnew): the bottom is the
// kernel's, whose memory cannot move. Taken from the bottom, these were below
// whatever the kernel took while they lived: a slab it needed for the fortieth
// program went above them all, 23 MB up, and stayed there when they had gone.
int mmu_mhigh(int n) {
    int raw;
    if (mmu_swapok) mmu_sop(SWAP_HIGH, 1, 0);
    raw = (int)malloc(n);
    if (mmu_swapok) mmu_sop(SWAP_HIGH, 0, 0);
    return raw;
}

static int mmu_raw(int np) {
    int raw, used, size;
    while (!(raw = mmu_mhigh(np * MMU_PAGE + MMU_PAGE - 1)) && vfs_reclaim(np * MMU_PAGE + MMU_PAGE - 1)) ;
    if (!raw && !(raw = mmu_reclaim(np * MMU_PAGE + MMU_PAGE - 1, 0, 1))) return 0;
    if (mmu_swapok) {
        used = *(int *)C4IX_HEAP_USED;
        size = *(int *)C4IX_HEAP_END - *(int *)C4IX_HEAP_BASE;
        mmu_short = used > size / 8 * 7;
    }
    return raw;
}

// The kernel's own memory, N bytes in one run, when there is no such run
// left: pages put out to make it (mmu_reclaim). What a big buffer needs
// -- a program's image as the loader reads it, a file's bytes -- in a
// heap that user memory has cut up; files' cached bytes go first (vfs.c).
// Without swap, or on SMP's light path (no kernel lock), malloc as it is.
char *mmu_kalloc(int n) {
    char *p;
    int q;
    if ((p = (char *)malloc(n)) || !mmu_on || n <= 0) return p;
    while (!(p = (char *)malloc(n)) && vfs_reclaim(n)) ;
    if (p) return p;
    q = mmu_quiet;
    mmu_quiet = 1;
    p = (char *)mmu_reclaim(n, 0, 0);
    mmu_runlog();
    mmu_quiet = q;
    return p;
}

// N bytes the kernel keeps for good (a slab), when the room between its memory
// and programs' is gone. Its memory cannot move and programs' can: a block of
// frames lower than where the heap would put it is emptied, its pages moved or
// put out, and the heap asked again, up to a few times. The lowest such block
// each time; one that holds a page that cannot go is passed over. Without the
// light path standing aside (mmu_still), or without swap: wherever the heap has
// room. With no room at all, cached files go first and then as many blocks as it
// takes, not a few: images and stacks may move but not go out, so with no free
// frame the lowest blocks can empty to no effect while one of pages further up
// would do, and a slab not had is a program told it has no memory.
enum { KLOW_TRIES = 4 };
char *mmu_klow(int n) {
    struct fchunk *c, *best;
    struct urgn *r;
    int p, q, k, was;
    p = (int)malloc(n);
    if (!mmu_uoff || !mmu_swapok || !mmu_still()) return (char *)p;
    while (!p && vfs_reclaim(n)) p = (int)malloc(n);
    ++mmu_round;
    k = 0;
    while (k < KLOW_TRIES || !p) {
        best = 0;
        c = mmu_fcall;
        while (c) {
            if (c->nused && c->tried != mmu_round && (!p || c->raw < p) && (!best || c->raw < best->raw)) {
                if (mmu_movable(c, 0) || mmu_wholeof(c)) best = c;
                else c->tried = mmu_round;
            }
            c = c->anext;
        }
        if (!best) break;
        best->tried = mmu_round;
        if ((r = mmu_wholeof(best))) mmu_wholeup(r, best);
        else {
            was = mmu_quiet;
            mmu_quiet = 1;
            mmu_empty(best, 1);
            mmu_runlog();
            mmu_quiet = was;
        }
        q = (int)malloc(n);
        if (q && (!p || q < p)) {
            if (p) free((char *)p);
            p = q;
        } else if (q) free((char *)q);
        ++k;
    }
    mmu_unstill();
    if (k) klog("mmu: %d blocks emptied for the kernel's %d bytes, now at 0x%08x\n", k, n, p);
    return (char *)p;
}

// R's pages made one run of memory, for a device that wants one (its
// access faults otherwise: arena.dma, docs/c4ix-mmu.md 11): a heap block of
// R's size (frame blocks freed to make it if need be), each page copied or
// brought into its place, at the same user addresses. 0 if R is one run
// already, every page in -- the device's fault is another -- or there is no
// such block.
static int mmu_contig(struct urgn *r) {
    int *e;
    int k, raw, f, run;
    // nor one lent to another space, or any of whose pages a device holds
    // (PTE_PIN): their maps and addresses would be left on the old frames
    if (!mmu_uoff || r->kind != UR_BLOCK || !r->heap || r->shared || !r->dir || r->peer[0] || r->peer[1] || mmu_forked(r)) return 0;
    run = 1;
    f = 0;
    k = 0;
    while (k < r->npages) {
        e = mmu_home(r, r->va + k * MMU_PAGE);
        if (e && (*e & PTE_PIN)) return 0;
        run = run && e && (*e & PTE_P) && (!k || (*e & ~(MMU_PAGE - 1)) == f + MMU_PAGE);
        if (e && (*e & PTE_P)) f = *e & ~(MMU_PAGE - 1);
        ++k;
    }
    if (run || !(raw = mmu_raw(r->npages))) return 0;
    if (!mmu_rerun(r, raw)) return 0;
    klog("mmu: task %d (%s): its %d KB at 0x%08x made one run of memory, for a device\n",
        r->owner->id, r->owner->name, r->npages * 4, r->va);
    return 1;
}

// R's pages copied or brought in, in order, to the heap block RAW, whose frames are
// its now, at the same user addresses: one run of memory, wherever they were.
// 0, and RAW given back, if it could not be done.
static int mmu_rerun(struct urgn *r, int raw) {
    int *u;
    int k, va, base, f, s;
    // not a map's: its pages not made yet are its file's, not zeros, and its
    // holes are none of its task's (mmap.c)
    if (r->map || !r->dir || r->dir == mmu_dir) { free((char *)raw); return 0; }
    // a table of its space for every page first (its home: a page never
    // touched may have none yet)
    k = 0;
    while (k < r->npages) {
        if (!mmu_pte(r->dir, r->va + k * MMU_PAGE, 1)) { free((char *)raw); return 0; }
        ++k;
    }
    base = (raw + MMU_PAGE - 1) & ~(MMU_PAGE - 1);
    if (!mmu_cnew(raw, base, r->npages, 1)) { free((char *)raw); return 0; }
    // out of its space while it moves: no CPU stores to the old frames after
    // (its entries still naming its frames, and slots: mmu_home)
    k = 0;
    while (k < r->npages) {
        if ((u = MMU_PTE0(r->dir, r->va + k * MMU_PAGE)) && (*u & PTE_P)) { *u = *u & ~PTE_P; *(int *)MMU_INVLPG = r->va + k * MMU_PAGE; }
        ++k;
    }
    if (smp_ncpu > 1) __c4_fadd((int)&mmu_mapgen, 1);
    else ++mmu_mapgen;
    // (a CPU that would not answer: the new block back, and the pages mapped
    // again where they are)
    if (!mmu_shootdown((int)r->dir)) {
        k = 0;
        while (k < r->npages) {
            if ((u = MMU_PTE0(r->dir, r->va + k * MMU_PAGE)) && !(r->guard && !k) && MMU_EFRAME(u)) *u = *u | PTE_P;
            mmu_fput(base + k * MMU_PAGE);
            ++k;
        }
        return 0;
    }
    k = 0;
    while (k < r->npages) {
        va = r->va + k * MMU_PAGE;
        u = MMU_PTE0(r->dir, va);
        if ((*u & PTE_SWAP) && !(*u & PTE_P)) {
            s = *u >> 12 & 0xfffff;
            mmu_sop(SWAP_IN, s, base + k * MMU_PAGE);
            mmu_sput(s);
            --r->swapped;
        } else if ((f = *u & ~(MMU_PAGE - 1))) {
            memcpy((char *)(base + k * MMU_PAGE), (char *)f, MMU_PAGE);
            mmu_fput(f);
        } else memset((char *)(base + k * MMU_PAGE), 0, MMU_PAGE);
        mmu_fva[(base >> 12) + k] = va;
        mmu_fvs[(base >> 12) + k] = (int)r->vs;
        // (a stack's guard page stays out of its space, named)
        *u = r->guard && !k ? base : (base + k * MMU_PAGE) | r->flags;
        *(int *)MMU_INVLPG = va;
        ++k;
    }
    klock_take(mmu_ulock);
    r->lazy = 0;
    r->raw = raw;
    r->base = base;
    mmu_setpg(r, base, r->npages, r);
    klock_drop(mmu_ulock);
    ++mmu_gen;
    return 1;
}

// The record of a region has been copied from FROM to TO (sl4b_tidy): everything
// that names it. That is all of it: its owner's list, its slab list and chunk, the two
// maps, and the logs'. mmu.c's own, kept so that this stays true: the kernel holds
// a region by its address otherwise, not by its record, between one trap and the next.
int mmu_rmove(char *from, char *to) {
    struct urgn *o, *n;
    struct urgn **pp;
    struct task *t;
    int *w;
    int k, i;
    o = (struct urgn *)from;
    n = (struct urgn *)to;
    if ((t = o->owner)) {
        pp = (struct urgn **)&t->urgns;
        while (*pp && *pp != o) pp = &(*pp)->next;
        if (*pp) *pp = n;
        if (t->uchunk == (int)o) t->uchunk = (int)n;
        if (o->kind == UR_SLAB) {
            k = 0;
            while ((16 << k) < o->size) ++k;
            pp = (struct urgn **)&t->uslab[k];
            while (*pp && *pp != o) pp = &(*pp)->snext;
            if (*pp) *pp = n;
        }
    }
    if (mmu_uoff) {
        k = (o->va - mmu_uoff) >> 12;
        i = 0;
        while (i < o->npages) {
            if ((w = MMU_VW(o->vs, k + i)) && *w == (int)o) *w = (int)n;
            ++i;
        }
    }
    if (!o->lazy && o->base) {
        k = o->base >> 12;
        i = 0;
        while (i < o->npages) {
            if (mmu_pg[k + i] == (int)o) mmu_pg[k + i] = (int)n;
            ++i;
        }
    }
    if (mmu_lastin == o) mmu_lastin = n;
    if (mmu_runr == o) mmu_runr = n;
    return 1;
}

// ---- tidying the kernel's own memory ----
//
// Now and then, once a task has gone: at the start of a trap, with the kernel lock,
// the light path off it, before anything is in hand. Not while a kernel task is
// between two instructions: init, loading a program, has a region's record in a
// local. sched_trap asks; the slabs, then the tables of the spaces that are left.
int mmu_tidying, mmu_tidywhen;

// The lowest page on the list of free table pages: 0 if none
static int mmu_tlow() {
    int p, low;
    low = 0;
    p = mmu_freepage;
    while (p) {
        if (!low || p < low) low = p;
        p = *(int *)p;
    }
    return low;
}

// A table is named by one entry of one directory, and nothing keeps its address
// but a walk under way: the CPUs running its space answer before its old page goes
// (the shootdown), and from then on they walk the new one. So a table left in a
// block of its own in the middle of the heap, from when the heap was full, can go
// lower, and the block back to the heap with the last of them. mmu_zdir's tables
// are never in such a block (mmu_kfill).
static void mmu_tables_tidy() {
    struct task *t;
    int *d, *s;
    int *pp;
    int va, p, q, e, raw, nofill;
    if (!mmu_tc || !mmu_uoff) return;
    nofill = 0;
    t = task_head;
    while (t) {
        if (t->privs == PRIV_USER && !t->vfparent && (d = (int *)t->mmdir)) {
            // (each table its directory -- or mid table, with three levels -- names)
            va = mmu_uoff;
            while ((va = mmu_nexttbl(d, va, &s))) {
                if (mmu_tc[(p = *s & ~(MMU_PAGE - 1)) >> 12]) {
                    q = mmu_tlow();
                    // nothing lower free: a block, if the heap has one lower down
                    if ((!q || q >= p) && !nofill) {
                        if ((raw = (int)malloc(MMU_CHUNK * MMU_PAGE)) && raw < p) {
                            mmu_pages_add(raw, MMU_CHUNK);
                            q = mmu_tlow();
                        } else {
                            if (raw) free((char *)raw);
                            nofill = 1;
                        }
                    }
                    if (q && q < p && mmu_tc[q >> 12] != mmu_tc[p >> 12]) {
                        klock_take(mmu_ulock);
                        pp = &mmu_freepage;
                        while (*pp != q) pp = (int *)*pp;
                        *pp = *(int *)q;
                        --((struct tchunk *)mmu_tc[q >> 12])->nfree;
                        klock_drop(mmu_ulock);
                        memcpy((char *)q, (char *)p, MMU_PAGE);
                        e = *s;
                        *s = q | (e & (MMU_PAGE - 1));
                        klock_take(mmu_ulock);
                        if (mmu_shootdown((int)d)) mmu_page_free(p);
                        else { *s = e; mmu_page_free(q); }
                        klock_drop(mmu_ulock);
                    }
                }
                va = va + MMU_TSPAN;
            }
        }
        t = t->next;
    }
}

void mmu_tidy() {
    struct task *t;
    mmu_tidywhen = __time();
    t = task_head;
    while (t) {
        if (t->privs != PRIV_USER && !t->cpuidle && (t->state == TS_READY || t->state == TS_RUNNING)) return;
        t = t->next;
    }
    if (!mmu_still()) return;
    mmu_tidying = sl4b_tidy();
    if (mmu_on) mmu_tables_tidy();
    mmu_unstill();
}

// R's pages pinned, in their home (PTE_PIN, as a device's use does):
// swap leaves them where they are
static void mmu_pin(struct urgn *r) {
    int *h;
    int k;
    k = 0;
    while (k < r->npages) {
        if ((h = mmu_home(r, r->va + k * MMU_PAGE)) && (*h & PTE_P)) *h = *h | PTE_PIN;
        ++k;
    }
}

// ---- the TLB's shootdown ----
//
// A CPU running a space keeps translations of it in its TLB, which a page
// leaving the space would leave behind: before the page's frame is anyone
// else's, every other CPU running the space forgets them. It is asked
// (mmu_shoot) and sent an IPI, which arrives as a trap whatever its mask,
// and the trap's first thing, before it waits for the kernel lock this
// CPU holds, is the flush and the answer (mmu_trap_in). A CPU anywhere but
// user mode is not waited for: it flushes on its way back (mmu_trap_out).
// The flags change by compare-and-swap, a fence, so that each CPU sees the
// other's word in the order it was written.
enum { SHOOT_SPINS = 4000000 };

static void mmu_set(int *p, int v) {
    int o, r;
    o = *p;
    while ((r = __c4_cas((int)p, o, v)) != o) o = r;
}

// What mmu_trap_in, mmu_trap_out and mmu_trap_nested do when this CPU is
// asked to forget its translations (macros, c4ix.h). An IPI inside a
// handler, before it says so or after (sched_trap), does only this, which
// says nothing of where this CPU is.
int mmu_trap_flush() {
    *(int *)MMU_FLUSH = 1;
    mmu_set(&mmu_shoot[cpu_self->id], 0);
    return 0;
}

// Every other CPU with space D loaded has forgotten its translations of
// it, or will before it next runs user mode: 0 if one did not answer
static int mmu_shootdown(int d) {
    int k, me, spins, ok;
    if (smp_ncpu < 2) return 1;
    me = cpu_self->id;
    ok = 1;
    k = 0;
    while (k < smp_ncpu) {
        if (k != me && mmu_loaded[k] == d) {
            mmu_set(&mmu_shoot[k], 1);
            if (mmu_inkernel[k]) ++mmu_shootlater;
            else {
                __c4_ipi(k);
                ++mmu_shootdowns;
                spins = 0;
                while (mmu_shoot[k] && !mmu_inkernel[k] && spins < SHOOT_SPINS) ++spins;
                if (mmu_shoot[k] && !mmu_inkernel[k]) ok = 0;
            }
        }
        ++k;
    }
    return ok;
}

// /proc/meminfo's numbers (vfs.c): the heap's bytes in blocks of single
// frames; swap's slots, those free, and pages put out and brought back
// since boot; the biggest block the heap could hand out now, where the
// host says (libjs: SWAP_CMD 6), else -1; and every block of frames,
// single frames' and regions' own: their bytes, how many, the bytes of
// frames in use in them, and the bytes of blocks less than an eighth in
// use -- a block goes back to the heap only with its last frame, so a
// few pages can keep megabytes
void mmu_counts(int *c) {
    struct fchunk *k;
    c[0] = mmu_poolbytes;
    c[1] = mmu_swapslots;
    c[2] = mmu_sfree;
    c[3] = mmu_swapouts;
    c[4] = mmu_swapins;
    c[5] = host_has(C4IX_I_C4MJS) ? mmu_sop(SWAP_LARGEST, 0, 0) : 0 - 1;
    c[6] = 0; c[7] = 0; c[8] = 0; c[9] = 0;
    c[10] = mmu_nheld;
    c[11] = mmu_moves;
    klock_take(mmu_flock);
    k = mmu_fcall;
    while (k) {
        c[6] = c[6] + k->npages * MMU_PAGE;
        c[7] = c[7] + 1;
        c[8] = c[8] + k->nused * MMU_PAGE;
        if (k->nused * 8 < k->npages) c[9] = c[9] + k->npages * MMU_PAGE;
        k = k->anext;
    }
    klock_drop(mmu_flock);
}

// The longest run of VS's free pages from LO to TOP. A block of tops,
// a top, a mid or a leaf not made is that many pages free, and a mid's
// pages none or all handed out are passed at once: a 64-bit space's
// 512 GB, mostly never used, is a few dozen looks (under mmu_ulock)
static int mmu_vrun(struct vspace *vs) {
    int *s, *t, *m, *l;
    int i, e, run, best;
    i = vs->lo; run = 0; best = 0;
    while (i < vs->top) {
        e = 0; l = 0;
        if (!(s = (int *)vs->vroot[i >> MMU_VSSH])) e = ((i >> MMU_VSSH) + 1) << MMU_VSSH;
        else if (!(t = (int *)s[(i >> MMU_VTSH) & (MMU_VSUP - 1)])) e = ((i >> MMU_VTSH) + 1) << MMU_VTSH;
        else if (!(m = (int *)t[(i >> MMU_VMSH) & (MMU_VTOP - 1)]) || !*m) e = ((i >> MMU_VMSH) + 1) << MMU_VMSH;
        else if (*m == MMU_VMPAGES) {
            if (run > best) best = run;
            run = 0;
            i = ((i >> MMU_VMSH) + 1) << MMU_VMSH;
            continue;
        } else if (!(l = (int *)m[1 + ((i >> MMU_VLSH) & (MMU_VMID - 1))])) e = ((i >> MMU_VLSH) + 1) << MMU_VLSH;
        if (e) {
            if (e > vs->top) e = vs->top;
            run = run + e - i;
            i = e;
            continue;
        }
        if (l[i & (MMU_VLEAF - 1)]) { if (run > best) best = run; run = 0; } else ++run;
        ++i;
    }
    return run > best ? run : best;
}

// /proc/meminfo's space and spacerun (vfs.c): the KB of addresses the
// calling task's space has left to hand out, and of the longest run of
// them, into *RUN: what the biggest block it could still map is. A
// program sizing its memory by what is free (cc's c4sc -C) can ask for
// more than its addresses hold: a 32-bit C4IX of 512 MB has 384 MB of
// them past the zone (plan-procspace P4). -1 without a window.
int mmu_room(int *run) {
    struct task *t;
    struct vspace *vs;
    int n;
    *run = 0 - 1;
    if (!mmu_on || !mmu_uoff) return 0 - 1;
    t = sched_current();
    vs = t && (t = mmu_root(t)) && t->privs == PRIV_USER ? MMU_VS(t) : &mmu_win;
    klock_take(mmu_ulock);
    n = vs->top - vs->lo - vs->used;
    *run = mmu_vrun(vs) * (MMU_PAGE / 1024);
    klock_drop(mmu_ulock);
    return n < 0 ? 0 : n * (MMU_PAGE / 1024);
}

// ---- fork ----
//
// SYS_FORK (sched_fork): every region of P's copied for its child C, at the
// same user addresses, and mapped in C's space alone: into a block of its
// own, one run of memory as a device wants it, where the heap has one, else
// a frame a page. Each copy is in C's books and named in C's space alone,
// as every region of a task's is (plan-procspace P4): kernel mode follows
// C's pointers into C's copy through C's own space (UDIR), and swap, the
// movers and the frees go by its home there like any other region's. A
// region and its copies count how many of them there are (urgn.fk): while
// there are more than one their pages neither go out nor move (mmu_forked).
//
// Everything is copied now, code too: a C4KE program may write its own
// (mmu_fault), and C4DOS's do. A page of P's never touched (PTE_ZERO)
// stays so in P, and is a page of zeros in C; a page out on swap comes in
// first. P's pages stay where they are while they are copied (TF_NOPAGE).

// A copy's frames back (given up by mmu_copy): its block's (BASE), or those
// its space's entries at VA name; the entries emptied
static void mmu_copyfree(int *d, int va, int np, int base) {
    int *u;
    int k, f;
    k = 0;
    while (k < np) {
        f = base ? base + k * MMU_PAGE : 0;
        if ((u = MMU_PTE0(d, va + k * MMU_PAGE))) {
            if (!base) f = MMU_EFRAME(u);
            // (a copy-on-write copy's slot for a page never touched)
            if (!base && !(*u & PTE_P) && (*u & PTE_SWAP)) mmu_sput(*u >> 12 & 0xfffff);
            *u = 0;
        }
        // (and a frame it shared: one holder fewer, mmu_fputv)
        if (f) mmu_fputv(f, 0);
        ++k;
    }
}

// May R's copy be copy-on-write (mmu_cowcopy), not a copy now (mmu_copy)? A
// block's: a heap's, an image's data, its arguments, code -- but not a
// stack's (one run, its guard), a map's, a chunk's (its slabs' frames),
// nor one a device has pinned or another task borrows, nor a C4KE program's
// code, which it may write (mmu_fault)
static int mmu_cowok(struct urgn *r) {
    int *e;
    int k;
    if (!mmu_fref || r->kind != UR_BLOCK || r->map || r->guard || r->shared || r->peer[0] || r->peer[1]) return 0;
    if ((r->code || (r->flags & PTE_X)) && r->owner && r->owner->ckabi) return 0;
    k = 0;
    while (k < r->npages) {
        if ((e = mmu_home(r, r->va + k * MMU_PAGE)) && (*e & PTE_P) && ((*e & PTE_PIN) || ((r->flags & PTE_X) && (*e & PTE_W)))) return 0;
        ++k;
    }
    return 1;
}

// R's copy for C, whose space is D, copy-on-write: R's frames, each counted
// one holder more and mapped in both spaces read-only (PTE_COW where R may
// write it); a page never touched a slot of C's own (zeros, PTE_ZERO), or a
// frame of zeros where swap has none; a page its space names but has not
// mapped (moving), a copy now. 0 if there is not the memory. P's other CPUs
// forget the write access (mmu_fork)
static struct urgn *mmu_cowcopy(struct urgn *r, struct task *c, int *d) {
    struct urgn *n;
    int *e, *u;
    int k, va, f, fl, s, ok;
    if (!(n = (struct urgn *)sl4b_alloc(mmu_rcache))) return 0;
    if (!r->fk && (r->fk = (int *)malloc(sizeof(int)))) *r->fk = 1;
    if (!r->fk) { sl4b_free(mmu_rcache, (char *)n); return 0; }
    memcpy((char *)n, (char *)r, sizeof(struct urgn));
    n->vs = MMU_VS(c);
    n->raw = 0;
    n->base = 0;
    n->lazy = 1;
    n->owner = c;
    n->dir = d;
    n->shared = 0;
    n->swapped = 0;
    n->peer[0] = 0;
    n->peer[1] = 0;
    n->pva[0] = 0;
    n->pva[1] = 0;
    n->next = 0;
    n->snext = 0;
    ok = 1;
    k = 0;
    while (k < r->npages) {
        va = r->va + k * MMU_PAGE;
        // a page of P's out on swap in first
        e = mmu_home(r, va);
        if (e && !(*e & PTE_P) && (*e & PTE_SWAP) && !(*e & PTE_ZERO)) {
            if (!mmu_pagein(r, va, va, 1)) { ok = 0; break; }
            e = mmu_home(r, va);
        }
        if (!(u = mmu_pte(d, va, 1))) { ok = 0; break; }
        if (e && !(*e & PTE_P) && (*e & PTE_SWAP)) {
            // never touched: zeros for C too
            if ((s = mmu_salloc()) >= 0) { *u = (s << 12) | PTE_SWAP | PTE_ZERO; ++n->swapped; }
            else if ((f = mmu_fget(n->vs, va, va, 1))) { memset((char *)f, 0, MMU_PAGE); *u = f | r->flags; }
            else { ok = 0; break; }
        } else if (e && (f = MMU_EFRAME(e)) && !(*e & PTE_P)) {
            // named, not mapped (on its way elsewhere): a copy of its own
            if (!(s = mmu_fget(n->vs, va, va, 1))) { ok = 0; break; }
            memcpy((char *)s, (char *)f, MMU_PAGE);
            *u = s;
        } else if (e && (f = MMU_EFRAME(e))) {
            klock_take(mmu_flock);
            ++mmu_fref[f >> 12];
            klock_drop(mmu_flock);
            fl = *e & (MMU_PAGE - 1) & ~(PTE_A | PTE_D | PTE_PIN);
            if (fl & (PTE_W | PTE_COW)) {
                fl = (fl & ~PTE_W) | PTE_COW;
                *e = (*e & ~PTE_W) | PTE_COW;
                *(int *)MMU_INVLPG = va;
            }
            *u = f | fl;
        }
        ++k;
    }
    // into C's books, one more of them
    if (ok) {
        klock_take(mmu_ulock);
        if (!mmu_vput(n->vs, r->va, r->npages, (int)n)) ok = 0;
        else {
            ++*n->fk;
            n->vs = 0;
            mmu_vsto(n, MMU_VS(c));
        }
        klock_drop(mmu_ulock);
    }
    if (!ok) {
        mmu_copyfree(d, r->va, r->npages, 0);
        sl4b_free(mmu_rcache, (char *)n);
        return 0;
    }
    MMU_RCAN(n);
    return n;
}

// R's copy for C, whose space is D: 0 if there is not the memory
static struct urgn *mmu_copy(struct urgn *r, struct task *c, int *d) {
    struct urgn *n;
    int *e, *u;
    int k, va, raw, base, f, fl, ok, guard, whole, hole;
    if (!(n = (struct urgn *)sl4b_alloc(mmu_rcache))) return 0;
    // (the count of it and its copies, made with the first)
    if (!r->fk && (r->fk = (int *)malloc(sizeof(int)))) *r->fk = 1;
    if (!r->fk) { sl4b_free(mmu_rcache, (char *)n); return 0; }
    // one run, if the heap has it as it is (no file's cached bytes dropped,
    // nothing put out for it: mmu_raw's way); else a frame a page. But code and
    // stacks are one run or nothing (MMU_WHOLE): room is made for it, and with
    // none to be made the fork fails. In frames from here and there, the child
    // was killed at the first opcode that was the last word of its page
    // (MMU_FK_SPLIT: test-ssh's first login, 2026-12-17).
    base = 0;
    whole = MMU_WHOLE(r) && r->npages > 1;
    // (a map's: a frame a page, so that a hole has none, and one made in it
    // later is named by its entry: mmu_mapin)
    if (!r->map && !(raw = mmu_mhigh(r->npages * MMU_PAGE + MMU_PAGE - 1)) && whole) raw = mmu_raw(r->npages);
    else if (r->map) raw = 0;
    if (raw) {
        base = (raw + MMU_PAGE - 1) & ~(MMU_PAGE - 1);
        if (!mmu_cnew(raw, base, r->npages, 1)) { free((char *)raw); raw = 0; base = 0; }
    }
    if (!raw && whole) { sl4b_free(mmu_rcache, (char *)n); return 0; }
    memcpy((char *)n, (char *)r, sizeof(struct urgn));
    n->vs = MMU_VS(c);
    n->raw = raw;
    n->base = base;
    n->lazy = !raw;
    n->owner = c;
    n->dir = d;
    n->shared = 0;
    n->swapped = 0;
    n->peer[0] = 0;
    n->peer[1] = 0;
    n->pva[0] = 0;
    n->pva[1] = 0;
    n->next = 0;
    n->snext = 0;
    if (raw) mmu_fvaset(base, n->vs, r->va, r->npages);
    ok = 1;
    k = 0;
    while (k < r->npages) {
        va = r->va + k * MMU_PAGE;
        guard = r->guard && !k;
        // a page of P's out on swap in first (one never touched is zeros)
        e = mmu_home(r, va);
        if (e && !(*e & PTE_P) && (*e & PTE_SWAP) && !(*e & PTE_ZERO)) {
            if (!mmu_pagein(r, va, va, 1)) { ok = 0; break; }
            e = mmu_home(r, va);
        }
        // a map's hole: nothing in the child either
        hole = r->map && mm_pgflags(r->owner, va) < 0;
        f = raw ? base + k * MMU_PAGE : guard || hole ? 0 : mmu_fget(n->vs, va, va, 1);
        if (!f && !guard && !hole) { ok = 0; break; }
        if (!(u = mmu_pte(d, va, 1))) {
            if (!raw && f) mmu_fput(f);
            ok = 0;
            break;
        }
        // (P's frame, mapped or named: a map's PROT_NONE page has one)
        e = mmu_home(r, va);
        if (f && e && !guard && MMU_EFRAME(e)) memcpy((char *)f, (char *)MMU_EFRAME(e), MMU_PAGE);
        else if (f) memset((char *)f, 0, MMU_PAGE);
        // mapped as P has it (a C4KE program's code page it made writable
        // stays so); a stack's guard, its frame named and not mapped, and a
        // map's PROT_NONE page so too
        if (guard || hole) *u = f;
        else {
            fl = e && (*e & PTE_P) ? (*e & (MMU_PAGE - 1) & ~(PTE_A | PTE_D | PTE_PIN)) : r->map ? mmu_mapfl(r, va) : r->flags;
            *u = fl ? f | fl : f;
        }
        ++k;
    }
    // into C's books, one more of them
    if (ok) {
        klock_take(mmu_ulock);
        if (!mmu_vput(n->vs, r->va, r->npages, (int)n)) ok = 0;
        else {
            ++*n->fk;
            n->vs = 0;
            mmu_vsto(n, MMU_VS(c));
        }
        klock_drop(mmu_ulock);
    }
    if (!ok) {
        mmu_copyfree(d, r->va, r->npages, base);
        sl4b_free(mmu_rcache, (char *)n);
        return 0;
    }
    klock_take(mmu_ulock);
    if (raw) mmu_setpg(n, base, r->npages, n);
    klock_drop(mmu_ulock);
    MMU_RCAN(n);
    return n;
}

// C's copy of P's slab S, made after the chunks: its frame, C's copy of the
// page; in C's books where its chunk's copy is
static struct urgn *mmu_slabcopy(struct urgn *s, struct task *c, int *d) {
    struct urgn *n;
    int *e;
    if (!(n = (struct urgn *)sl4b_alloc(mmu_rcache))) return 0;
    if (!s->fk && (s->fk = (int *)malloc(sizeof(int)))) *s->fk = 1;
    if (!s->fk) { sl4b_free(mmu_rcache, (char *)n); return 0; }
    memcpy((char *)n, (char *)s, sizeof(struct urgn));
    n->owner = c;
    n->vs = MMU_VS(c);
    n->next = 0;
    n->snext = 0;
    n->base = (e = MMU_PTE0(d, s->va)) && (*e & PTE_P) ? *e & ~(MMU_PAGE - 1) : 0;
    klock_take(mmu_ulock);
    ++*n->fk;
    mmu_setvpg(n->vs, n->va, 1, (int)n);
    klock_drop(mmu_ulock);
    return n;
}

// C's region at VA: its slab there (SLAB), or what is not one
static struct urgn *mmu_copyat(struct task *c, int va, int slab) {
    struct urgn *r;
    r = (struct urgn *)c->urgns;
    while (r && !(r->va == va && (r->kind == UR_SLAB) == slab)) r = r->next;
    return r;
}

int mmu_fork(struct task *p, struct task *c) {
    struct urgn *r, *n, *x, **tail, **st;
    int *d, *pd, *tb, *ts;
    int k, i, hi, va, nopage, ok, whole;
    if (!mmu_on || !mmu_uoff) return 0;
    p = mmu_root(p);
    if (!(d = mmu_dir_out(c)) || d == mmu_dir || !(pd = (int *)p->mmdir) || MMU_VS(c) == &mmu_win) return 0;
    // (its space ends where P's does: a 32-bit program's at 2 GB)
    MMU_VS(c)->top = MMU_VS(p)->top;
    // (a region of P's that is not in its books -- there was no memory for
    // them when it was given -- has no copy to be told from it: no fork)
    r = (struct urgn *)p->urgns;
    while (r) { if (r->kind != UR_SLAB && r->vs == &mmu_win) return 0; r = r->next; }
    // the shared libraries' code: in C's space as it is in P's (the slot
    // pages come with the space, mmu_dir_of). It is the zone's: the tables
    // of the zone's addresses alone
    hi = mmu_uoff;
    while ((hi = mmu_nexttbl(pd, hi, &ts)) && MMU_INZONE(hi)) {
        tb = (int *)(*ts & ~(MMU_PAGE - 1));
        i = 0;
        while (i < MMU_PTES) {
            va = hi + i * MMU_PAGE;
            if ((tb[i] & PTE_P) && (x = MMU_VRGN(&mmu_win, va)) && x->shared &&
                !mmu_map(d, va, tb[i] & ~(MMU_PAGE - 1), MMU_PAGE, tb[i] & (PTE_P | PTE_U | PTE_X))) return 0;
            ++i;
        }
        hi = hi + MMU_TSPAN;
    }
    nopage = p->tflags & TF_NOPAGE;
    TF_SET(p, TF_NOPAGE);
    ok = 1;
    // the regions, then the slabs cut from their chunks, in P's order; but
    // first those that must be one run (mmu_copy), while there is one: the
    // rest takes frames from anywhere, and could take them from it
    tail = (struct urgn **)&c->urgns;
    whole = 1;
    r = (struct urgn *)p->urgns;
    while (ok && (r || whole)) {
        if (!r) { whole = 0; r = (struct urgn *)p->urgns; continue; }
        if (r->kind != UR_SLAB && !r->shared && (MMU_WHOLE(r) && r->npages > 1) == whole) {
            if (!(n = mmu_cowok(r) ? mmu_cowcopy(r, c, d) : mmu_copy(r, c, d))) ok = 0;
            else {
                klock_take(mmu_ulock);
                *tail = n;
                tail = &n->next;
                if (p->uchunk == (int)r) c->uchunk = (int)n;
                klock_drop(mmu_ulock);
            }
        }
        r = r->next;
    }
    r = (struct urgn *)p->urgns;
    while (ok && r) {
        if (r->kind == UR_SLAB) {
            if (!(n = mmu_slabcopy(r, c, d))) ok = 0;
            else {
                klock_take(mmu_ulock);
                *tail = n;
                tail = &n->next;
                klock_drop(mmu_ulock);
            }
        }
        r = r->next;
    }
    // each size's slabs, in P's order
    k = 0;
    while (ok && k < UR_CLASSES) {
        st = (struct urgn **)&c->uslab[k];
        r = (struct urgn *)p->uslab[k];
        while (r) {
            if ((n = mmu_copyat(c, r->va, 1))) { *st = n; st = &n->snext; }
            r = r->snext;
        }
        ++k;
    }
    // P's pages a copy-on-write copy shares are read-only now: its other CPUs
    // (its threads) forget that they could write them
    if (smp_ncpu > 1) {
        __c4_fadd((int)&mmu_mapgen, 1);
        mmu_shootdown((int)pd);
    }
    if (!nopage) TF_CLR(p, TF_NOPAGE);
    return ok;
}
