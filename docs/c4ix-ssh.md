# Remote login to C4IX: SSH

The aim is encrypted remote login into C4IX machines, from PuTTY or OpenSSH, with Dropbear as the
server. This document tracks that work. The reviewed plan, with its decisions, is helios
`~/gate/plans/plan-ssh.md` (2026-12-09). In short:
- **The server:** Dropbear, built by c4lc as a C4IX program, beside Busybox and never replacing
  C4IX's own tools.
- **The algorithms:** post-quantum hybrid key exchange (ML-KEM-768 or sntrup761, each with X25519;
  S8), curve25519 for clients without them, ed25519 host keys, chacha20-poly1305 and aes-ctr with
  hmac-sha2. Nothing older.
- **Every login is root:** C4IX's kernel keeps user ids since U1 ([c4ix-users.md](c4ix-users.md)) but
  checks nothing with them yet, and Dropbear logs in as root only until U6. Treat an SSH login like
  root on a router.

| step | what | state |
|---|---|---|
| **S0** | probe: Dropbear 2026.94 built by c4lc, its crypto checked and timed under C4IX | done, below; `dropbearkey -t`'s stop fixed (2026-12-10) |
| **S1** | pseudo-terminals: `/dev/ptmx` and `/dev/pts/N`, a line discipline in the kernel, termios, the size and `SIGWINCH`, sessions, the hang-up | done, below |
| **S2** | password logins: `dropbear -F -E`, a shell on a pty or a command, its status back | done, below |
| **S3** | keys and `sshd on`: each machine its own host key, made when turned on; `/etc/rc`; root's keys in `/root/.ssh`; keys only | done, below |
| **S4** | reaching the machines: `vm ssh` from VM 0, a guest inside (NAT) and a bridged one, VM 0 itself, dbclient; the first PuTTY try | done, below |
| **S5** | accelerators: each crypto primitive handed to the host, natively and on the page, the same set as TLS's; a login in under a second | done, below |
| **S6** | scp and forwarding: scp both ways, C4IX's own scp, `ssh -L` and `-R` (remote forwards on loopback alone), `no-port-forwarding` keys | done, below |
| **S7** | sftp: OpenSSH's `sftp-server` as Dropbear's `sftp` subsystem, for WinSCP and psftp | done, below |
| **S8** | post-quantum key exchange: mlkem768x25519-sha256 and sntrup761x25519-sha512 on, after two c4lc fixes; OpenSSH 10 connects without its warning | done, below |
| J | job control: `fg`, `bg`, Ctrl+Z, a session keeper | later |

## S0: the probe

### The source

Dropbear 2026.94, `third_party/dropbear`:
- **Checked:** the tarball's signature by Matt Johnston's key
  (`F734 7EF2 EE2E 07A2 6762 8CA9 4493 1494 F29C 6773`), and its SHA-256,
  `e098034a843699200c8c977a991fff73159735bf795d5f72ef672c41a6b1ae81`, which `tools/db-vendor.sh`
  checks again each time it runs.
- **Taken from it:** only what a host build of the same configuration used, as Busybox's
  vendoring does (`docs/busybox-port.md` 6). The units are the ones make compiled; the
  libtomcrypt and libtommath members are the ones the link pulled in; the headers are the ones
  `gcc -MM` finds for each. That is 133 units (54 of them crypto), 79 headers and 2.6 MB of the
  13 MB tree. `FILES` lists them.
- **This tree's own:** `config.h` (configure's answers for C4IX's libc, by hand), `localoptions.h`
  (below), `c4ix/` (the test programs) and `patches/`.

