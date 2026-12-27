# C4IX's metrics: c4exporter

`/bin/c4exporter` serves a C4IX machine's numbers to Prometheus, the way
node_exporter serves a Linux machine's: `GET /metrics` on **TCP port 9110**,
in Prometheus's text format (version 0.0.4). Grafana's "C4 Machines"
dashboard is built on it (c4sk `deploy/monitoring`).

The source is `src/c4ix/user/c4exporter.c`. The kernel's side is four files
in `/proc` (below). `make test-c4exporter` checks both
(`src/c4pc/tests/test-c4exporter.sh`).

## Turning it on

It is off until it is turned on, on every machine, as `sshd` is: a fresh
boot of any image serves nothing.

    c4exporter on [-p PORT]   serve now and at every boot
    c4exporter off            stop, and not at boot
    c4exporter                whether it is on, and running
    c4exporter -1             the metrics once, on standard output

`on` puts `c4exporter -d` (with `-p PORT` if it is not 9110) in the boot
script, `/etc/rc`, starts the server, and saves the change with `sync`.
`/etc/rc` is the same script that `sshd on` writes its line into (docs/c4ix-ssh.md, S3).
Each program adds or removes only its own line. `-d` starts a copy in
the background and writes its task id to `/var/run/c4exporter.pid` (`/var/run` is root's, 0755,
and never kept by `persist`). `-f`
serves in the foreground. Started by root, the server is `nobody` once it has its port
(plan-nonroot NR1): everything it reads is anyone's.

Anyone who can reach the port can read the numbers. Nothing in them is
secret, but they show what the machine is and what it is doing. Serve
them only on a network you trust.

### Reaching it

- **A machine on the LAN** (c4pc bridged, a Hyper-V or VirtualBox guest with
  a bridged NIC): `http://ADDRESS:9110/metrics`.
- **A machine inside the hypervisor's NAT network:** forward a port from VM 0,
  for example `vm forward tcp 9110 ID:9110` for machine ID (docs/c4pc-network.md).
- **c4pc-host:** its card's cable reaches the host's network as
  docs/c4pc-network.md describes. `make test-c4exporter` does it with QEMU's user
  network, forwarding `127.0.0.1:PORT` to `10.4.0.2:9110`.

A Prometheus scrape job:

    - job_name: c4ix
      static_configs:
        - targets: ['192.168.1.210:9110']
          labels: { machine: pi }

## The metrics

The names are node_exporter's wherever the number means the same thing.
That way, node_exporter's dashboard queries work unchanged:
`1 - rate(node_cpu_seconds_total{mode="idle"}[5m])`,
`node_memory_MemAvailable_bytes / node_memory_MemTotal_bytes`, and so on.
Names start with `c4ix_` where C4IX's number differs from Linux's, or where
Linux has none.

