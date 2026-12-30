# vmtop: the whole c4pc in one btop

`vmtop` is btop run in VM 0, the control C4IX on c4pc's hypervisor
(docs/c4pc-hypervisor.md). It shows c4pc's processors, memory, disks, network
and router, every machine and its state, and the tasks of the machine you
choose: VM 0's own, or a guest's. The plan, with the reasons for each choice,
is helios ~/gate/plans/plan-vmtop.md.

This file is the contract between its three parts, written before them:
- the **guest kernel** (C4IX's sched.c) writes a *task record* of its tasks;
- the **hypervisor** (hv.c, libjs's hv.js) keeps each guest's last record in
  that guest's own slot and gives it to VM 0 behind a *header* of its own;
- **vmtop** (ports/btop, `btop_collect_hv.c`) and `vm tasks` read them.

Status: the format was fixed here 2026-12-27, before the code; the call is in
c4pc's hv.c and libjs's hv.js (V1, 2026-12-30); the guest kernel's reporter and
vmtop are steps V2-V5 of the plan.

## The call: C_TASKS (52)

(The plan said 49; c4pc took 49-51 for C4DOS's home drive, HOME, HOMEGET and
HOMEGEN, before V1, so the call is 52.)

One number with two meanings, chosen by who asks, as C_BOOTDEV has. Calls go
by one-store records (c4ix/include/hvcall.h).

**A guest's** (any machine but VM 0). The machine is the one whose CPU wrote
CMD, never one it names:

| A0 | A1 | does | answer |
|---|---|---|---|
| -- | 0 | asks whether VM 0 wants its tasks | 1: VM 0 asked within the last 5 s and the last put is at least 1 s old; 0 otherwise |
| the record's address | its length, 64 to 24576 | copies the record into its own slot, cleaned (below) | 1: VM 0 still wants them (asked within the last 5 s), 0 not; -1 for a bad record, a length out of range, or a put within 250 ms of the last (the old record kept) |

A guest's TASKS leaves RES as it was, as MYNAME and SETHOST do: they are its
kernel's, and may come between a task's own command and its read of RES. Its
kernel calls by records anyway.

**VM 0's.** A0 the machine's id (1..COUNT-1), A1 a buffer in VM 0's memory,
A2 its length (at least 32). A running guest is marked wanted for 5 s and,
if it was not wanted already, woken from a nap (wanted, its kernel is putting
them); then the hypervisor's header and the guest's last record are
written to the buffer, as much as fits. The answer is the bytes written (32
when there is no record yet), or -1 for a bad id or buffer. Asking for VM 0
(id 0) is -1: vmtop reads VM 0's own tasks with SYS_CPUSTAT.

A guest's call never copies any slot out, its own included. The slot is
dropped when its machine stops or is deleted, and kept while it is paused.

## Byte order and sizes

Every number is little-endian, at the offset given, whatever the machine's
word: a 32-bit and a 64-bit C4IX write the same bytes. `u32`/`i32` are four
bytes, `u64` eight. The writers store byte by byte (c4lc's `int` is eight
bytes at 64 bits), and the readers read so too; nobody overlays a struct.

## The hypervisor's header (32 bytes, in front of what VM 0 reads)

| at | size | field |
|---|---|---|
| 0 | 4 | magic `HVT1` |
| 4 | u32 | this header's length: 32 |
| 8 | u32 | the machine's state, as C_STATE answers (1 made, 2 running, 3 halted, 4 paused) |
| 12 | u32 | its word's bits, 32 or 64, as the hypervisor runs it (not as the guest says) |
| 16 | u64 | the hypervisor's ms when the record was put; 0: none yet |
| 24 | u64 | the hypervisor's ms now |

The record's age is `now - put`. These three numbers are the hypervisor's
own, so a paused or hung guest cannot make old tasks look new. vmtop says
"as of N s ago" when the age is over 3 s, in red past 5 s.

## The task record (the guest's, after the header)

A 64-byte head, then `ntasks` task entries of `entry` bytes each.

| at | size | field |
|---|---|---|
| 0 | 4 | magic `TSK1` |
| 4 | u16 | the head's length: 64 |
| 6 | u16 | `entry`, each task entry's length: 128 |
| 8 | u32 | `ntasks`, the entries that follow (at most 128) |
| 12 | u32 | the tasks there are in all (more than `ntasks` past 128) |
| 16 | u32 | the guest's ms when it was taken (its clock, since its boot) |
| 20 | u32 | ms its idle loop has napped, since boot |
| 24 | u32 | its CPUs |
| 28 | u32 | its cycles in a ms (cpms), 0 if not measured |
| 32 | u32 | its heap, KB |
| 36 | u32 | its heap in use, KB |
| 40 | u64 | cycles of tasks already reaped, user |
| 48 | u64 | ... kernel |
| 56 | i32 | its idle task's id (each CPU's idle task has the name `idle`) |
| 60 | u32 | 0 (kept for later; readers ignore it) |

A reader takes `head` and `entry` from the record, not from this table, so a
later version may grow either; it reads the fields it knows and skips the rest.

Each task entry:

| at | size | field |
|---|---|---|
| 0 | i32 | id |
| 4 | i32 | parent's id, 0 for none |
| 8 | i32 | thread group: a thread's leader's id, its own id otherwise |
| 12 | 1 | state: one letter, as /proc/N/status's State (R, S, D, Z; T kept for later) |
| 13 | 3 | 0 |
| 16 | i32 | real user id |
| 20 | i32 | nice |
| 24 | i32 | the CPU running it, -1 if none |
| 28 | u32 | memory it holds, KB (image, stack, library data, allocations) |
| 32 | u32 | the guest's ms when it was made |
| 36 | u32 | its syscalls |
| 40 | u64 | user cycles |
| 48 | u64 | kernel cycles (its syscalls and switches) |
| 56 | 16 | its name, NUL-padded |
| 72 | 56 | the start of its command line (arguments separated by one space), NUL-padded |

CPU% is the reader's: two records differenced, a task's user + kernel cycles
over the CPUs' cycles in the time between (cpms x ms x CPUs), as btop and top
work it out for VM 0.

## What the hypervisor checks and cleans

So that nothing downstream has to trust a guest's bytes:
- the magic, and `head` >= 64, `entry` >= 128, `ntasks` <= 128 and
  `head + ntasks x entry` <= the length put: otherwise the put is -1;
- in every entry, the name and the command line: up to its first NUL each
  byte below 32 or above 126 becomes `?`; every byte after that NUL is 0, and
  the last byte of each is 0;
- the state letter: one of R S D T Z, else `?`; the three bytes after it 0.

Only the head and the entries are kept (`head + ntasks x entry` bytes); VM 0
reads them as they were cleaned.

A guest can still misstate its own tasks: they are its kernel's word. It
cannot touch another machine's slot, or read any.

## Users

A guest's tasks carry user ids. VM 0 has not got the guest's /etc/passwd, so
vmtop shows `root` for 0 and the number otherwise (the plan's decision 3).