| patch | why |
|---|---|
| `0001-sntrup761-no-vla` | sntrup761's `Encode`, `Decode` and `Hash_prefix` use variable-length arrays, which c4lc does not have: each gets its largest size |
| `0002-ltc-ulong32-c4` | libtomcrypt picks `ulong32` by platform macros, and c4lc defines none of them, so it became `unsigned long`: 64 bits wide on c4's 64-bit word, where Poly1305's carries and masks went wrong. `unsigned int` is 32 bits at both of c4's word sizes |
| `0003-c4ix-sshd` | S2's server changes (below): it says it needs the MMU, no non-multiuser kernel check, and `MAX_AUTH_TRIES` tries exactly |
| `0009-c4ix-pty-dup` | a pty session's channel writes the master through a `dup` of it, as OpenSSH's sshd does: with one descriptor both ways, the close of the write side at the client's EOF, or once the command had ended, closed the read side too, and the pty's last output was lost (S2's "Its end", below) |

### The configuration (`localoptions.h`)

- **Kept:** curve25519-sha256; ed25519 keys; chacha20-poly1305@openssh.com, aes128-ctr and
  aes256-ctr; hmac-sha2-256 and -512; passwords and keys; local and remote forwarding.
- **Left out:** RSA, DSS, ECDSA, the DH groups, SHA-1, CBC, GCM, 3DES; X11, agent forwarding,
  FIDO keys, PAM, zlib, utmp. (sftp came in S7, below.)
- **The post-quantum hybrids** were off here; S8 turned them on, after fixing c4lc (S8, below).
- **`DROPBEAR_SVR_MULTIUSER 0`:** every login is root, so Dropbear logs in only as the user it runs
  as, and has no privileges to drop.
- **2 unauthenticated clients, 3 tries:** a 2 s password check makes a cheap denial of service.
- **libtomcrypt:** `LTC_NO_ASM`; little-endian, with the word size from c4lc's `__c4_word__`.
- **Random numbers** come from `getrandom` and the time from `clock_gettime` (TLS0,
  `docs/c4ix-tls.md`).

### The build

`tools/db-build.sh BITS LIBC OUTDIR OBJDIR`, after `tools/bb-build.sh`:
- **BITS 32:** c4sc-host32 and c4rlink32. **BITS 64:** c4sc-host and c4rlink.
- **What it writes:** `c4ix-dropbearmulti.c4r` (dropbear, dbclient, dropbearkey and scp in one
  program), `c4ix-dbkat.c4r` and `c4ix-dbbench.c4r`.
- **Flags:** every unit `-O -conforming -fno-builtin`, by its path in the repository.
- **Self-tests:** the crypto units are compiled a second time with `LTC_TEST` for dbkat, since
  Dropbear's libtomcrypt configuration leaves the self-tests out.
- **`DB_CFLAGS`** adds flags, such as `-D DEBUG_TRACE=1` for Dropbear's `-v` traces.

| | 32 bits | 64 bits | gcc (x86-64, `-Os`) |
|---|---|---|---|
| dropbearmulti | 822 KB | 1.51 MB | 280 KB |

Since S3 the images ship it, as `/bin/dropbearmulti` with its names (S3, below).

### What passes (`make test-dropbear`)

C4IX boots on c4pc-host (32-bit) and c4pc-host64w (64-bit), at 200 MHz with the MMU, with the
three programs laid over the tree's disk.

**dbkat** (`third_party/dropbear/c4ix/dbkat.c`): 38 known answers, all passing at both word sizes.
- **Vectors:** RFC 7748's X25519 (5.2 and 6.1); RFC 8032's Ed25519 tests 1-3 (public key, sign,
  verify, a changed signature refused); RFC 4231's HMAC-SHA-256 and -512 (4.2, 4.3, 4.7); RFC
  7539's Poly1305.
- **libtomcrypt's self-tests:** AES, SHA-256, SHA-512, ChaCha20, Poly1305, CTR mode, HMAC.
- **chacha20-poly1305@openssh.com** has no published vector. A packet sealed under a fixed key
  must have gcc's digest, open again, and a changed packet must be refused.
- **Checked twice:** the vectors were checked against Python's `cryptography` and `hmac` before
  they went in, and the whole output must be `dbkat.txt`, gcc's run of the same program, line for
  line.

**dropbearkey:** `dbkat -k` writes RFC 8032 test 1's key in Dropbear's own format. The real
`dropbearkey -y` reads it and prints its public line and fingerprint. The line must be the RFC's
key, and ssh-keygen must give the same SHA-256 fingerprint for it (`SHA256:bbXpuKG6…bU8`). Both
hold at both word sizes.

Keys that Dropbear itself made under C4IX check out the same way. The steps of
`signkey_generate`, run one at a time by a test program, made two Ed25519 keys, one with the MMU
and one without. `dropbearkey -y` printed fingerprints that ssh-keygen agreed with:
`SHA256:Z80GTteJ…+mg` and `SHA256:PMJokbpp…Sp8`.

### `dropbearkey -t` stopped the machine (fixed 2026-12-10)

`dropbearkey -t ed25519 -f K` printed "Generating 256 bit ed25519 key", and then the whole machine
stopped: the shell never ran another command, at both word sizes, with the MMU and without.
S0's traces put it in the Ed25519 scalar multiply. That was stdio: the trace lines still in
dropbearkey's buffer were never written, so they ended early.

**What it was:** a kernel bug in the VFS, not Dropbear's. `vn_release` (vfs.c) frees a vnode at
its last close unless its type is one that lives in the tree: RAM files, directories, `/proc`'s
files, the console. `/dev/null` (`VN_NULL`, since M7 B2) and `/dev/urandom` and `/dev/random`
(`VN_RANDOM`, since TLS0) were not on that list. Their vnodes went back to the slab while `/dev`
still listed them. Dropbear reads `/dev/urandom` and closes it as it seeds, then makes the key
and saves it:
1. It writes `K.tmpPID`.
2. It calls `link()` to make `K`.
3. It opens and `fsync`s `/tmp`.
4. It unlinks `K.tmpPID`.

The link's new entry took the freed slot. That put it at the head of `/tmp`'s list while it was
also in `/dev`'s, and `/tmp`'s list then led back to itself. The unlink's walk of `/tmp`
(`vfs_child`) went round that circle forever, in the kernel, with the cycle interrupt off.

**How it was found:** the program was not stuck at all. A libjs run with JS-side counters on
c4m.js's `trap` showed the cycle interrupt every 50,000 cycles, switching between dropbearkey and
boot's background unpack (`c4ix-persist`). That went on for 13 s of machine time, as long as the
key takes at 32 bits with the unpack beside it. Then came dropbearkey's last system calls
(`SYS_LINK`, then `SYS_UNLINK` 225), after which there were no traps at all. Every sample from
then on was in `vfs_child`. A walk of the vnode tree from `rootdir` found the circle in `/tmp`,
and the same vnode, named `K`, after `random` in `/dev`. Running it third in a session most likely "worked"
because other programs had taken the freed slot first. That left `/dev` broken too, but not in a
circle.

**The fix:** `vn_release` keeps any vnode that has a directory (`parent`), whatever its type. Only
the anonymous ones go: pipes, sockets, host descriptors, a pty's master. Those come from
`vn_alloc`, whose slab zeroes them, so `parent` is 0.

**Tests:**
- **randtest** (test-c4pc, test-libjs) closes `/dev/urandom`, `/dev/random` and `/dev/null`,
  makes four files in `/tmp`, then reads all three again and removes the files. Before the fix,
  the three reopens gave -1 on libjs (with and without the MMU) and on c4pc-host.
- **test-dropbear** runs `dropbearkey -t ed25519` and then `-y` on the new key. The public line
  `-y` reads must be the one `-t` printed, and ssh-keygen must take it as an Ed25519 key with
  Dropbear's fingerprint.

Making the key with `dropbearkey -t`, timed by `c4ix-cycles` either side at 200 MHz with the MMU,
the program's load and the file's writing included:

| | 32-bit (c4pc-host, libjs) | 64-bit (c4pc-host64w) |
|---|---|---|
| `dropbearkey -t ed25519` | 1.32 G cycles, **6.6 s** | 0.20 G, **1.0 s** |

### Timing at 200 MHz

Measured with `dbbench`, which counts c4m's cycles; past 15 s, the machine's own milliseconds at
`-hz 200`. libjs and c4pc-host run the same bytecode, and their counts were the same to the
cycle. The bulk figures are for 16 KB. The plan's estimates are given for comparison.

| primitive | 32-bit (libjs, c4pc-host) | 64-bit (c4pc64) | the plan's estimate | gcc on helios |
|---|---|---|---|---|
| X25519 scalar multiply | 0.88 G cycles, **4.4 s** | 0.18 G, **0.89 s** | 1-3 s | 1.1 ms |
| Ed25519 key pair | 1.25 G, **6.3 s** | 0.13 G, **0.65 s** | 1-3 s | 2.1 ms |
| Ed25519 sign (100 bytes) | 1.26 G, **6.3 s** | 0.13 G, **0.66 s** | 1-3 s | 2.4 ms |
| Ed25519 verify | 2.51 G, **12.6 s** | 0.26 G, **1.3 s** | | 4.0 ms |
| SHA-256 | 503 cycles/byte, **389 KB/s** | 704, **278 KB/s** | | 106 MB/s |
| SHA-512 | 4,937, **40 KB/s** | 316, **619 KB/s** | | 311 MB/s |
| HMAC-SHA-256 | 509, **384 KB/s** | 713, **274 KB/s** | | 202 MB/s |
| AES-128-CTR | 572, **341 KB/s** | 692, **282 KB/s** | | 147 MB/s |
| AES-256-CTR | 765, **255 KB/s** | 931, **210 KB/s** | | 152 MB/s |
| chacha20-poly1305 | 853, **229 KB/s** | 524, **373 KB/s** | 200-500 KB/s | 242 MB/s |

**Real time** for the same run (6.1 G cycles at 32 bits, 0.82 G at 64):
- c4pc-host: 154 M instructions a second (40 s);
- libjs under node: 84 M a second (73 s);
- c4pc-host64w: 192 M a second (4.3 s).

**What it means for a login** at 200 MHz, without accelerators:
- **The key exchange and the host key's signature:** an X25519 key pair, the shared secret and
  an Ed25519 signature. That is about **15 s** at 32 bits and **2.4 s** at 64.
- **The password check** adds 2 s (`$5$`, busybox-port.md).
- **The plan's 5-10 s** for a first login holds at 64 bits. At 32 bits it is about 17 s, so S5's
  accelerators matter more there than the plan thought.
- **Bulk data:** 230-370 KB/s with chacha20-poly1305, so a 10 MB scp takes 30-45 s.

**Why the word sizes differ:**
- **Ed25519, X25519 and SHA-512** live on 64-bit arithmetic, which a 32-bit c4m does in
  software helpers (c4lc-design 14.7): about 7 to 15 times slower.
- **SHA-256, AES and HMAC** are 32-bit arithmetic. They are faster at 32 bits, because a 64-bit c4m
  masks every `unsigned int` result back to 32 bits.

### The gaps

**c4lc, fixed on this branch:**
- **`#error`** printed no text, so a header's error could not be told from another's. It prints
  its message now.
- **A compound literal in a local's brace list** turned the rest of that list into a global's:
  `p:linit` cleared `p:inlocal` instead of restoring it. The rest then failed with "initializer
  element is not a constant". This is libcrux's `Eurydice_slice_split_at`. Its case is in
  c4lc_m12lc.
- **`{ "..." }` as a row of a 2-D byte array, or as a struct's member,** stored the string's
  address in the first bytes. The top-level rule (`p:strbrace`) now applies at every depth
  (`g:strbraced`). This is why libtomcrypt's `hmac_test` failed while HMAC itself passed RFC 4231.
  Its case is in c4lc_m12lc.

**c4lc, fixed in S8 (below):**
- **No signed 32-bit type at 64 bits:** `int32_t` was the word. It is `__c4_int32` now, exact
  (c4lc-design 14.19).
- **sntrup761's encapsulation at 32 bits** differed from gcc's: `0x80000000` was a signed int.
  Under `-conforming` literals have C's types now. It was not the `long long` arithmetic.
- **ML-KEM-768 (libcrux)** builds and agrees with gcc; it needed nothing more.

**c4lc, not fixed:**
- **Variable-length arrays** (P2, busybox-port.md): patched (0001).
- **Errors name a line but not its file:** "line 103: bad parameter declaration" was `dbutil.h`'s.
- **The builtin printf of a bare program** takes at most a few arguments ("Too many arguments to
  printf!"), and `%02x` and `%lu` don't print at 32 bits. This affects tests only.

**libc, fixed on this branch:**
- `fd_set` and `select` from `<sys/time.h>`, as POSIX has them (Dropbear includes no
  `<sys/select.h>`);
- `basename` and `dirname` (`libgen.h`, string.c);
- `getpass`: S0 wrote one, and c4pc-intr's (posix.c) came in the merge, so that one stays;
- `clock_t` in `<time.h>`;
- `O_NOFOLLOW` (then a no-op; since the basics plan's F1 it refuses a link, `ELOOP`);
- `IOV_MAX` and `IPPORT_RESERVED`;
- BSD's `timerisset`, `timerclear`, `timercmp`, `timeradd` and `timersub`;
- `AF_*` and `PF_*` visible to `#ifdef`, as macros of themselves;
- `struct dirent`'s `d_ino`, last, so programs built before it read the other members where they
  were.

**libc, left:**
- **`u_int`, `u_char`, `u_short`, `u_long`:** bsdgames' c4bsd.h defines its own, so Dropbear's
  localoptions.h has them.
- **scp's progress meter** (`PROGRESS_METER`) was off: it wanted `tcgetpgrp`, which S1 has since
  brought. S6 turned it on.
- **`writev`:** `HAVE_WRITEV` is off, so Dropbear writes a packet at a time.
- **`setresgid`:** not needed with `DROPBEAR_SVR_MULTIUSER 0`.

**Out of date in busybox-port.md:** C4IX's printf reads `%lld` from two words at 32 bits now.
Bit-fields, structs by value, declarations in `for` and compound literals are all c4lc's now.

### Files

- `third_party/dropbear/`: the vendored tree, `FILES`, `config.h`, `localoptions.h`, `patches/`,
  and `c4ix/`:
  - `dbkat.c` and its golden `dbkat.txt`;
  - `ltc_ctr_kat.c`, libtomcrypt's CTR self-test with `LTC_NO_TEST` taken away;
  - `dbbench.c`.
- `tools/db-vendor.sh`, `tools/db-build.sh`, `src/c4pc/tests/test-dropbear.sh` (`make
  test-dropbear`).
- Helios `~/gate/ssh0/`: S0's probes, the host build (`host/`) and the logs.

## S1: pseudo-terminals

Before S1 a C4IX terminal was its front end:
- **The console** edits a line in `console.c`.
- **The desktop's Terminal** edits a line in `term.c` and sends it down a pipe.
- **termios** was a copy inside each process. `tcsetattr` switched modes by writing `ESC _ T r` or
  `ESC _ T c` to its terminal.
- **Sessions and groups** were stubs, and Ctrl+C reached a job because the front end knew its pid.

An SSH server needs a terminal it can hold one end of, with the editing in the kernel. S1 adds
that, beside the console and the Terminal, which are unchanged. The desktop's Terminal stays on
pipes.

### The devices

They are Unix98's, as Linux has them:
- **`/dev/ptmx`:** opening it makes a pair. The fd is the master.
- **`/dev/pts/N`:** the pair's slave. It is made the first time N is used, and kept.
- **The lock:** the slave can't be opened until the master is unlocked (`unlockpt`).
- **Size:** 32 pairs at once.

The kernel's side is in `src/c4ix/console.c`, "terminals":
- **Vnodes:** `VN_PTMX`, `VN_PTM` (a master, with no name) and `VN_PTS`.
- **Buffers:** each side's bytes wait in its own vnode, as a pipe's do. The master's vnode holds
  what the master is to read, and the slave's what the slave is to read.
- **Waiting:** a blocked reader waits on its vnode's list and is woken at once. A read with a
  `VTIME` deadline goes on the poll queue instead, which the scheduler looks at each millisecond.
- **Full buffers:** a writer whose reader has 64 KB unread waits, a millisecond at a time.
  `O_NONBLOCK` gives `EAGAIN`.

libc (`src/c4ix/libc/posix.c`, `pty.h`) has `posix_openpt`, `grantpt`, `unlockpt`, `ptsname`,
`ptsname_r`, `openpty`, `forkpty` and `login_tty`, which is what Dropbear's `sshpty.c` uses.
`grantpt` has nothing to do, because there are no users. `forkpty` needs fork, so the MMU. Without
the MMU, use `openpty`, then `vfork` and `execve`, with the child calling `login_tty`.

### The line discipline

There is one copy, written for any terminal. A `struct tty` holds the termios words and the line
being typed. Each byte the master writes goes through `tty_in`, and each byte the slave writes
through `tty_out`. The console keeps its own (`con_ld`) for now; moving it onto this one is later
work.

| | what it does |
|---|---|
| `ICANON` | lines. `VERASE` takes a character back, `VWERASE` a word, `VKILL` the line. `VEOF` ends a line without its newline, and at a line's start it is the reader's end of file. `VLNEXT` takes the next key as it is. A read takes one line at most. Lines are 255 bytes at most. |
| raw | bytes as they come. `VMIN` and `VTIME` as POSIX has them: with `VMIN` 0, `VTIME` is a deadline from the read; otherwise it is the gap after the last byte. |
| `ECHO` | the keys back to the master. `ECHOCTL` shows a control key as `^X`. `ECHOE` and `ECHOKE` erase on screen. `ECHONL` echoes a newline alone. |
| input | `ICRNL`, `INLCR`, `IGNCR`, `ISTRIP` |
| output | `OPOST` with `ONLCR` and `OCRNL` |
| `ISIG` | `VINTR` (Ctrl+C) sends SIGINT, `VQUIT` (Ctrl+\\) SIGQUIT, and `VSUSP` (Ctrl+Z) SIGTSTP, to the foreground group. The line and the keys typed ahead are dropped, unless `NOFLSH`. |

A new pair starts as Linux's do: `ICRNL IXON`, `OPOST ONLCR`, `ISIG ICANON ECHO ECHOE ECHOK
ECHOCTL ECHOKE IEXTEN`, with Ctrl+C, Ctrl+\\, DEL, Ctrl+U, Ctrl+D, Ctrl+Z, Ctrl+W and Ctrl+V.
`VSTART` and `VSTOP` are kept and reported, but there is no flow control.

**termios** on a pty is the kernel's. `tcgetattr` and `tcsetattr` are `TCGETS` and `TCSETS`
(`SYS_TTY`, 281). On the console and the Terminal they work as before: libc's copy, and the escape.

**The console's escapes still work.** A program that writes `ESC _ T r`, `c` or `n` `ESC \` to its
terminal, as `top` does, has the pty switched:
- `r` is raw, and `ISIG` is kept, so Ctrl+C still interrupts;
- `c` is lines with echo;
- `n` is lines without echo.

The escape doesn't reach the master. When the task that asked dies, the pty goes back to lines, as
the console does.

### Sessions and the foreground

These are the kernel's now. Each task has a `sid` and a `pgid`, its parent's to start with.
- **No group:** 0 means none, and then the task's group is its own id. That is the old answer.
- **`setsid`:** a new session and group, unless the caller already leads a group.
- **The controlling terminal:** a session leader takes it by opening a slave without `O_NOCTTY`,
  or by asking with `TIOCSCTTY`. Its group becomes the foreground. `/dev/tty` is that slave then.
- **`setpgid`:** for the caller or its child, within its session.
- **`tcsetpgrp`, `tcgetpgrp`, `tcgetsid`:** on the controlling terminal.
- **`kill(-G, sig)`:** signals group G. `kill(0, sig)` signals the caller's own group.
- **Defaults:** SIGHUP and SIGQUIT now end a task that has no handler, as POSIX says. Before, only
  SIGINT, SIGTERM and SIGKILL did, and nothing sent the other two.

**Ctrl+C reaches the foreground job only (decision 6).** A job control shell puts each job in a
group of its own and makes it the foreground, and the job is all that Ctrl+C reaches.

C4IX's shells don't do that yet (J). Their jobs stay in the shell's own group, which is the
foreground, so the rule is:
- **The session leader with no handler for the signal is spared.** That is a login shell, so
  Ctrl+C ends the job it runs, and not the shell.
- **A leader with a handler gets the signal,** as Busybox's ash would want.

### The size

- **`TIOCSWINSZ`** sets the size on either side. When it changes, the foreground group gets
  SIGWINCH.
- **`TIOCGWINSZ`** reads it.
- **A new pair** is 0 by 0 until something sets it, as on Linux.

### The hang-up

- **The master's last close** sends SIGHUP to the session. The slave then reads end of file, and
  its writes fail.
- **The slave's last close** gives the master end of file, which is how a server sees the shell
  end.
- **A session leader's death** frees its terminal for another session. If the foreground group was
  not its own, that group gets SIGHUP.

### What J will need

S1 leaves these for job control:
- **Stopping:** Ctrl+Z sends SIGTSTP, which no task stops for. The kernel has no stopped state,
  SIGCONT, or waitpid's `WUNTRACED`.
- **Background terminal access:** a background job's reads and writes aren't stopped with SIGTTIN
  and SIGTTOU.
- **Waiting on groups:** waitpid with a group (`-G`, or 0) waits for any child.
- **Shells:** C4IX's `sh` doesn't make groups or call `tcsetpgrp`. When it does, the
  spare-the-leader rule above can go.
- **A session keeper** that survives a disconnect (abduco, dtach, tmux or screen) holds masters of
  its own.

### Tests

**ptytest** (`src/c4ix/libc/tests/ptytest.c`) prints `ptytest.txt` line by line. Its children are
itself again, by vfork and execv, so it runs the same with the MMU and without. It checks:
- **The pair:** the lock, `isatty`, `ttyname`.
- **Cooked:** an erase, a kill, a word erase, CR as a newline, `^A`'s echo, a half line not yet
  readable and two lines read one at a time, `VEOF` at a line's start and in the middle, and the
  slave's newlines as CR LF.
- **Raw:** `cfmakeraw` with no echo, `VMIN` 3, `VMIN` 0 with `VTIME` 0 and with `VTIME` 2.
- **The escapes:** `r`, `c` and `n`.
- **Sessions:** a session leader with the slave as its controlling terminal, and `/dev/tty`.
  - Ctrl+C ends job A, which is in the foreground group, and not job B, which is in another.
  - With the leader's own group in the foreground, Ctrl+C ends job C and spares the leader.
  - Ctrl+\\ ends job D with SIGQUIT.
- **The size:** `TIOCSWINSZ` on the master sends SIGWINCH to the leader, which reads the new size.
- **The hang-up:** closing the master gives the leader SIGHUP, through its handler, and end of file.
  It kills the leader's job, which has no handler.

It runs:
- **test-libjs:** on libjs, with the MMU and without.
- **test-c4pc:** on c4pc-host, with `--mmu` and `--no-mmu`.

## S2: password logins

`dropbear -F -E` runs in C4IX with the MMU, and OpenSSH's `ssh` logs in to it as root with a
password: at a terminal, or to run one command and come back with its status.

### A login

- **The server:** `dropbear -F -E -p 22`. `-F` keeps it in front, and `-E` sends its log to its
  standard error, which is the console. Its host key is `/etc/dropbear/dropbear_ed25519_host_key`
  unless `-r` names another. S2 makes no key and ships none: S3's `sshd on` makes a machine's own.
- **Each connection is a fork,** so the server needs the MMU. Without it, fork is `ENOSYS`, and the
  server says so as it starts ("the server needs C4IX's MMU") instead of failing each connection.
- **Before a login:** two connections at a time (`MAX_UNAUTH_CLIENTS` 2). A third is closed at once,
  with no greeting. Each gets three tries at the password (`MAX_AUTH_TRIES` 3), then the server
  closes it. Each check costs 2 s of `$5$`, so guessing is slow, and more than two at once is
  refused.
- **The password** is root's line in `/etc/shadow`, through `getspnam` and musl's `crypt`, as
  ftpd's logins have it. Root is locked (`*`) until `passwd` sets one, and a locked root is
  refused whatever is typed. Dropbear's `-g` and `-s` turn password logins off for root, or
  for everyone.
- **The shell** is the one `/etc/passwd` names: C4IX's `sh`, for root.
  - **At a terminal** (`ssh host`, PuTTY): Dropbear opens a pty pair (S1's `openpty`) and runs
    `-sh` on the slave, as a session leader whose controlling terminal it is. Ctrl+C goes to the
    job in front and spares the shell (S1).
  - **To run a command** (`ssh host CMD`): `sh -c CMD`, on pipes. The command's status, or
    `exit`'s, is what the client ends with.
- **The environment** Dropbear gives the shell, which the shell's programs get in turn: `USER`,
  `LOGNAME`, `HOME`, `SHELL`, `PATH`, `TERM` (the client's), `SSH_TTY` (at a terminal),
  `SSH_CONNECTION` and `SSH_CLIENT`. `HOME` is root's home in `/etc/passwd`: `/root` since S3.
  Before, it was empty, and libc's `users.c` gave the server's own `$HOME`, or `/`.
- **Its end:** the shell's exit status goes back to the client, which ends with it.
  *Since 2026-12-27* (patch `0009-c4ix-pty-dup`) a pty session's output reaches the client whole.
  Upstream's channel reads and writes the pty's master through one descriptor, and closes its
  write side when the client sends EOF or the command has ended: that close took the read side
  with it, and whatever the pty still held was lost (up to its 64 KB, and the rest of the output
  once the session was hung up). `ssh -tt host CMD < /dev/null` got nothing at all, and a
  program's last write, the one that puts the terminal back, could go missing. The write side is
  a `dup` of the master now, as in OpenSSH's sshd, so the reads go on until it is drained.
  `make test-ptytail` checks it (`src/c4pc/tests/test-ptytail.sh`).

### What it took

| where | what |
|---|---|
| kernel, `sched.c` | **SIGCHLD.** The kernel sent none. A task's end now sends it to its parent, when the parent has a handler for it (`task_sigchld`). A parent with none is not woken, since doing nothing is the default; nor one that ignores it (`SIG_IGN`, `SA_NOCLDWAIT`). Dropbear's handler reaps the shell, which is how it learns the exit status: before, `ssh host CMD` printed its output and never ended. tcpsvd waits for it too, when it has all the connections it takes. |
| `sh` | **`sh -c CMD`**, which Dropbear runs for `ssh host CMD`. Its status is the last command's, or `exit`'s. <br> **`a ; b`**, one command after another. A `;` after a `#` that starts a word is the comment's. <br> **`$NAME` and `$?`** when they are the whole word: the environment's NAME, and the last command's status. *Since 2026-12-11* `sh` has quotes, and `$NAME` anywhere in a word (docs/c4ix-design.md §6.1, "The shell: a POSIX shell's language"). *Since 2026-12-12* the rest of the language: `&&`, `if`, loops, functions, `$(...)`, here-documents, `>>`, `export`. |
| libc, `netdb.h` | **`AI_*`, `EAI_*` and `NI_*` visible to `#ifdef`,** as macros of themselves, as S0 made `AF_*`. Dropbear's `fake-rfc2553.h` makes its own of those it cannot see, with other values: its `NI_NUMERICSERV` was libc's `NI_NOFQDN`, so `SSH_CONNECTION` named port 22 "ssh". |
| `config.h` | **syslog on:** `-E` needs it. C4IX's syslog writes to standard error anyway. <br> **`HAVE_OPENPTY`** and `HAVE_PTY_H`: S1's ptys. Without them, Dropbear looked for BSD's `/dev/pty??` and found none. |
| patch `0003-c4ix-sshd` | `svr-main.c`: the MMU check above. <br> `common-session.c`: no "non-multiuser kernel" check. That check wants `getgroups` to be `ENOSYS`. C4IX's kernel has no users at all, but its libc answers `getgroups` with root's group, as Busybox wants. <br> `svr-auth.c`: `MAX_AUTH_TRIES` failures end the session. Upstream ends it after one more, so 3 let a fourth try. |

### Timing at 200 MHz

| | 32-bit (c4pc-host) | 64-bit (c4pc-host64w) |
|---|---|---|
| `ssh root@ 'echo hi; exit 3'`, end to end | 19-20 s | 4.8-5.3 s |
| to the prompt at a terminal | 18-19 s | 4.5 s |

Most of it is the key exchange and the host key's signature (S0's table: about 15 s at 32 bits and
2.4 s at 64), and then the 2 s password check. S5's accelerators are what makes it quick.

### The test (`make test-ssh`)

C4IX boots on c4pc-host (32-bit) and c4pc-host64w (64-bit), at 200 MHz with the MMU.
- **The way in:** the machine's card is on a UDP cable (`--net`). Its far end is a QEMU with no
  machine at all: a hub joining the cable to QEMU's user network, whose `hostfwd` puts the host's
  `127.0.0.1:PORT` on the machine's `10.4.0.2:22`. `restrict=on` keeps the machine off everything
  else.
- **Laid over the tree's disk, for the test only:**
  - an ed25519 host key, made by `ssh-keygen` and put in Dropbear's format by
    `src/c4pc/tests/ssh-hostkey.py`. Its bytes are `dropbearconvert`'s for the same key. `ssh` checks
    the server has it (`StrictHostKeyChecking` against a `known_hosts` of the key);
  - `/etc/shadow` with a random password for root, made by `openssl passwd -5`;
  - `/etc/shadow-locked`, root locked;
  - their lines in `c4ix.sizes`. With the old line, the new `/etc/shadow` read only as long as the
    locked one.
- **The client:** OpenSSH's `ssh`, with the password from `SSH_ASKPASS` and
  `SSH_ASKPASS_REQUIRE=force`.

The checks, at each word size:
- `ssh root@… 'echo hi; exit 3'` prints `hi` and ends with status 3;
- two connections that have not logged in are greeted, and a third is closed at once;
- `src/c4pc/tests/ssh-pty.py` runs `ssh -tt` on a pty of the host's:
  - the prompt ends `$ ` with no newline after it, and `echo on-the-line` typed sits on its line;
  - `echo $TERM $HOME $SSH_TTY $SSH_CONNECTION` gives `xterm /root /dev/pts/0 10.4.0.254 PORT 10.4.0.2 22` (`/` before S3);
  - `ls /` lists `bin` and `etc`;
  - the shell's line editor (since 2026-12-13): Left Left and a letter edit inside the line, Up
    and Up Up run earlier lines again and Down comes back, Ctrl-A, Home, Delete, End, an SS3
    Left (`ESC O D`), Ctrl-W and Ctrl-U do their work, Tab completes `ech` to `echo `,
    `/et` to `/etc/` and two files' shared start, a second Tab listing them (since
    2026-12-14), Ctrl-C drops a line unrun, a line
    wider than the 100 columns edited at its start shows whole on the screen (`screen()`, a
    small xterm in the script), a line typed while `spin 100` runs is run after it, and
    `cat` after it has the pty's own lines back (its line echoed, Ctrl-D its end);
  - a library copied over is loaded again (since 2026-12-14, loader.c's `shlib_find`): junk
    over `/lib/libc.c4s` and busybox does not run, the library back and it does, copied
    over again while cached and it still does;
  - `spin 100000` ticks, Ctrl+C is echoed as `^C`, spin ends, and the prompt comes back;
  - `exit 5`: ssh ends with status 5;
- a wrong password is refused, asked for three times and no more;
- a login copies `/etc/shadow-locked` over `/etc/shadow`, and then root's right password is
  refused;
- the console has Dropbear's log of the three logins and the bad passwords;
- clients that go without logging in (since 2026-12-17, `src/c4pc/tests/ssh-leave.py`, alone with
  `SSH_ONLY=leave`): 20 reset and 20 closed before the greeting, then one each closed after the
  greeting, reset in its own greeting, closed after KEXINIT, closed inside a packet, and reset in
  the key exchange. Dropbear's session for each must end within 10 s. They have a machine of their
  own, with the script's own small TCP at the other end of its cable: QEMU's user network gives
  the machine a FIN whatever its client did. Four `spin`s keep the machine busy, so that a reset
  comes while the session has yet to write its greeting;
- at 32 bits, booted without the MMU: `dropbear` says it needs the MMU, and ends.

### A client that goes without logging in (fixed 2026-12-17)

A connection to port 22 closed at once (a port scan, a monitor's probe, `exec 3<> /dev/tcp/HOST/22`)
left its session `ready` and making system calls as fast as it could, 55-90% of a Raspberry Pi 1,
until Dropbear's login limit (`AUTH_TIMEOUT`, 5 minutes) ended it.

The client's kernel answers the greeting with a reset, since nobody is there to take it. If that
comes before the session has written its KEXINIT too, its next `write` fails. The kernel's -1 was
right, and so was `select`, which gave the socket as ready because it was over. But libc's `errno`
for a `write` that fails was `EAGAIN` on any descriptor with `O_NONBLOCK` (S5's hook, below), and
Dropbear takes that as "try again": it does not read while it has packets to write, so it never
saw the end either. A slow machine is the likeliest to be caught between its two writes.

`write` now asks the kernel about a TCP connection (`__libc_wr_errno`, `src/c4ix/libc/net.c`): one
reset is `ECONNRESET`, one timed out `ETIMEDOUT`, one over or shut for writing `EPIPE`, and only one
still open `EAGAIN`. Dropbear is unchanged, and logs "Error writing: Connection reset by peer". A
blocking socket says the same, where it said `EBADF`. `nettest` checks the reset.

### Left for later

- **The images don't have Dropbear yet.** The test lays `dropbearmulti` over the disk. *Done in
  S3:* the images have it in `/bin`, with its names, and test-ssh runs theirs.
- **Root's home is `/`.** *Done in S3:* root's home is `/root`, and its keys are
  `/root/.ssh/authorized_keys`.
- **Quotes in `sh`,** so `ssh host CMD` can pass an argument with a space in it. *Done
  2026-12-11:* `sh` quotes as a POSIX shell does (docs/c4ix-design.md §6.1, "The shell: words,
  quotes and `$`"), and `ssh host 'echo "a  b" c'` prints `a  b c` (test-ssh).

## S3: keys and `sshd on`

Each machine's server is turned on by hand, on that machine, and on no other: `sshd on`. A fresh
boot of any image, the ISO's control machine (VM 0) included, has no host key and nothing on port
22 (the user's decisions, 2026-12-09). An image ships Dropbear, and never a key.

### The commands

`/bin/sshd` (`src/c4ix/user/sshd.c`):

| | what it does |
|---|---|
| `sshd on` | checks the machine can make a key safely, makes sure root can log in, makes the host key if there is none, puts the server in the boot script, starts it, and saves (`sync`) |
| `sshd on -s` | the same, keys only: no password opens it. For a machine reachable from beyond your own network, and for VM 0 |
| `sshd off` | stops the server and takes it out of the boot script. The key is kept, so a later `sshd on` has the same one. Logins already open go on until they end |
| `sshd key` | the host key's public line and fingerprint (`dropbearkey -y`), to check against what PuTTY or `ssh` shows at the first login |
| `sshd` | on or off at boot, running or not, the key, and how root logs in |

### `sshd on`, step by step

1. **The random numbers.** A key made from numbers that can be guessed is no key. `/proc/random`
   (new: `sys.c`'s `rng_source`, from TLS0's `WCAPS`) says `strong`, `weak` or `none`, and `sshd on`
   goes on only at `strong`: the page's `crypto.getRandomValues`, the host's `getrandom` for
   c4pc-host, RDSEED or RDRAND on a PC. A PC without either mixes its TSC's bits, which is `weak`, and
   there `sshd on` says so and stops, before anything is made.
2. **The MMU.** The server forks for each connection, so a machine without the MMU is refused too.
3. **Root's way in.** `/root/.ssh` is made if it is not there. Then:
   - With `-s` (keys only), root needs an ed25519 key in `/root/.ssh/authorized_keys`. Without
     one no one could log in, so `sshd on -s` stops and says how to put one there.
   - Without `-s`, when root has neither a key nor a password (`*`, as every image has it, or
     empty), `sshd on` runs Busybox's `passwd root`, which asks for one unseen, twice. Without a
     password set after it, the server stays off.
   - Keys of other types in `authorized_keys` are named: this Dropbear has ed25519 only.
4. **The host key.** If `/etc/dropbear/dropbear_ed25519_host_key` is not there, `dropbearkey -t
   ed25519` makes it, on this machine, from its own random numbers, and prints the public line and
   fingerprint. Dropbear writes the public line beside it too, as `….pub`. A key made before is
   kept, and printed the same way.
5. **The boot script.** `/etc/rc` gets the line `dropbear -p 22`, or `dropbear -p 22 -s`. Any server
   line there before is replaced. The file is made, with a comment, if there was none.
6. **The server.** One already running is stopped. Then `dropbear -p 22` starts as the boot script
   starts it, with its input `/dev/null` and its output the log, so it runs on after the shell or the
   Terminal's window it was started from is gone. The first Dropbear loads the key, listens, forks
   the server into the background and ends. `sshd on` waits for the server's pid file.
7. **Kept.** `sync` (`persist save`) writes the machine's changes to its drive 1: the key, the
   boot script, root's password and keys. On a system that boots from its own disk (`--root`), / is
   that disk, and everything is kept as it is written. On a machine with neither, `sshd on` says
   that the key and the boot line last until it stops.

### The boot script, `/etc/rc`

C4IX had none. It is run by `sh` at every boot, in the background, once the system's files are
all there:
- **A machine that unpacks its system** (the ISO, the page, a guest from a boot archive): `persist
  boot`, the boot's unpacking task, runs it last, after it has laid the saved changes over the
  system. The boot script is one of those changes.
- **A machine whose system is its own disk** (`--root`, an installed guest): there is no persist,
  so init runs it, once the disk is mounted.

Nothing waits for it: the desktop's boot waits for `persist`, not for what the boot script starts.
`sshd off` takes the server's line out, and removes `/etc/rc` when nothing but comments is left.

### Where things are

| path | what | kept |
|---|---|---|
| `/etc/dropbear/dropbear_ed25519_host_key` | the host key, made by `sshd on` | yes |
| `/etc/rc` | the boot script, with the server's line | yes |
| `/root/.ssh/authorized_keys` | root's keys, ed25519 | yes |
| `/etc/shadow` | root's password (`passwd`) | yes |
| `/var/log/dropbear` | the server's log: logins, bad passwords | no (`/var/log` never is) |
| `/var/run/dropbear.pid` | the server's task id, which `sshd off` reads | no (`persist` never keeps `/var/run`) |

### Root's home and the files' modes

- **Root's home is `/root`.** `/etc/passwd` said nothing, so `HOME` was the server's `$HOME`, or
  `/`. The images' `/etc/passwd` is `root:x:0:0:root:/root:/bin/sh` now, and the manifest makes
  `/root`. An SSH login starts there, and Dropbear reads `~/.ssh/authorized_keys`, as on Linux.
  Nothing else reads root's home: Busybox's ftpd serves the folder it is given.
- **The modes.** Dropbear refuses root's keys if `~/.ssh` or `~` belongs to another user, or can be
  written by the group or by others. (This release walks up from the file and checks the folders,
  not `authorized_keys` itself.) C4IX's `stat` gives every file owner 0 (root), and modes of 0755
  for a folder and 0644 for a file (0755 for a program), unless `chmod` gave it one. So Dropbear's
  checks pass as they would on Linux, and nothing is relaxed. A `chmod 777 /root/.ssh` makes
  Dropbear refuse the key, as on Linux, and its log says why.
- **Modes are not kept.** `persist` keeps no modes yet (`chmod.c`), so at the next boot a file has
  the default one again. A system on its own disk keeps them in its inodes.

### Keys for PuTTY and OpenSSH

This Dropbear has ed25519 only (S0's configuration), for the host's key and the users' alike:
- **PuTTYgen:** key type EdDSA, curve Ed25519. "Generate", then copy the public line from its box
  into `/root/.ssh/authorized_keys` on the machine. Pageant holds the private half.
- **OpenSSH:** `ssh-keygen -t ed25519`, then the `.pub` file's line.

An RSA key is refused, and `sshd on` names one it finds there.

### Dropbear's changes

- **`localoptions.h`:** `DROPBEAR_PIDFILE` is `/var/run/dropbear.pid`, in a folder only root writes.
  `persist` does not keep `/var/run`. A disk root's `/var` is kept, so a pid file there may be from
  another boot: `sshd` stops a task only if it is a Dropbear of root's. Until 2026-12-25 the file was
  `/tmp/dropbear.pid`; `sshd` still reads that name for one release, if the file is root's.
  `DROPBEAR_C4IX_LOG` is `/var/log/dropbear`.
- **Patch `0008-c4ix-pidfile`** (`svr-main.c`): makes `/var/run` if the boot has none, and writes
  the pid file afresh with `O_EXCL|O_NOFOLLOW`.
- **Patch `0004-c4ix-bglog`** (`svr-main.c`): in the background, `daemon()` makes standard error
  `/dev/null`, and C4IX's syslog writes to standard error, so the log went nowhere. The log goes to
  `DROPBEAR_C4IX_LOG` instead, as `-E` writes it (`[pid] date message`).
- **`tools/db-build.sh`:** `DB_LINK` names the programs to link. The images take `dropbearmulti`
  alone, not the test programs.

### What else it took

| where | what |
|---|---|
| kernel, `vfs.c` and `sys.c` | **`/proc/random`:** `strong`, `weak` or `none`, from `WCAPS` (`rng_source`). User programs cannot read the world window, and nothing else said how good the random numbers were. |
| `persist` | **`/etc/rc`** runs at the end of `persist boot`, after the saved changes. |
| init | **`/etc/rc`** on a `--root` boot, which has no persist. |
| `sh` | **A script's file is not handed on.** sh read a script through a descriptor that every program it started inherited. The server `/etc/rc` starts kept `/etc/rc` open, and C4IX does not remove an open RAM file (`vfs.c`, `VE_BUSY`), so `sshd off` could not take the line out. The descriptor is close-on-spawn now (`ucloexec`). `sshd off` also stops the server before it changes the script. |
| libc, `users.c` | comment only: root's home is `/root` in the images' `/etc/passwd` |
| c4pc-host | **`--weak-random`**: the clocks' bits instead of `getrandom`, so `WCAPS` says the numbers are not strong, as on a PC without RDSEED or RDRAND (the test's weak machine) |

### The images

- **`/bin/dropbearmulti`**, and `dropbear`, `dropbearkey`, `dbclient` and `scp`, its names:
  - on the 32-bit images (`build-images.sh`);
  - on the c4pc disk, linked against that tree's libc (`.c4pc/bin`, as Busybox is);
  - on the 64-bit disk (`disk64.sh`).
- **`/bin/sshd`** on all three.
- **No key, and no `/etc/rc`**, on any of them.
- **The tests:** test-ssh lays only its host key and shadows over the disk now, and runs the disk's
  `dropbear`. test-dropbear still builds its own, for `dbkat`.

### Timing at 200 MHz

`sshd on`, typed at the console, until it says it is on, and until its prompt (the `sync` after):

| | 32-bit (c4pc-host) | 64-bit (c4pc-host64w) |
|---|---|---|
| `sshd on -s`, a key already there | 8.0 s, 8.6 s | 1.4 s, 1.8 s |
| `sshd on`, root's password asked for and typed | 10.8 s, 11.2 s | 5.2 s, 5.6 s |

Most of it is `dropbearkey -t` (6.6 s and 1.0 s, S0) and the server's start. With a password,
Busybox's `passwd` asks twice and hashes it (`$5$`).

Logging in from the host, `ssh root@... 'echo hi'`, end to end, as test-sshd measures them:

| | 32-bit | 64-bit |
|---|---|---|
| with root's password | 18.4 s | 4.6 s |
| with a key | 31 s | 2.7 s |

A key costs more than a password at 32 bits: the server checks the client's Ed25519 signature,
12.6 s there (S0's table), where a password is 2 s of `$5$`. S5's accelerators are for both.

### The test (`make test-sshd`)

`src/c4pc/tests/sshd-test.py`, run by `test-sshd.sh` at each word size. C4IX boots on c4pc-host or
c4pc-host64w, at 200 MHz with the MMU, from the images as they are: nothing is laid over the disk.
- **The console** is the test's: c4pc-host `-i` takes what it types as it comes. Each boot waits for
  `persist` (`wait` on its task) before it goes on.
- **The drive:** each machine's drive 1 is a folder (`-w`), which persist keeps the machine's
  changes on. The same folder again is the same machine booted again.
- **The way in** is test-ssh's: a QEMU with no machine joins the UDP cable to QEMU's user
  network, whose `hostfwd` puts a port of the host on the machine's 22.
- **The client:** OpenSSH's `ssh`. Its key is made by `ssh-keygen -t ed25519` for the run.

| machine | checks |
|---|---|
| weak (`c4pc-host --weak-random`: its numbers from the clocks) | `/proc/random` says `weak`; `sshd on` refuses, and makes no key and no boot line; `sshd off` says it was off and makes no `/etc/rc` |
| a, the first boot | `/proc/random` says `strong`. A fresh image: `netstat` has nothing on 22, and nothing answers there from outside. `sshd on` asks for root's password, makes the key and starts the server; `netstat` has 22; `/etc/rc` has `dropbear -p 22`. `ssh` gets in with the password, and the key it is shown is the one `sshd key` prints. A key typed into `/root/.ssh/authorized_keys`: `ssh -o BatchMode=yes -i key` gets in, and its exit status comes back. `/var/log/dropbear` has both logins |
| a, booted again | the server is up from `/etc/rc`; `sshd key` prints the same fingerprint; `ssh` with the first boot's `known_hosts` and `StrictHostKeyChecking=yes` gets in. `chmod 777 /root/.ssh`: the key is refused, and the log says why. `sshd off`: nothing on 22 in `netstat` or from outside, `sshd key` still prints the key, and `sshd` says off at boot |
| a, a third boot | still off, nothing on 22, the key there |
| b, keys only | a key typed in first. `sshd on -s` asks for no password, makes a key that is not a's, and puts `dropbear -p 22 -s` in `/etc/rc`. The key gets in; a password is refused (`Permission denied (publickey)`, and `ssh` never asks for one) |

c4pc-host has a new switch for it, `--weak-random`: random numbers from the clocks, as if the host had
no `getrandom`, so `WCAPS` says they are not strong.

### Left for S4

*All done in S4, below:* `vm ssh NAME on|off|key` from the control machine (its answer read back
from the guest's console), VM 0 turned on in QEMU c4pc with a fresh boot's port 22 checked, and the
ISO for the first PuTTY try.

## S4: reaching the machines

The hypervisor's machines -- its guests, and the control machine (VM 0) -- reached over SSH from
PuTTY or OpenSSH on your own computer, and from VM 0. Nothing new runs on any of them: each one's
server is S3's, turned on with `sshd on` there, or with `vm ssh` from VM 0.

### How you connect

| the machine | how |
|---|---|
| **a bridged guest** (`vm net NAME lan`, or `vm create ... net=lan`) | its own address on your LAN, which the LAN's DHCP server leases it: `vm net` on VM 0 shows it (`1 b: bridge 192.168.1.57/24 ... lease`), as do `ifconfig` in the guest and the Networks app. Port 22. |
| **a guest inside** (NAT, 10.4.0.N) | `vm forward tcp 2201 NAME:22` on VM 0, then the PC's address, port 2201: one port for each guest. Or through VM 0, as a jump host, to `10.4.0.N` port 22, with no forward. |
| **VM 0, the control** | `sshd on -s` on VM 0 (never on by itself). Booted bridged (GRUB's "the control on the LAN"): its own lease, port 22. Booted inside: `vm forward tcp 22 control:22`, then the PC's address, port 22. |
| **from VM 0** | `dbclient root@10.4.0.2` into a guest inside, with no forward. VM 0's own key for it: `sshd client` makes it, and `vm ssh NAME on` or `add` gives its public half to NAME. |

The guest at 10.4.0.N is machine N - 1: b, the first made, is VM 1 at 10.4.0.2 (`vm net` lists
them). A jump host needs VM 0's server to open connections onward (`direct-tcpip`, as `ssh -J`
and PuTTY's "SSH proxy" ask): Dropbear's local forwarding is on (decision 7), and it only ever
reaches what VM 0 itself can.

### `vm ssh`

On VM 0 (`src/c4ix/user/vm.c`):

| | what it does |
|---|---|
| `vm ssh NAME on` | gives NAME this machine's public keys (below), then turns NAME's server on, passwords and keys: `sshd on -n` there |
| `vm ssh NAME on -s` | the same, keys only: `sshd on -s -n` |
| `vm ssh NAME off` | `sshd off` there |
| `vm ssh NAME key` | NAME's host key and its fingerprint, `sshd key` there: what PuTTY must show at the first login |
| `vm ssh NAME add` | the keys alone |
| `vm ssh NAME` | whether it is on (`sshd` there) |

**How the answer comes back.** `vm send` only types a line at a guest's console: the answer is on
the guest's console, which the hypervisor keeps for `vm log` and the Machines app's Log tab (its
last 16 KB, `C_LOG` with `ID + 1`). `vm ssh` types

    echo vmssh-N ; sshd on -s -n ; echo vmssh-N-end $?

with N random, this run's, and reads that log until the end's line is there. What came between is
sshd's answer, printed a line at a time as `NAME: ...`, and sshd's status is `vm ssh`'s. Nothing
typed by `vm send` is echoed into the log (the hypervisor types as a keyboard would, with no
terminal of anyone's to echo it), and the end's marker is looked for with a status after it, so an
echo would not be taken for it. It waits up to 300 s, and says so if nothing came: the guest's shell
was busy with something in front, or the guest is not C4IX.

- **Any C4IX guest:** a text console's (`c4ix-text`) or a desktop's. The desktop runs beside the
  console's shell (`--desktop --no-top`), and its keyboard is the display's, so the console's shell
  takes what `vm ssh` types. Not C4KE's or C4DOS's: they have no sshd.
- **The key is always made inside the guest,** by its own sshd, from its own random numbers.
- **What VM 0 gives it:** public halves only, each as `sshd add LINE` there:
  - the ed25519 lines of VM 0's `/root/.ssh/authorized_keys`, so whoever logs in to VM 0 with a
    key can log in to the guest;
  - `/root/.ssh/id_dropbear.pub`, VM 0's own key for dbclient, if `sshd client` made one.

  That gives nothing away: VM 0's root has every guest's disk and console already. A line's
  options are left out, and its comment goes too if it is plain (letters, digits, `@._+=:,/-`)
  and fits in the guest shell's 255 characters.
- **No password goes through `vm ssh`.** `on` is `sshd on -n` there. Where root would have neither
  a password nor a key, `-n` says so and stops, instead of asking at a console no one is at (and
  whose next typed line would be taken as the password). Then either give it a key from VM 0
  (`sshd client`, or `sshd add` your own key on VM 0, then `vm ssh NAME on`), or type at the
  guest's own screen: `vm attach NAME`, then `passwd` or `sshd on` there, and Ctrl+Alt+Home back.
- **Not VM 0 itself:** `vm ssh control ...` says to run `sshd` there.

### New in `sshd`

| | what it does |
|---|---|
| `sshd add ssh-ed25519 AAAA... [COMMENT]` | the key's line onto `/root/.ssh/authorized_keys` (made if need be), unless the same key is there; anything but an ed25519 key is refused. Best quoted, `sshd add 'LINE'`, so that it arrives as it is; unquoted, its words are joined again by a space, which is the same for a comment that has no quote, `#`, `;`, `&`, `\|`, `<`, `>`, `$` or `\` in it. Saved (`sync`) |
| `sshd client` | this machine's own key for dbclient, `/root/.ssh/id_dropbear` (where dbclient looks for one), made with `dropbearkey -t ed25519` if it has none, from this machine's random numbers (refused where they are weak, as `sshd on` is). Its public line is printed, and kept beside it as `.pub`, where `vm ssh` reads it. Saved |
| `sshd on -n` | never asks: where `sshd on` would ask for root's password, it says so and stops (status 1) |

### VM 0

- **Off until turned on.** A fresh boot of the ISO has nothing on port 22: not VM 0, not a guest
  (the test checks both, from `netstat` and from outside).
- **`sshd on -s` on VM 0** is as anywhere. Keys only suits it: a login there has every guest's `vm`
  commands. Put your key there first: `sshd add` and its line, at VM 0's Terminal or its serial
  console, where a paste works. Or: `sshd on` with a password, log in with it, `sshd add` the
  key in that session (PuTTY pastes with a right click), and `sshd on -s` to go keys only.
- **Kept** where VM 0 keeps things: an installed disk (`--root`) keeps the key, `/etc/rc` and
  root's keys on itself, and the server starts at every boot. Booted from the ISO with no disk to
  keep changes on, sshd says they last until it stops.

### dbclient

`dbclient root@10.4.0.2` on VM 0 logs in to the guest inside at 10.4.0.2, with VM 0's key
(`sshd client`, given to the guest by `vm ssh NAME on` or `add`). At the first login it shows the
guest's key and asks whether to go on; `vm ssh NAME key` is what it should be. `-y` takes it
without asking. A command after the address runs it, as `ssh` does.

### The test (`make test-c4pc-ssh`)

`src/c4pc/tests/c4pc-ssh-test.py`, run by `test-c4pc-ssh.sh` for `c4pc.elf` (the 32-bit PC) and
`c4pc64.elf` (the x86-64 one), both running the CD's 32-bit C4IX. The PC boots `--hv --mmu` in QEMU
with KVM, its e1000 on QEMU's user network (a LAN whose DHCP server leases each MAC its own address,
as test-c4pc-bridge.sh's PC C has it), and the test types at VM 0's console (COM1). The host's
ports go to the router's outside address 10.0.2.15, ports 22 and 2201, and to 10.0.2.16 and .17,
port 22. The machines: VM 0, inside; b, inside (10.4.0.2), through `vm forward tcp 2201 b:22`; c,
bridged, at its own lease; d, C4IX's desktop, inside. The client is OpenSSH's `ssh`, with a key
made for the run and put on VM 0 by `sshd add`, as yours would be.

| | checks |
|---|---|
| a fresh boot | nothing listens on 22 at VM 0, b or c (`netstat` at each), and nothing answers at VM 0's forward, b's or c's lease from the host; `sshd` and `vm ssh b` say off |
| no key on VM 0 | `vm ssh b on` asks for no password: b's `sshd on -n` says why it stops, and so does `vm ssh`; b still has nothing on 22. VM 0's `sshd on -n` refuses too |
| VM 0's keys | `sshd client` makes its key; `sshd add` the host's key; the same again says it is there; an RSA line is refused |
| b, inside | `vm ssh b on -s` gives both keys, and b's answer says on, keys only; it says where b is. `vm ssh b key` prints a fingerprint. **The host's `ssh` -> QEMU -> the PC's 2201 -> b's 22** runs a command, its status back, and the key it was shown is `vm ssh b key`'s |
| c, bridged | `vm ssh c on -s`; it says c's lease. **The host's `ssh` reaches c at its own lease**; c's key is its own, and the one shown |
| d, a desktop | `vm ssh d on -s`, and `off` |
| dbclient | **`dbclient -y root@10.4.0.2 echo ...` on VM 0** gets into b with VM 0's key, and shows b's fingerprint |
| VM 0 on | `sshd on -s` on VM 0, its own key; `vm forward tcp 22 control:22`; **the host's `ssh` logs in with a key** and runs `vm`; **`ssh` through VM 0 as a jump host to b** (`-W`, what PuTTY's SSH proxy does) |
| off, and on again | `vm ssh b off`: nothing on 22, `vm ssh b` says off, `vm ssh b key` still prints the same key. `vm ssh b on`: passwords and keys, and nothing asked, since root has a key there. A machine that is not there, and `vm ssh control`, are refused |

### Timing

In QEMU with KVM on helios (4 processors: VM 0 on two, the guests on the other two), where c4pc
measured 134-136 million c4 instructions a second and set a clock of 100-102 MHz: about half S3's
200 MHz, so twice its times. The C4IX is the CD's 32-bit one under both PCs (`make
test-c4pc-ssh`, 2026-12-11):

| | c4pc.elf | c4pc64.elf |
|---|---|---|
| `vm ssh b on -s`, two keys given and the server on | 11.1 s | 9.5 s |
| `sshd on -s` on VM 0 | 11.9 s | 10.1 s |
| `sshd client` | 11.3 s | 9.7 s |
| the host's `ssh` to b (forward) or c (lease), a key, `echo` | 41-42 s | 34-35 s |
| the host's `ssh` to VM 0, a key | 45 s | 41 s |
| `dbclient` from VM 0 to b, both ends C4IX | 83 s | 74 s |
| `ssh` through VM 0 to b, two logins | 86 s | 78 s |

A key login is mostly the server's Ed25519 check of the client's signature and its own signature
(S0's table). dbclient is slower than a host's ssh, since VM 0 does the client's half in bytecode
too. S5's accelerators are what makes these quick.

### Trying it with PuTTY

The first try, on a PC under VirtualBox whose network card (an 82540EM) is bridged onto your LAN,
with C4IX installed on its IDE disk, booting the hypervisor with the control on the LAN. The CD is
`c4pc-1e8a8fa0.iso`, built from the commit S4 was merged in as.

**Before:** PuTTY 0.77 or later, with PuTTYgen and Pageant. The jump host (step 9) needs 0.77+.

1. **The CD.** With the PC off: Settings > Storage, the optical drive, `c4pc-1e8a8fa0.iso`. Start it.
2. **Upgrade the disk** (your files and machines kept: `docs/c4ix-install.md`, "Upgrading"). Pick
   "Upgrade C4IX on the IDE disk (keeps your files: asks first)", and type `yes`. It brings
   `/vm/images` up too, which new guests are made from. The CD's `/etc/shadow` comes with it, so
   root is locked again. Then shut it down, empty the optical drive, and start it: the disk's
   menu starts the hypervisor, the control on the LAN, as before.
3. **On the control machine (VM 0)**, in a Terminal:
   - `cat /proc/random` says `strong`. If it says `weak`, VirtualBox gives the PC neither RDSEED
     nor RDRAND, and `sshd on` refuses: tell me.
   - `ifconfig`: VM 0's own address on your LAN (`inet`). The Networks app shows it too.
4. **Your key.** PuTTYgen: Parameters, "EdDSA", curve Ed25519; Generate; "Save private key" (a
   `.ppk`). Keep its window open: the box "Public key for pasting into OpenSSH authorized_keys file"
   is the line you need. Load the `.ppk` into Pageant.
5. **VM 0's server, with a password first.** In VM 0's Terminal: `sshd on`. It asks for root's
   password twice, unseen, makes VM 0's host key and prints its fingerprint (`SHA256:...`), and
   starts the server. `sshd key` prints the fingerprint again any time.
6. **The first login.** PuTTY: Session, VM 0's address, port 22, SSH; Connection > Data,
   "Auto-login username" `root`. Open. PuTTY shows the server's key, `ssh-ed25519 255 SHA256:...`:
   it must be the fingerprint `sshd key` printed. Accept, and give the password. (A login takes a
   while: the 32-bit C4IX does the key exchange and signature in bytecode. Since S5, a CD built
   after it logs in in under a second.)
7. **Keys only.** In that PuTTY session: type `sshd add '` (with the space and a quote), paste
   the public line (a right click), type `'`, Enter. `sshd on -s`: the server again, keys only.
   Log in again: with Pageant
   running, PuTTY uses the key and asks no password.
8. **A guest, bridged.** In the PuTTY session on VM 0:

       vm create s1 0 0 c4ix-text net=lan
       vm up s1
       vm ssh s1 on -s

   (Wait a few seconds after `vm up`, while it unpacks. `c4ix` instead of `c4ix-text` gives it
   the desktop; `vm ssh` works the same.) `vm ssh` gives s1 VM 0's keys -- yours -- and turns its
   server on there, keys only. It prints s1's answers as `s1: ...`, and s1's address on your LAN
   last (`vm net` shows it too). `vm ssh s1 key` is s1's fingerprint. PuTTY to that address,
   port 22, user root: Pageant's key gets in.
9. **A guest inside, through VM 0** (NAT, no forward):

       vm create s2 0 0 c4ix-text
       vm up s2
       vm ssh s2 on -s

   It says `inside (nat 10.4.0.3)`. PuTTY: Session, `10.4.0.3`, port 22; Connection > Proxy,
   type "SSH to proxy and use port forwarding", VM 0's address, port 22, username `root`. Pageant
   answers for both. Or from a login on VM 0: `sshd client` once (VM 0's own key), `vm ssh s2 add`,
   then `dbclient root@10.4.0.3`. Or a forward: `vm forward tcp 2202 s2:22`, then PuTTY to the
   router's address (`vm forward` shows it), port 2202.
10. **Off:** `vm ssh s1 off` from VM 0, `sshd off` on VM 0. Each machine's key is kept for its next
    `on`. VM 0's server, its key and `/etc/rc` are on the disk, so it starts again at every boot
    until `sshd off`.

**Things to know:**
- **C4IX's `sh` quotes as a POSIX shell does** (since 2026-12-11): `ssh host 'cmd "a b"'` passes
  `a b` as one argument, and a key line pasted between `sshd add '` and `'` arrives whole. A
  `'` or `"` left open asks for the rest with `>`, as does an `if` without its `fi`. Since
  2026-12-12 it has the rest of a POSIX shell's language too: `&&`, `||`, `if`, loops, `case`,
  functions, `$(...)`, `$((...))`, here-documents, `>>`, `2>&1`, `export`, `NAME=V cmd`
  (docs/c4ix-design.md §6.1, "The shell: a POSIX shell's language").
- **Every login is root,** over the whole machine, and VM 0's root over every guest. Keys only
  (`-s`) for anything reachable from beyond your LAN; never forward 22 from the internet.
- **Ctrl+C** stops what runs in front; there is no `fg`, `bg` or Ctrl+Z yet (J).
- **RSA keys are refused:** ed25519 only, for you and for the servers.
- **No password through `vm ssh`:** a guest without a key asks for one only at its own screen
  (`vm attach s1`, then `sshd on`; Ctrl+Alt+Home back).

## S5: accelerators

A login spent nearly all its time in the crypto, as c4m bytecode: at 200 MHz a 32-bit password
login took 19 s and a key login 32 s. S5 hands each primitive to the host, as C4IX's own
accelerators (`os/c4ix`, `docs/accel.md` 7) already did for the boot's CRC and inflater. A login now
takes a fraction of a second on every machine. Dropbear's C stays, and runs wherever the machine has
no accelerators, or they are turned off.

### Where the time went

A profile build of Dropbear (never committed: helios `~/gate/ssh5/t/prof.py`) adds each
primitive's and each phase's `__c4_cycles()` to a counter, and logs them as a session ends. Machine
milliseconds at 200 MHz, one session each, accelerators off:

| | 32-bit, password login | 32-bit, key login | 64-bit, password login | 64-bit, key login |
|---|---:|---:|---:|---:|
| X25519, twice (the key pair, the shared secret) | 7,470 | 7,470 | 773 | 774 |
| Ed25519 sign (the host key's signature) | 6,304 | 6,304 | 657 | 660 |
| Ed25519 verify (the client's signature) | | 12,588 | | 1,314 |
| `crypt`, `$5$` (5,000 rounds of SHA-256) | 2,252 | | 3,282 | |
| SHA-256 and SHA-512 blocks, ChaCha20, Poly1305 | 45 | 36 | 46 | 47 |
| **the login, end to end** (helios's clock) | **19.1 s** | **32.1 s** | **4.5 s** | **2.6 s** |

A 1 MB scp, in machine milliseconds of the session's own crypto:

| | 32-bit | 64-bit |
|---|---:|---:|
| chacha20-poly1305: ChaCha20 / Poly1305 | 1,486 / 3,027 | 2,761 / 385 |
| aes256-ctr with hmac-sha2-256: AES blocks / SHA-256 blocks | 3,871 / 3,136 | 4,709 / 4,226 |

So the key exchange and the host key's signature were nearly all of a 32-bit password login, the
`$5$` check most of the rest, and a key login added the client signature's check, the biggest
single piece. At 64 bits the order was the same, smaller, but the `$5$` check came first: a 64-bit
c4m masks every 32-bit result. (A first login also shares the machine with the boot's unpacking,
which `--no-osaccel` makes slow too; the timings wait for it.)

### The operations

One set for SSH and TLS (`docs/c4ix-tls.md`, H2): each is a primitive, not a protocol, so
libtomcrypt, curve25519.c, the libc's `crypt` and libtls's BearSSL call the same numbers.
They are in the `c4ix` module after libarc's two. `src/c4ix/include/c4ix_accel.h` documents each
one's arguments; `src/c4ix/accel.mjs` has them on the page, `src/c4pc/cxcrypt.c` natively (listed in
`accel.c`).

| op | macro | what | its caller here |
|---|---|---|---|
| 2 | `cx_sha256` | SHA-256's compression of n 64-byte blocks into the state | libtomcrypt `sha256_compress`; `crypt`'s `$5$` |
| 3 | `cx_sha512` | SHA-512's, n 128-byte blocks | `sha512_compress`; `crypt`'s `$6$` |
| 4 | `cx_chacha20` | ChaCha20's keystream (RFC 8439) over whole blocks, a 32- or 64-bit counter; stops before a counter would wrap | `chacha_crypt` |
| 5 | `cx_poly1305` | Poly1305's whole blocks into the accumulator, poly1305-donna's 26-bit limbs, the same limbs as its C | `_poly1305_block` |
| 6 | `cx_aes` | AES encryption of n blocks with FIPS-197's round keys (10, 12 or 14 rounds) | `rijndael_ecb_encrypt` |
| 7 | `cx_x25519` | RFC 7748's X25519 | `dropbear_curve25519_scalarmult` |
| 8 | `cx_ed25519_base` | the encoding of [s]B | the key pair's public key, a signature's R |
| 9 | `cx_ed25519_check` | the encoding of [s]B - [h]A from A's, or -1 where A is no point | `dropbear_ed25519_verify` |
| 10 | `cx_aes_ctr` | AES in CTR mode over whole blocks, a big-endian 128-bit counter incremented before each block (libtomcrypt's) or after (NIST's, mbedTLS's) | `ctr_encrypt` (aes128-ctr, aes256-ctr) |

- **Each gives the same bytes as the C it stands in for.** Poly1305 leaves the very limbs the C
  would. ChaCha20 stops where `chacha_crypt` would refuse. `cx_ed25519_check` finds a key no point
  exactly where TweetNaCl's `unpackneg` does (y at or above p, or no x).
- **Hooks at the lowest point**, patch `0005-c4ix-accel`. The compression's, block's, mode's or
  scalar multiply's function asks `cx_find()` first and returns after the operation, or runs its
  own C. What stays C: `rijndael_setup`, HMAC, the hashes' padding, the AEAD's framing, CTR's part
  blocks, and Ed25519's hashing and its reductions mod L.
- **The libc's `crypt`:** musl's `processblock` for `$5$` and `$6$` asks too
  (`src/c4ix/libc/crypt.c`, `musl/patches/0002-c4ix-sha-accel.patch`).
- **Asked each time:** `cx_find()` before each piece of work, so the switch (`--no-osaccel`,
  `&osaccel=0`, the desktop's Settings, `cx_os()`) takes effect at once.

### Constant time

Nothing in either implementation branches on a secret or looks a table up with one.
- **The field mod 2^255 - 19, natively:** TweetNaCl's, as Dropbear's curve25519.c has it: 16 limbs
  of 16 bits in 64-bit integers, swaps by mask, a ladder of fixed length.
- **On the page:** int32 arithmetic only. No BigInt, whose speed follows the value. No `>>> 0`,
  whose value can leave V8's small integers. Every sum is truncated with `| 0` or bounded below 2^31
  by construction:
  - the field is 17 limbs of 15 bits in an `Int32Array`. A product of two limbs, below 2^32, goes
    as `Math.imul` gives it into two columns, its low 15 bits and the rest. 2^255 folds in as 19.
    Differences add 2p first, so nothing is negative.
  - Poly1305's 58-bit sums are made in 13-bit digits, each product of 13- and 15-bit halves (below
    2^30) split into two digits.
  - SHA-512's 64-bit sums go 16 bits at a time, as tweetnacl-js does.
- **AES** looks nothing up. SubBytes is computed four bytes a word: the inverse in GF(2^8) as
  x^254 by eleven multiplications, then the affine map. That costs speed (below). The key schedule
  stays libtomcrypt's C, once a key.
- **Branches that remain** are on public values only: a loop's bounds, a verification's key and
  result, a block counter.

### Tests

- **`make test-dropbear`:**
  - `libjs/tests/cxcrypt.mjs`: the page's operations on a machine of plain memory, 1,307 checks.
    Against node's crypto: SHA-2 at many lengths and in two calls; ChaCha20 with a counter about to
    wrap, in place, and its 64-bit counter across 2^32; AES-128/192/256 and FIPS-197 C.3; AES-CTR
    both ways round, across a carry and a wrap; X25519's RFC 7748 vectors and its 1,000 iterations;
    Ed25519's public keys, R and checks against node's signatures. Poly1305 against a BigInt one
    (the test's only BigInt).
  - `dbkat -C`, the known answers with the accelerators off (Dropbear's C), then `dbkat` with them
    on: both are `dbkat.txt`'s lines, at 32 and 64 bits.
  - `dbkat -x 6`: random inputs through every primitive as Dropbear calls it, off and then on, the
    same bytes. SHA-2 and HMAC in pieces; AES-128 and -256 CTR across a counter's carry; ChaCha20's
    64-bit counter across 2^32 and a 32-bit one run to its end; Poly1305 in three
    pieces and all ones; a chacha20-poly1305@openssh.com packet sealed and opened; X25519 and Ed25519
    key pairs, signatures, checks and refusals (three rounds). Then `crypt`'s `$5$` and `$6$`
    against OpenSSL's answers, both ways.
  - `DB_LIBJS=1` runs the 32-bit session on libjs too.
- **A whole login's bytes** (helios `~/gate/ssh5/t/transcript.sh`). Test-only builds seed
  Dropbear's PRNG from a fixed string (`seedpatch.py`): C4IX's dropbear, and gcc's `dbclient` on
  helios. The client logs in with a key, then a password (both chacha20-poly1305), then the key over
  aes256-ctr and hmac-sha2-256, through a proxy that keeps each direction's bytes. With the
  accelerators and without, every byte is the same: on c4pc-host, c4pc-host64w and libjs, and
  libjs's are c4pc-host's. (The 64-bit bytes differ from the 32-bit ones: Dropbear's PRNG hashes an
  `unsigned int`, 8 bytes there.)
- **`make test-ssh`, `test-sshd` and `test-c4pc-ssh`** as before, now with the accelerators.

### Timing at 200 MHz

**A login, and a 1 MB scp each way** (helios's clock, OpenSSH's ssh and scp on helios, C4IX at
`-hz 200` with the MMU, `~/gate/ssh5/t/login.sh`). Before is the same build with `--no-osaccel`.
Each scp is a connection of its own, its key login included.

| | c4pc-host (32-bit) | c4pc-host64w (64-bit) | libjs (32-bit, node) |
|---|---|---|---|
| password login | 19.1 s → **0.42 s** | 4.5 s → **0.31 s** | 38.2 s → **0.74 s** |
| key login | 32.1 s → **0.18 s** | 2.6 s → **0.17 s** | 64.2 s → **0.18 s** |
| scp to, chacha20-poly1305 | 36.4 s → 0.73 s | 5.7 s → 0.76 s | 72.6 s → 1.90 s |
| scp from, chacha20-poly1305 | 36.2 s → 0.70 s | 5.6 s → 0.70 s | 70.6 s → 2.58 s |
| scp to, aes256-ctr | 38.4 s → 1.61 s | 11.2 s → 1.55 s | 72.7 s → 2.85 s |
| scp from, aes256-ctr | 37.9 s → 1.59 s | 11.1 s → 1.54 s | 71.9 s → 1.92 s |

Without the login, a megabyte went at 0.24 MB/s with chacha20-poly1305 and 0.16 MB/s with
aes256-ctr at 32 bits; now 1.8 and 0.7 MB/s. What is left is Dropbear's own C for each packet, and
the host's AES (below).

**Through the hypervisor** (`make test-c4pc-ssh`, QEMU KVM c4pc, S4's table before):

| | c4pc.elf (32-bit) | c4pc64.elf (64-bit) |
|---|---|---|
| `vm ssh b on -s` | 11.1 s → **1.3 s** | 9.7 s → **1.3 s** |
| ssh b (NAT, `vm forward`) | 41.2 s → **0.2 s** | 34.5 s → **0.2 s** |
| ssh VM 0 | 44.9 s → **0.2 s** | 39.2 s → **0.3 s** |
| dbclient VM 0 → b | 81.9 s → **0.8 s** | 74.5 s → **0.8 s** |
| ssh -J VM 0 b | 87.3 s → **0.3 s** | 77.7 s → **0.2 s** |

The whole test took 706 s, from 1,110 s. `make test-ssh`'s login and command: 0.8 s at 32 bits
(19.1 s before) and 0.5 s at 64 (5.0 s); `make test-sshd`'s `sshd on -s`: 0.8 s (8.0 s and 1.4 s).

**Each primitive** (`dbbench`, machine cycles; before is S0's table):

| | 32-bit | 64-bit |
|---|---|---|
| X25519 | 0.88 G → **836** | 0.18 G → **749** |
| Ed25519 key pair | 1.25 G → **24 k** | 0.13 G → **64 k** |
| Ed25519 sign, 100 bytes | 1.26 G → **8.1 M** (40 ms: the reduction mod L, in C) | 0.13 G → **1.4 M** |
| Ed25519 verify | 2.51 G → **2.4 M** | 0.26 G → **0.2-0.75 M** (runs differ) |
| SHA-256 | 503 → **33** cycles a byte | 704 → **56** |
| SHA-512 | 4,937 → **16** | 316 → **29** |
| HMAC-SHA-256 | 509 → **33** | 713 → **49** |
| AES-128-CTR | 572 → **0.3** cycles a byte | 692 → **1.1** |
| AES-256-CTR | 765 → **0.3** | 931 → **0.4** |
| chacha20-poly1305 | 853 → **1.7-2.5** | 524 → **3.0-3.2** |

**What they cost the host**, which the machine does not see (one cycle each):

| | native (c4pc, helios's gcc -O2) | the page (node 26) |
|---|---|---|
| SHA-256 | 149 MB/s | 65 MB/s |
| SHA-512 | 170 MB/s | 12 MB/s |
| ChaCha20 | 371 MB/s | 34 MB/s |
| Poly1305 | | 40 MB/s |
| AES-256 (CTR) | 1.3 MB/s | 1.3 MB/s |
| X25519 | 1.1 ms | 3.3 ms |
| Ed25519 [s]B | 1.8 ms | 4.6 ms |

AES is the slow one: its S-box computed, for constant time, rather than looked up. PuTTY prefers
aes256-ctr, so a PuTTY session moves about a megabyte a second at best; OpenSSH prefers
chacha20-poly1305.

### What else it took

- **`write` sets `errno`** (`src/c4ix/lib/libc4ix.c`, `libc/unix.c`). C4IX's `write` was
  libc4ix's bare system call, so a -1 left `errno` as the call before it had it. Dropbear writes to
  non-blocking sockets and ptys, and takes anything but `EAGAIN` as a broken connection. With the
  accelerators it sends fast enough to fill a connection's send ring, and an scp from a libjs
  machine ended with "Error writing: No such file or directory" (a stale `ENOENT`). A big paste into
  a pty could do the same. Now libc4ix's `write` calls a hook for its -1, which libc names from a
  constructor: `EAGAIN` with `O_NONBLOCK`, `EINTR` when a handler cut it short (and since 2026-12-17
  `ECONNRESET` or `EPIPE` for a connection that is over: S2's "A client that goes without logging
  in"). A program of libc4ix
  alone, and the bare libc (`bareu.c`), are unchanged. `ptytest` fills a terminal to check it.
- **The 64-bit disk** (`.c4pc/disk64.tar`) follows libtomcrypt's, libtommath's and musl's files too.
- **Found, then fixed in c4lc (2026-12-11):** at 64 bits, `++` of an `unsigned int` at 2^32 - 1
  stored 0 but gave 2^32 as its value. So libtomcrypt's own ChaCha20 never carried its 64-bit
  counter into the high word there, and never reported a 32-bit counter's wrap (only after 2^32
  blocks, 256 GB, in one packet; the accelerator was right). c4lc and c4fc now cut the value
  (docs/c4lc-design.md 14.1, `src/tests/c4lc_u32.c`), and `dbkat -x` crosses 2^32 at both sizes.

### What is left

- **For TLS:** GHASH (GCM is not in this Dropbear), P-256 and P-384, modexp; and mbedTLS's callers
  (`docs/c4ix-tls.md`).
- **A faster constant-time AES:** a bitsliced one (as BearSSL's `aes_ct`) would be many times the
  computed S-box's speed.
- **Ed25519's scalars mod L** stay C: 40 ms of a 32-bit signature, 7 ms at 64.
- **The post-quantum key exchanges** (sntrup761, ML-KEM-768) stayed off then; S8 turned them on,
  with no accelerator of their own (S8's timing).

## S6: scp and port forwarding

Files copied to and from a C4IX machine, and TCP carried through its SSH server, both ways. The
plan's decision 7 holds: forwarding is on, a remote forward opens on the machine's loopback
alone, and a key can be kept from forwarding with `no-port-forwarding`.

### scp

Dropbear's scp has been in `/bin` since S3 (one more name for `dropbearmulti`). At the server's
end it is what a client's `scp` asks for: Dropbear runs `sh -c 'scp -t PATH'` (a copy in) or
`scp -f PATH` (a copy out) on the login's shell, and that needs nothing more of C4IX than its
shell. S6 checks it and adds:
- **C4IX's own scp, as a client**, runs the client as `/bin/dbclient`, where the images put it
  (`DROPBEAR_PATH_SSH_PROGRAM`; upstream's is `/usr/bin/dbclient`, which C4IX has not). From VM 0:
  `scp FILE root@10.4.0.2:/tmp/` and `scp root@10.4.0.2:/tmp/FILE .`, with VM 0's own key
  (`sshd client`; `vm ssh NAME on` or `add` gives it to NAME). The first time, `dbclient -y
  root@10.4.0.2 true` accepts the guest's host key into `/root/.ssh/known_hosts`, since scp cannot
  ask.
- **Its progress meter** (`PROGRESS_METER`): a line that counts up, shown when scp's output is the
  terminal in front (a PuTTY session); nothing in a script or with `-q`.
- **There was no sftp server** until S7 (below). Before it, OpenSSH's `scp`, which uses SFTP
  since 9.0, needed `-O` for the scp protocol, and PuTTY's `pscp` fell back to SCP by itself
  (`-scp` says so at once). Both work either way now.

**From your PC with PuTTY's pscp** (in the folder PuTTY is installed in, or with it on `PATH`; Pageant
running with your key, as for a login):

    pscp -scp -P 22 notes.txt root@192.168.1.57:/root/
    pscp -scp -P 22 root@192.168.1.57:/root/notes.txt C:\Users\you\Desktop\

(`192.168.1.57`: the machine's address, which `vm net` on VM 0 shows; `-P 2201` and the PC's
address for a guest inside reached through `vm forward tcp 2201 NAME:22`.) `pscp -scp -r` copies a
folder. pscp asks to accept the host key the first time, as PuTTY does: it must be `sshd key`'s
fingerprint.

**From Linux or macOS:** `scp -O FILE root@ADDRESS:/root/`, and `-P PORT` for a forward.

### Port forwarding

Dropbear's TCP forwarding is on at both ends (`localoptions.h` says so now rather than leaving it to
upstream's defaults); forwarding Unix sockets is off, since C4IX has none.

- **A local forward** (`ssh -L LOCALPORT:HOST:PORT`, PuTTY's "Local"): a connection to your
  computer's LOCALPORT is made from the machine to HOST:PORT. HOST is as the machine sees it:
  `127.0.0.1` is the machine itself, and from VM 0, `10.4.0.N` is a guest inside, whose services
  need no `vm forward` then. S4's jump host is this too.
- **A remote forward** (`ssh -R PORT:HOST:HOSTPORT`, PuTTY's "Remote"): the machine listens on PORT,
  and each connection to it is made from your computer to HOST:HOSTPORT. **It listens on the
  machine's loopback alone,** `127.0.0.1:PORT`, whatever address the client asks for: `sshd on`
  starts `dropbear` without `-a`, so Dropbear binds it to the loopback, and PuTTY's "Remote ports do
  the same" changes nothing. So only programs on the machine itself reach it; never another
  machine on its LAN.
- **Keys kept from forwarding:** a key's line in `/root/.ssh/authorized_keys` can begin with
  options, as OpenSSH's do. `no-port-forwarding` refuses that key both kinds of forward, and
  `restrict` refuses forwards and a terminal; the key still logs in, runs commands and copies with
  scp. `sshd add` takes the options before the key, the line quoted:

      sshd add 'no-port-forwarding ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI... backup@pc'

  It refuses an option this Dropbear does not take (`from=` for one), since Dropbear would then
  refuse the key; it takes `no-port-forwarding`, `no-agent-forwarding`, `no-X11-forwarding`,
  `no-pty`, `restrict`, `command="..."`, `permitopen="..."` and `permitlisten="..."`. The same key
  again with other options takes the old line's place. `vm ssh NAME on` and `add` give a key's
  options with it (the line in single quotes at NAME's shell); a key whose options have a `'` in
  them, or would not fit a console line, is left out with a message, never given without them.

**The kernel's part.** C4IX's TCP took a connection for a listening port without looking at the
address the socket was bound to (`net.c`, `tcp_listener`): a socket bound to `127.0.0.1` answered
on the LAN address too, so `-R`'s loopback bind meant nothing. A listener bound to an address now
takes only connections made to that address; bound to any (`0.0.0.0`), as `httpd`, `ftpserver` and
Dropbear's own port 22 are, it takes them all as before. A UDP socket bound to an address takes
only datagrams sent to it (and, bound to the machine's own address, its broadcasts too). A
connection to the LAN address on a loopback-only port is refused (a reset), as on Linux.

`netstat` (and System Monitor's Network tab) shows a listener's bound address now: `ssh -R`'s
is `127.0.0.1:PORT`, a server's on any address `*:PORT`. The kernel's socket list grew a ninth word
for it, `NS_LIP`, as `NETCTL` 4; `NETCTL` 3 still gives the eight words for programs built before.

**With PuTTY** (Connection > SSH > Tunnels, before you Open, or in a running session's Change
Settings):

1. **A guest's web server through VM 0** (`httpd` on b, inside at 10.4.0.2, with no `vm
   forward`). Session: VM 0's address, port 22. Tunnels: Source port `8080`, Destination
   `10.4.0.2:80`, Local, Add. Open and log in. Your browser at `http://localhost:8080/` is b's
   httpd. The same on b itself (PuTTY to b): Destination `127.0.0.1:80`.
2. **Your PC's service, to the machine.** Tunnels: Source port `9000`, Destination
   `localhost:8000` (a server on your PC), Remote, Add. On the machine, `nc 127.0.0.1 9000` (or
   anything that connects to `127.0.0.1:9000`) reaches your PC's port 8000. From any other machine
   port 9000 is refused.

OpenSSH: `ssh -L 8080:10.4.0.2:80 root@VM0` and `ssh -R 9000:localhost:8000 root@MACHINE`; `-N` for
a forward with no shell.

**What forwarding gives a login** (plan section 5): a local forward reaches whatever the machine
reaches -- other guests' services, the router at 10.4.0.254, your LAN -- but every login is root
already, with `nc` there, so it adds little. A remote forward never publishes a service on the
LAN. Give a key that should only run a backup or copy files `no-port-forwarding` (or `restrict`).

### utmp, who and last

Not done: optional in the plan, and left. Dropbear's are off (`config.h`'s `DISABLE_UTMP` and the
rest), C4IX's libc has no `utmp.h`,
and with every login root a record of logins says little more than Dropbear's log does
(`/var/log/dropbear`: each login, its key's fingerprint or password, and where from). They belong
with real users (U).

### The test (`make test-c4pc-ssh6`)

QEMU with KVM under c4pc.elf and c4pc64.elf, S4's PC (`src/c4pc/tests/c4pc-ssh6-test.py`): VM 0, b
inside (10.4.0.2, through `vm forward tcp 2201 b:22`) with `httpd` serving `/tmp/www`, and c
bridged at its own lease. Two keys from helios's `ssh-keygen`: the host's, and a limited one put on
VM 0 as `no-port-forwarding ssh-ed25519 ...` and given to b by `vm ssh b on -s`.

| | the checks |
|---|---|
| `sshd add` | `from="..."` refused (Dropbear would refuse the key); `restrict` then `no-port-forwarding`: one line, the second's options; the same again: there already |
| `vm ssh` | b gets the limited key with its option |
| scp, helios's | `scp -O` a 1 MB file to b: `crc32` at b is helios's; back: the same bytes |
| scp, C4IX's | VM 0 → b `/bin/dropbearmulti` (crc32 the same at both), b → VM 0 the 1 MB file (its CRC helios's) |
| `ssh -L` | to b's own `127.0.0.1:80`: httpd's 1 MB through it, the same bytes; through VM 0 to `10.4.0.2:80`: b's page |
| `ssh -R` | `-R 0.0.0.0:8080` to c: `netstat` there says `127.0.0.1:8080`; `nc 127.0.0.1 8080` in c reaches helios's listener; `nc LEASE 8080` in c, and helios to c's lease port 8080, get nothing, and the listener sees no connection |
| the limited key | logs in, runs a command, copies with scp; its `-R` is refused (`ExitOnForwardFailure`), its `-L`'s connection closed with nothing ("administratively prohibited"); the other key's `-R` at b is taken |

### Timing

QEMU with KVM on helios, the 32-bit C4IX in each (S5's accelerators); helios's clock.

| | c4pc.elf | c4pc64.elf |
|---|---|---|
| `scp -O` 1 MB helios → b (a key login included) | 0.8 s | 0.7 s |
| `scp -O` 1 MB b → helios | 0.8 s | 0.8 s |
| C4IX's scp, VM 0 → b, 858 KB (`/bin/dropbearmulti`) | 1.9 s | 2.3 s |
| C4IX's scp, b → VM 0, 1 MB | 1.8 s | 1.8 s |
| 1 MB from b's httpd through `ssh -L` | 2.6 s | 2.6 s |

C4IX's own scp is slower than helios's, since VM 0 does the client's half in bytecode too.

## S7: sftp

SFTP is what WinSCP, PuTTY's `psftp`, FileZilla and OpenSSH's `sftp` speak, and what OpenSSH's
`scp` speaks too since 9.0. The server end is OpenSSH's `sftp-server`, a small program apart from
the rest of OpenSSH, which Dropbear runs when a client asks for the `sftp` subsystem. Since S7,
C4IX has it as `/bin/sftp-server`, and every machine whose sshd is on (`sshd on`, `vm ssh NAME
on`) serves SFTP: there is nothing else to turn on.

### The source

OpenSSH portable 10.6p2, `third_party/openssh` (`README.c4` there says what is in it):
- **Checked:** the tarball from `cdn.openbsd.org`, its SHA-256
  `9ae44872090cf2f06b3cf9ff147e7f16f309671340763ed2f99248398ae29d5b` (the release notes publish it
  as `muRIcgkM8vBrPPn/FH5/FvMJZxNAdj7S+ZJIOYrinVs=`), which `tools/sftp-vendor.sh` checks again
  each time it runs, and its signature by Damien Miller's key
  (`7168 B983 815A 5EEF 59A4 ADFD 2A3F 414E 7360 60BA`, the mirror's `RELEASE_KEY.asc`).
- **Taken from it:** what a host build of `sftp-server` alone linked (`configure --without-openssl
  --without-zlib`, `make sftp-server` with a link map), as Dropbear's vendoring does: its own four
  units, the 16 members of `libssh.a` and 13 of `libopenbsd-compat.a` it pulled in, five more
  openbsd-compat units that glibc made unneeded on the host and C4IX's libc does not (`strlcpy`,
  `strlcat`, `reallocarray`, `setresuid`/`setresgid`, `strptime`), the headers `gcc -MM` finds for
  them, and `LICENCE`. 38 units and 45 headers, 0.8 MB of the 2.4 MB tarball. No ssh, sshd,
  client or crypto.
- **This tree's own:** `config.h` (configure's answers on Linux, less what C4IX's libc has not,
  each such line left as a `C4IX:` comment), `c4ix/` and `patches/`:
  - `c4ix/compat.c`: `ppoll` (`poll` under the mask), `strsignal`, `explicit_bzero` (a `memset`,
    which c4lc never drops), and the helpers of the patches below;
  - `c4ix/include/`: empty `util.h` and `nlist.h`, which configure makes, and an empty
    `arpa/nameser.h`.

| patch | why |
|---|---|
| `0001-fmt-scaled-constants` | `fmt_scaled`'s table of 1024's powers as numbers: c4lc folds no `long long` product in a static initializer at 32 bits ("initializer must be an integer constant") |
| `0002-c4ix-positions` | libc's `off_t` is the word, so at 32 bits `lseek(fd, off, ...)` would cut a 64-bit SFTP offset to its low word, and read or write at the wrong place. The reads', writes' and `copy-data`'s seeks go through `c4ix_seek`: the word's `lseek` when it holds the offset, else `SYS_LSEEK64` (docs/c4ix-lfs.md), which a kernel without `C4IX_LFS` refuses past 2 GB. `truncate` to a size a word cannot hold is refused (`EFBIG`) |
| `0003-c4ix-owner` | a change of owner to anyone but root is refused, Permission denied: libc's `chown` takes any owner and changes nothing, since C4IX keeps none (before U) |

### What C4IX's libc gained

- **`statvfs` and `fstatvfs`** (`sys/statvfs.h`, `posix.c`): a disk's size, free blocks and inodes
  from the kernel's `SYS_STATFS` (what `df` prints), the RAM filesystem's from `/proc/meminfo` (the
  kernel heap). `fstatvfs` knows a directory's filesystem and a file's not on a disk; a disk's
  other files give `ENOSYS`, since C4IX's `stat` does not say which disk.
- **`readv` and `writev`** (`sys/uio.h`): each buffer in turn, stopping at a short one.
  (`struct iovec` is there too, guarded as `sys/socket.h`'s is.)
- **`netinet/in_systm.h`**: BSD's `n_short`, `n_long`, `n_time`.

### The build

`tools/sftp-build.sh BITS LIBC OUT OBJDIR`, after `tools/db-build.sh`: every unit `-O -conforming
-fno-builtin` by its path in the repository, compiled again only when the tree, libc's headers or
the compiler changed. 452 KB at 32 bits (466 KB on the images, built `-g`) and 803 KB at 64
(OpenSSH's own on helios, gcc `-O2`: 586 KB with its debug information).

- **The images:** `/bin/sftp-server` on the 32-bit disk (`build-images.sh`), the 64-bit disk
  (`disk64.sh`), and c4pc's disk from this tree (the Makefile's `.c4pc/disk.tar`).
- **Dropbear** (`localoptions.h`): `DROPBEAR_SFTPSERVER 1`, `SFTPSERVER_PATH "/bin/sftp-server"`.
  It runs it as it runs any command, through the login's shell, so a key's forced command
  (`command="..."`) takes its place as it would any other's.

### Users, modes and times

C4IX has no users yet (U), so:
- **Every file is root's:** `ls -l` says `root root` (uid and gid 0), WinSCP's Owner and Group
  columns `root`. The `users-groups-by-id` extension names uid 0 and gid 0 `root`.
- **A change of owner** to root (`chown 0`, `chgrp 0`) is taken, and changes nothing; to anyone
  else it is refused, "Permission denied" (patch 0003).
- **Permissions** are kept: `chmod 600` (WinSCP's Properties, `sftp`'s `chmod`) shows as
  `-rw-------` after. C4IX checks none of them (every login is root), as on any Unix for root.
- **Times are dates** (basics F2, and the image's date; docs/c4ix-files.md).
  - Files written in C4IX have the date they were written. A disk's files have their inodes'
    times.
  - The system's own files (`/bin`, `/etc`, `/usr`) have the image's date: when the root
    archive's contents last changed.
  - A "preserve timestamp" upload (WinSCP's default, `put -p`) keeps the file's time
    (SETSTAT, `utimes`).
  - So WinSCP's synchronising can compare times.
  - The write counter that b4ke orders its steps by is still there, beside the times (stat's
    `ST_MTIME`). It never reaches a client.
- **Sizes past 2 GB** at 32 bits: a file there shows as 2 GB less a byte (libc's `stat` is the
  word's; docs/c4ix-lfs.md, "Not yet"). Reading one at an offset past 2 GB goes to the kernel whole
  (patch 0002). RAM files are a word long, so an upload past 2 GB fails there.

### The extensions

What 10.6p2's server offers, and what each does on C4IX. (`sftp -vvv` lists the ten helios's
10.2p1 client knows; `home-directory` is offered too.)

| extension | on C4IX |
|---|---|
| `posix-rename@openssh.com` 1 | works: `rename` by path (since c4ix-rename). Across two disks, or a disk and RAM, it fails (`EXDEV`): C4IX's `mv` copies then, the SFTP server does not |
| `statvfs@openssh.com` 2 | works: `df` in `sftp`, WinSCP's "Space available" (new in libc) |
| `fstatvfs@openssh.com` 2 | a directory's, or a file's in RAM; **refused for a disk's file**, "Operation unsupported" |
| `hardlink@openssh.com` 1 | works (`ln` in `sftp`): a second name in the same directory tree; across disks it fails |
| `fsync@openssh.com` 1 | works: every disk's dirty blocks written (C4IX's `fsync` is `sync`) |
| `lsetstat@openssh.com` 1 | as `setstat`: C4IX's links have no modes of their own, so a link's is its target's |
| `limits@openssh.com` 1 | works: 256 KB packets, 256 KB reads, open handles from `getrlimit` |
| `expand-path@openssh.com` 1 | works: `~` is `/root` |
| `copy-data` 1 | works (WinSCP's remote copy, `sftp`'s `cp`): the server copies, nothing crosses the network |
| `home-directory` 1 | works: `/root` |
| `users-groups-by-id@openssh.com` 1 | works: 0 is `root`; any other none |

And of SFTP's own requests:
- **`SYMLINK`** makes a symbolic link (see [c4ix-files.md](c4ix-files.md)): `ln -s` in `sftp`,
  WinSCP's "Link" with Symbolic ticked. OpenSSH's client sends the two paths the other way
  round from the draft; its server takes them the same way, so `ln -s TARGET NAME` does what
  it says.
- **`READLINK`** gives a link's target, so `ls -l` in WinSCP shows where a link points.
- Everything else (open, read, write, close, `stat`, `lstat`, `fstat`, `setstat`, `fsetstat`,
  `opendir`, `readdir`, `remove`, `mkdir`, `rmdir`, `realpath`, `rename`) works.

### Using WinSCP and psftp

On your PC, against a C4IX machine whose sshd is on (S4's steps: `sshd on` on VM 0, `vm ssh NAME
on` for a guest), with the same key or password PuTTY logs in with. A CD built after S7 has
`/bin/sftp-server`; `ls /bin/sftp-server` on the machine says so.

**WinSCP:**
1. New Site. **File protocol: SFTP** (not SCP). Host name: the machine's address; port 22 (or the
   router's address and the `vm forward` port for a guest inside). User name `root`.
2. A key: Advanced > SSH > Authentication, "Private key file", your `.ppk` (WinSCP uses Pageant by
   itself when it runs). A password: type it in the Password box, or leave it empty to be asked.
   A keys-only machine (`-s`) takes no password.
3. Login. The first time WinSCP shows the server's `ssh-ed25519 255 SHA256:...`: it must be `sshd
   key`'s (or `vm ssh NAME key`'s). Accept ("Accept" keeps it, as PuTTY does).
4. The right-hand panel is the machine, starting in `/root`. Drag files both ways; F7 makes a
   folder, F2 renames, F8 deletes (a folder with what is in it), Properties (F9) changes the
   permissions.

- **Owner and group** say `root`; changing them to anyone else is refused.
- **Uploads with "Preserve timestamp"** (Preferences > Transfer, on by default) keep the file's
  time.
- **WinSCP's own "Calculate checksum"** asks for an extension OpenSSH's server does not have, and
  says so; `crc32 FILE` in a PuTTY session is C4IX's.
- **Symbolic links** (New > Link with "Symbolic link" ticked) are refused.
- **Dates** are real (above), so its synchronising can compare them. The
  machine needs a date for that (the world window, or `sntp`).
- **A shell:** "Open in PuTTY" (Ctrl+P). WinSCP's own Console opens a second session with a
  shell that answers as Linux's does; it is untried with C4IX's `sh`.

**psftp** (in PuTTY's folder, or on `PATH`; Pageant running for a key):

    psftp -P 22 root@192.168.1.57

The first time it asks to accept the host key, as PuTTY does. Then, at `psftp>`:

    pwd                       (/root)
    ls                        (the files, root's, with their dates)
    put notes.txt             (to /root/notes.txt)
    get notes.txt copy.txt
    mkdir docs
    mv notes.txt docs/notes.txt
    del docs/notes.txt
    rmdir docs
    quit

`psftp -b FILE` runs a file of those; `-be` keeps going after an error. `pscp` (S6) uses SFTP by
itself now; `-scp` still picks the scp protocol.

**From Linux or macOS:** `sftp root@ADDRESS` (`-P PORT` for a forward), and `scp` without `-O`.

### The test (`make test-c4pc-sftp`)

QEMU with KVM under c4pc.elf and c4pc64.elf, S6's PC (`src/c4pc/tests/c4pc-sftp-test.py`): VM 0, with
`sshd on` (passwords and keys), and b inside (10.4.0.2, through `vm forward tcp 2201 b:22`) with
`vm ssh b on -s` (keys only). helios's `ssh-keygen` key on VM 0 (`sshd add`) and so on b; root's
password, for the test, a `$5$` line in each one's `/etc/shadow`. OpenSSH's `sftp -b` (helios's
10.2p1), on VM 0 and then on b:

| | the checks |
|---|---|
| the start | `pwd` is `/root`; `ls -l /` names the owner and group `root` (`users-groups-by-id`) |
| a small file | `mkdir /tmp/s7`, `put` 64 KB, `ls -l` (65536 bytes, root's), `rename` (posix-rename), `get`: `crc32` there is helios's, and the same bytes back |
| a bigger one | `put` 4 MB, its `crc32` there helios's; `get` it back, the same bytes |
| the rest | `chmod 600`: `ls -l` says `-rw-------`; `df` (statvfs) gives a size; `ln` (hardlink) a second name with the same bytes; `ln -s` refused; `chown 0` and `chgrp 0` taken, `chown 1000` refused |
| the end | `rmdir` of the directory with files in it refused ("Failure"); `rm` each file, `rmdir`: gone from `ls /tmp` |
| passwords | `sftp` with root's password alone: VM 0 takes it; b (keys only) refuses, never asking |

The server's extensions as `sftp -vvv` reports them go to `.c4pc/sftp-test/*/extensions.txt`.
And `make test-ssh` (S2), on c4pc-host and c4pc-host64w, puts a file with `sftp` and gets it back:
that is the 64-bit C4IX's `sftp-server` (the 64-bit disk's), which the QEMU PC does not run.

### Timing

QEMU with KVM on helios, the 32-bit C4IX in each (S5's accelerators); helios's clock, from a
run with helios quiet (a first run, beside other sessions' gates, took up to 1.6 times as long).

| | c4pc.elf | c4pc64.elf |
|---|---|---|
| `sftp -b` login, `pwd` and `ls -l /` (a key) | 0.4 s on VM 0, 0.3 s on b | 0.3 s, 0.3 s |
| `put` 4 MB | 1.4 s on VM 0, 1.0 s on b | 1.2 s, 0.8 s |
| `get` 4 MB | 1.3 s on VM 0, 1.0 s on b | 1.2 s, 0.8 s |

About 3-5 MB/s, faster than S6's `scp -O` (1 MB in 0.7-0.8 s), since `sftp` keeps several
requests in flight.
VM 0 is slower than b: its SSH server shares the machine with the hypervisor's control work.

### Files

- `third_party/openssh/`: the vendored tree, `FILES`, `config.h`, `README.c4`, `c4ix/`, `patches/`.
- `tools/sftp-vendor.sh`, `tools/sftp-build.sh`, `src/c4pc/tests/test-c4pc-sftp.sh` and
  `c4pc-sftp-test.py` (`make test-c4pc-sftp`); the sftp check in `src/c4pc/tests/test-ssh.sh`.
- libc: `include/sys/statvfs.h`, `include/sys/uio.h`, `include/netinet/in_systm.h`, `posix.c`.
- Helios `~/gate/s7/`: the host build's configure and link map (`~/dl/openssh/host`), the scripts
  and the logs.

## S8: post-quantum key exchange

OpenSSH 10 warns when a connection's key exchange is not post-quantum ("This session may be
vulnerable to 'store now, decrypt later' attacks"). Dropbear has both of OpenSSH's hybrids,
mlkem768x25519-sha256 (OpenSSH 10's first choice) and sntrup761x25519-sha512, and S0 left them
off because c4lc built them wrong. They are on now, and OpenSSH connects to C4IX without the
warning, at 32 and 64 bits.

### What stopped them

Each KEM was held to gcc's answers on fixed inputs (helios `~/gate/sshpq/kat/`): `pqt.c` runs
sntrup761.c's own functions (its cryptoint helpers, `uint32_divmod_uint14`, Encode and Decode,
encryption, rounding), `mlkt.c` libcrux's ML-KEM-768 on a fixed random stream, each digested at
every step, by gcc -m32 and -m64 and by c4lc on c4m and c4m32.

- **sntrup761 at 32 bits:** `uint32_divmod_uint14` divides `0x80000000 / m`. C makes that literal
  an `unsigned int`; c4's rule kept a hex literal a signed int, -2^31 here, so every quotient was
  wrong. Key generation never divides, which is why S0 saw the keys match and the encapsulation
  differ. Fixed in c4lc: under `-conforming`, which Dropbear is built with, a literal has C's
  type (c4lc-design 14.19).
- **sntrup761 at 64 bits:** `int32_t` was the 64-bit word, so nothing wrapped at 32 bits. The
  constant-time helpers need it: `crypto_int32_smaller_mask` reads the sign of a 32-bit `x - y`,
  `crypto_int32_minmax` hands a 64-bit difference to an `int32` parameter to cut it, and
  `crypto_sort_uint32` flips each word's top bit and sorts the words through an `int32 *`, as
  signed. Fixed in c4lc: `__c4_int32`, an exact signed 32-bit type, is `int32_t` in C4IX's
  `stdint.h` (c4lc-design 14.19). Only programs built on C4IX's own headers see it; the games
  bring their own `stdint.h`, where `int32_t` is still `int`.
- **ML-KEM-768** needed nothing: libcrux's header now compiles (S0's "undefined identifier" went
  with M7b and E1's fixes), and agrees with gcc at both sizes. (A harness of its own needs `-P`:
  c4lc preprocesses only with `-P`, `-I` or `-D`, and without them skips `#include`.)

Nothing in the KEMs was patched for this. `localoptions.h` turns on `DROPBEAR_SNTRUP761` and
`DROPBEAR_MLKEM768`. The client's order picks the kex: OpenSSH 10 asks for mlkem768x25519-sha256
first, PuTTY 0.83 and WinSCP for sntrup761x25519-sha512, and curve25519-sha256 stays for clients
with neither. Dropbear's own list had sntrup761 first, which is what dbclient asks for; patch
0006 puts ML-KEM-768 first, as OpenSSH does, because the client makes the key pair and
sntrup761's takes 6-11 s at 200 MHz (the timing, below).

### Constant time

The fixes are in the compiler, so the KEMs run their own constant-time C: no branch on a secret
was added, and every comparison and select is still the cryptoint masks. `__c4_int32` costs a
sign extension (two shifts) after each load and each `+ - * <<`, the same on every input. c4m
runs constant-time C as constant-time bytecode (plan section 5). No accelerator was added for
the KEMs: see the timing below.

### Tests

- **dbkat** (test-dropbear): both KEMs' public key, ciphertext and shared secret digests are
  gcc's (sntrup761's secret key too), the two ends agree, and a ciphertext with one bit changed
  decapsulates to another secret, also gcc's: each KEM's implicit rejection, its
  constant-time compare and select. At 32 and 64 bits, with the accelerators on and off.
  `dbkat.txt` comes from gcc's build of the same program (helios `~/gate/sshpq/hb`).
- **test-ssh:** at each word size, `ssh -v` with OpenSSH's own order, on a terminal
  (`script`), must negotiate mlkem768x25519-sha256 and print no post-quantum warning; `-o
  KexAlgorithms=sntrup761x25519-sha512` must get that; and `-o KexAlgorithms=curve25519-sha256`
  must still log in. Each login is timed. Helios's OpenSSH 10.2p1 is Ubuntu's, which prints no
  such warning even against a server with no post-quantum kex, so there the warning check cannot
  fail; the kex check is what holds. Upstream's warns, and was tried by hand (below).
- **test-sshd:** the key login after `sshd on` must be by mlkem768x25519-sha256, with no warning.
- **test-c4lc:** `c4lc_i32.c` and `c4lc_cnum.c`, the compiler's two fixes, against gcc.

### Clients

Tried by hand from Icarus, against machines on helios (c4pc-host and c4pc-host64w, reached
through an ssh forward), with key logins:

| client | the old system (c4pc before S8) | 32-bit | 64-bit |
|---|---|---|---|
| OpenSSH 10.2p1 (Git for Windows, upstream's) | curve25519-sha256, and the warning | mlkem768x25519-sha256, no warning | mlkem768x25519-sha256, no warning |
| the same with `-o KexAlgorithms=curve25519-sha256` | | curve25519-sha256, no warning | |
| PuTTY 0.83 (plink) | | sntrup761 hybrid ("NTRU Prime / Curve25519") | sntrup761 hybrid |
| WinSCP 6.7.1 (sftp) | | sntrup761 hybrid, `ls /` | sntrup761 hybrid, `ls /` |

OpenSSH warns only when the server offers nothing post-quantum: a client that leaves the hybrids
out itself gets no warning.

### Timing

**A key login and `echo hi` by each kex** (`~/gate/sshpq/kexlogin.sh`: helios's OpenSSH, its clock,
two logins each; helios was busy with other gates, load 4-5). c4pc-host runs the machine as fast as
the host can: `-hz` sets the clock it keeps time by, not its speed, so a run at `-hz 20` took what
one at 200 did. What a slower machine pays is in the cycles below.

| | 32-bit | 32-bit, accelerators off | 64-bit | 64-bit, accelerators off |
|---|---|---|---|---|
| mlkem768x25519-sha256 | 0.42-0.45 s | 33.4-34.1 s | 0.25-0.26 s | 3.1-3.3 s |
| sntrup761x25519-sha512 | 0.52-0.53 s | 33.8 s | 0.42-0.46 s | 3.4 s |
| curve25519-sha256 | 0.21-0.24 s | 31.3 s | 0.24-0.25 s | 3.0 s |

With the accelerators the hybrids add 0.2-0.3 s to a login at 32 bits and up to 0.2 s at 64.
Without them X25519 and Ed25519 in C make the login 31 s at 32 bits, and the hybrids add 2-3 s.
`make test-ssh` times the same three by password: 0.7, 0.8 and 0.5 s at 32 bits, 0.5, 0.7 and
0.4 s at 64.

**Each KEM operation** (`dbbench -k` in C4IX, machine cycles, so the same at any clock; at
200 MHz a million cycles is 5 ms, at 20 MHz 50 ms). Off is `--no-osaccel`, which only changes the
hashing here: neither KEM has an accelerator.

| | 32-bit | 32-bit, accelerators off | 64-bit | 64-bit, accelerators off |
|---|---|---|---|---|
| ML-KEM-768 key pair | 29 M | 29 M | 11 M | 11 M |
| ML-KEM-768 encapsulate | 31 M | 31 M | 12 M | 12 M |
| ML-KEM-768 decapsulate | 33 M | 33 M | 14 M | 14 M |
| sntrup761 key pair | 1,211 M | 1,143 M | 1,484 M | 2,146 M |
| sntrup761 encapsulate | 64 M | 104 M | 58 M | 93 M |
| sntrup761 decapsulate | 120 M | 129 M | 136 M | 136 M |
| X25519, for scale | 972 | 1,522 M | 795 | 159 M |

A server encapsulates once a login: ML-KEM-768 adds 0.16 s at 200 MHz at 32 bits and 0.06 s at
64 (1.6 s and 0.6 s at 20 MHz), sntrup761 0.32 s and 0.29 s (3.2 s and 2.9 s). A client makes the
key pair and decapsulates: ML-KEM-768 0.3 s at 32 bits, sntrup761 6.6 s, which is why Dropbear's
own client now asks for ML-KEM first (patch 0006; Dropbear listed sntrup761 first). The sntrup761
key pairs differ between runs by how many tries its key generation takes.

**No accelerator for the KEMs, for now.** Once X25519 and Ed25519 are the host's, ML-KEM-768's
encapsulation is a server's largest crypto cost at 32 bits (Ed25519's signature is 8 M cycles),
but 31 M cycles is 0.16 s at 200 MHz. What it spends is
SHAKE-128 and SHA3 (Keccak-f[1600]) and the NTT, in C. If a 20 MHz machine's 1.6 s matters, a
`CX_KECCAK` operation, the permutation on the host, would take most of it, and Keccak has no
secret-dependent branch or table, so it would stay constant-time as the other `CX_*` are.

### Files

- `third_party/dropbear/localoptions.h` (the KEMs on), `patches/0006-kex-mlkem-first.patch`,
  `c4ix/dbkat.c` and `dbkat.txt`, `c4ix/dbbench.c`.
- `src/c4pc/tests/test-ssh.sh` and `sshd-test.py`: the kex checks.
- c4lc: `c4lc-lex.lisp` (`lex:ctok`), `c4lc-parse.lisp`, `c4lc-gen.lisp` and `c4lc-tree.lisp`
  (`__c4_int32`), `src/c4sc/body.h`; `src/c4ix/libc/include/stdint.h`; `src/tests/c4lc_i32.c`,
  `c4lc_cnum.c`.
- Helios `~/gate/sshpq/`: the known-answer harnesses (`kat/`), the gcc build (`hb/`, `host/`),
  the timings (`kexlogin.sh`, `runs/`) and the logs.