| Metric | Labels | What |
|---|---|---|
| `node_uname_info` | sysname, release, version, machine, nodename, domainname | `C4IX`, `1`, the kernel image's id, `c4m32` or `c4m64`, the hostname |
| `c4ix_kernel_info` | release, bits, image_kb, image_id, flags | `/proc/version`, and the processors' flags from `/proc/cpuinfo` (`hrt signals float fpu protected smp mmu lm disks`; `lm`: the PC's processor has long mode) |
| `node_time_seconds` | | the machine's clock (none where it has no date) |
| `node_boot_time_seconds` | | when it booted: the clock minus the uptime |
| `c4ix_uptime_seconds` | | seconds since the kernel started |
| `node_cpu_seconds_total` | cpu, mode | user, system and idle seconds per CPU (below) |
| `c4ix_cpu_cycles_total` | cpu, mode | the same, in cycles, as the kernel counts them |
| `c4ix_cpu_nap_seconds_total` | cpu | the part of idle when the CPU napped or parked |
| `c4ix_cpu_cycles_per_second` | | the CPUs' rate (`cpms` x 1000): measured at boot, then learned as they run |
| `node_load1`, `node_load5`, `node_load15` | | the load averages (`/proc/loadavg`) |
| `node_procs_running` | | tasks running or ready |
| `c4ix_tasks` | state | running, sleeping, waiting, blocked, vfork, zombie |
| `node_forks_total` | | tasks made since boot |
| `node_context_switches_total` | | context switches since boot |
| `node_memory_MemTotal_bytes` | | the heap |
| `node_memory_MemFree_bytes` | | the heap not in use |
| `node_memory_MemAvailable_bytes` | | free, plus the cache of the host's files, which is dropped when memory is wanted |
| `node_memory_Cached_bytes` | | that cache |
| `c4ix_memory_used_bytes` | | the heap in use, the cache among it |
| `c4ix_memory_files_bytes` | | files in memory not yet saved: written since the last sync, and `/tmp`'s |
| `c4ix_memory_largest_free_bytes` | | the biggest free block |
| `c4ix_memory_frames_bytes` | | under the MMU, the heap's blocks of single pages |
| `node_memory_SwapTotal_bytes`, `node_memory_SwapFree_bytes` | | swap (0 where there is none) |
| `node_vmstat_pswpin`, `node_vmstat_pswpout` | | pages swapped in and out since boot (untyped, as node_exporter has them) |
| `c4ix_swap_held_tasks` | | tasks load control is holding while the machine pages |
| `node_filesystem_size_bytes`, `_free_bytes`, `_avail_bytes`, `_readonly` | device, mountpoint, fstype | `/` in memory (`ram`, `ramfs`: the heap) unless a disk is mounted there, then each disk mounted (`hd0p1`, `ext2`). For avail, ext2's reserved blocks are not subtracted |
| `node_disk_reads_completed_total`, `node_disk_read_bytes_total`, `node_disk_writes_completed_total`, `node_disk_written_bytes_total` | device | each disk's commands and bytes since boot (`/proc/diskstats`) |
| `node_network_up`, `node_network_info`, `node_network_mtu_bytes` | device (+ address, operstate, ip, netmask, gateway) | `net0`, the card, and `lo` |
| `node_network_receive_bytes_total`, `_packets_total`, `node_network_transmit_bytes_total`, `_packets_total` | device | net0's bytes and packets; lo's packets |
| `node_network_receive_drop_total`, `node_network_receive_errs_total`, `c4ix_network_receive_noport_total` | device | net0's dropped and malformed packets, and those for a port nothing listened on |
| `node_netstat_Tcp_OutSegs`, `node_netstat_Tcp_OutRsts` | | TCP segments and resets sent (untyped, as node_exporter has them) |
| `c4ix_tcp_timeouts_total` | | TCP retransmission timeouts |
| `node_netstat_Tcp_CurrEstab` | | TCP connections established now |
| `c4ix_tcp_sockets` | state | listen, established, other |
| `c4ix_sockets` | | sockets open |
| `c4ix_exporter_scrapes_total`, `c4ix_exporter_scrape_duration_seconds` | | c4exporter's own |

### CPU time

The kernel counts cycles, not time (docs/c4ix-cpu.md). Between one trap
and the next, a task runs its own code. From a trap's start to its end, the
kernel runs on that task's behalf. Each CPU's cycles fall into three counts:

- **user:** its tasks' own cycles;
- **system:** the kernel's cycles on their behalf;
- **idle:** its idle task's cycles.

A CPU also records the milliseconds it napped or parked, while its counter
stood still. c4exporter turns cycles into seconds with the rate the kernel
measured (`cpms`, cycles per millisecond): at boot, then again from what
busy CPUs ran (docs/internals.md, the boot's step 3). When the rate changes
(by 1/16 or more, so not often: the first time a CPU is busy for two
seconds, and when the host runs the machine at another speed), the seconds
change with it, and a counter that falls looks like a reset to Prometheus.
Idle seconds also include the naps. So a CPU's three modes add up to the
time that passed, as closely as `cpms` was measured.
`make test-c4exporter` checks this to within a factor of
1.6. Queries that divide by the sum of all modes, as most CPU-usage panels
do, are exact either way. Where `cpms` was never measured, only
`c4ix_cpu_cycles_total` is given.

### Counters past 2^31

The network card's counts are words in the kernel. On a 32-bit machine,
c4exporter reads them as unsigned, so they wrap at 4 GiB. Prometheus's
`rate()` treats the wrap as a counter reset. The disks' sectors and the
CPUs' cycles are 64-bit.

## The kernel's files

The four files below, added for c4exporter, are made each time they are
read from their start, as `/proc/meminfo` is (vfs.c, `vfs_proc`):

- **`/proc/stat`** (sched.c, `sched_stat_text`): a line per CPU,
  `cpuN USER SYSTEM IDLE NAP`, holding cycles since boot and the ms it napped.
  Then these lines:
  - `cpms N`
  - `ctxt N` (context switches)
  - `tasks N`
  - the tasks by state: `running`, `sleeping`, `waiting`, `blocked`, `vfork`, `zombie`
  - `created N` (tasks made since boot)

  The system part is new. Each CPU's busy cycles (`struct cpustat`'s
  `cbusy`) are now split as they are charged, `acct_cpu`'s third argument
  being the trap's share.
- **`/proc/loadavg`**: Linux's form, `0.12 0.05 0.01 1/23 45`. It is computed
  as Linux computes it. Every 5 s, the tasks that could run are folded into
  three averages with Linux's constants, in 11-bit fixed point (sched.c,
  `sched_loadcalc`, from `sched_tick`). Those tasks are the ones running or
  ready, not counting the idle tasks. The machine may nap through several
  5 s intervals, with no tick to fold them. They are folded in when it
  wakes, with the count it has then.
- **`/proc/diskstats`**: a disk a line, `hd0 READS SECTORS WRITES SECTORS`, the
  commands since boot (blk.c, `blk_stat_text`). A command is counted once it
  is done. A command that does not wait (c4pc's DMA) is counted when it starts.
- **`/proc/version`**: `name value` lines:
  - `sysname C4IX`
  - `release 1`
  - `bits 32`
  - `image KB ID`
  - `calls N`: one past its last system call (docs/c4ix-packages.md, "The kernel")

  `ID` is the kernel's code, as the host loaded it, folded into 32 bits
  (FNV-1a over its words). It is computed at the first read. The same
  kernel on the same host always gives the same id, so the id tells
  apart the builds that machines run. It is 0 where the host does not say
  where the image is.

## For btop: a task's command line and start, /proc/net/dev, statvfs

btop (ports/btop, B2 of the btop plan) shows each process's command line,
how long it has run, and its threads, and Linux programs read the network's
counts from `/proc/net/dev`. The kernel keeps what they need:

- **A task's command line.** When a task is spawned (`ck_argv_copy`) or
  execs (`sys_execve`), the kernel keeps its arguments joined by spaces, at
  most 255 bytes (task.c, `task_set_cmdline`). `SYS_TASKARGS` (282) reads
  one: `(id, buf, len)` copies task ID's line, or its name when it has none
  (the kernel's tasks, a vfork child before it execs), and gives its length,
  or -1 for no such task. `SYS_TOP` is now 283.
- **When a task was made, and its thread group.** `SYS_CPUSTAT`'s records
  (`struct cpustat_task`, cpustat.h) have two more words: `start`, the
  machine's ms when the task was made, and `tgid`, a thread's leader's id
  (its own id for any other task). top, ps and System Monitor read the
  records through cpustat.h and are rebuilt with it.
- **`/proc/net/dev`**, in Linux's form: two header lines, `lo` with its
  packets, and with a card `net0`: bytes, packets, malformed (errs) and
  dropped in, bytes and packets out; Linux's other columns are 0. The counts
  are kernel words, printed unsigned, so they wrap at 4 GiB on a 32-bit
  machine as c4exporter's do (net.c, `net_dev_text`).
- **libc:** `statvfs` (sys/statvfs.h) gives a disk's counts from
  `SYS_STATFS`; `/` in memory, which is on no disk, gives -1 and ENOSYS.
  `fstatvfs` has no path to ask with and does the same. `getloadavg` reads
  `/proc/loadavg`. printf prints a 64-bit machine's whole word for `%ld`,
  `%lld`, `%lu`, `%llu`, `%lx` and `%lo` (c4lc's `unsigned int` is 32 bits
  at both word sizes, which had cut them to their low 32 bits).
  scanf stores `%lld` and `%llu` whole at 32 bits, and every integer
  conversion as the 64-bit machine's word at 64 bits; it had kept 32 bits
  of them too.
- **`/proc/meminfo` where the host says nothing of its heap.** Its `heap`,
  `used` and `free` lines come from words libjs gives (`C4IX_I_C4MJS`);
  plain c4m gives none, and reading them there brought c4m down (`cat
  /proc/meminfo`). There the file leaves those three lines out (vfs.c, `vfs_proc`).
