# Remote login to C4IX: SSH

The aim is encrypted remote login into C4IX machines, from PuTTY or OpenSSH, with Dropbear as the
server. This document tracks that work. The reviewed plan, with its decisions, is helios
`~/gate/plans/plan-ssh.md` (2026-12-09). In short:
- **The server:** Dropbear, built by c4lc as a C4IX program, beside Busybox and never replacing
  C4IX's own tools.
- **The algorithms:** curve25519 key exchange, ed25519 host keys, chacha20-poly1305 and aes-ctr
  with hmac-sha2. Nothing older.
- **Every login is root:** C4IX's kernel has no users. Treat an SSH login like root on a router.

| step | what | state |
|---|---|---|
| **S0** | probe: Dropbear 2026.94 built by c4lc, its crypto checked and timed under C4IX | done, below; `dropbearkey -t`'s stop fixed (2026-12-10) |
| **S1** | pseudo-terminals: `/dev/ptmx` and `/dev/pts/N`, a line discipline in the kernel, termios, the size and `SIGWINCH`, sessions, the hang-up | done, below |
| **S2** | password logins: `dropbear -F -E`, a shell on a pty or a command, its status back | done, below |
| **S3** | keys and `sshd on`: each machine its own host key, made when turned on; `/etc/rc`; root's keys in `/root/.ssh`; keys only | done, below |
| S4 | reaching VMs: NAT, bridged, VM 0 | to do |
| S5 | accelerators for the crypto | to do |
| S6 | scp and forwarding | to do |
| S7 | sftp | later |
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

### The configuration (`localoptions.h`)

- **Kept:** curve25519-sha256; ed25519 keys; chacha20-poly1305@openssh.com, aes128-ctr and
  aes256-ctr; hmac-sha2-256 and -512; passwords and keys; local and remote forwarding.
- **Left out:** RSA, DSS, ECDSA, the DH groups, SHA-1, CBC, GCM, 3DES; X11, agent forwarding,
  FIDO keys, PAM, sftp (S7), zlib, utmp.
- **The post-quantum hybrids are off for now.** sntrup761 builds, but its encapsulation at 32 bits
  differs from gcc's (its keys match), and at 64 bits c4lc's `int32_t` is 64 bits wide, which its
  constant-time code cannot take. ML-KEM-768 does not build yet (the gaps, below).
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

**c4lc, not fixed:**
- **No signed 32-bit type at 64 bits:** `int32_t` is the word. sntrup761's constant-time helpers
  need wrap-around at 32 bits. This is a design change (c4lc-design 14.1).
- **sntrup761's encapsulation at 32 bits** differs from gcc's, while its key generation matches.
  The miscompile is not found yet; its `long long` arithmetic is the suspect. It needs a follow-up,
  since other code may meet it.
- **ML-KEM-768 (libcrux)** gets past the compound literals and then stops at "undefined
  identifier" for a `static inline` function used inside a macro's compound literal. Not
  followed further.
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
- `O_NOFOLLOW` (C4IX has no links to follow);
- `IOV_MAX` and `IPPORT_RESERVED`;
- BSD's `timerisset`, `timerclear`, `timercmp`, `timeradd` and `timersub`;
- `AF_*` and `PF_*` visible to `#ifdef`, as macros of themselves;
- `struct dirent`'s `d_ino`, last, so programs built before it read the other members where they
  were.

**libc, left:**
- **`u_int`, `u_char`, `u_short`, `u_long`:** bsdgames' c4bsd.h defines its own, so Dropbear's
  localoptions.h has them.
- **scp's progress meter** (`PROGRESS_METER`) is off. It wanted `tcgetpgrp`, which S1 has since
  brought, so S6 can turn it on.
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
- `tools/db-vendor.sh`, `tools/db-build.sh`, `src/c4pc/test-dropbear.sh` (`make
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

### What it took

| where | what |
|---|---|
| kernel, `sched.c` | **SIGCHLD.** The kernel sent none. A task's end now sends it to its parent, when the parent has a handler for it (`task_sigchld`). A parent with none is not woken, since doing nothing is the default; nor one that ignores it (`SIG_IGN`, `SA_NOCLDWAIT`). Dropbear's handler reaps the shell, which is how it learns the exit status: before, `ssh host CMD` printed its output and never ended. tcpsvd waits for it too, when it has all the connections it takes. |
| `sh` | **`sh -c CMD`**, which Dropbear runs for `ssh host CMD`. Its status is the last command's, or `exit`'s. <br> **`a ; b`**, one command after another. A `;` after a `#` that starts a word is the comment's. <br> **`$NAME` and `$?`** when they are the whole word: the environment's NAME, and the last command's status. Not inside a word, and there are still no quotes. |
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
    `src/c4pc/ssh-hostkey.py`. Its bytes are `dropbearconvert`'s for the same key. `ssh` checks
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
- `src/c4pc/ssh-pty.py` runs `ssh -tt` on a pty of the host's:
  - `echo $TERM $HOME $SSH_TTY $SSH_CONNECTION` gives `xterm /root /dev/pts/0 10.4.0.254 PORT 10.4.0.2 22` (`/` before S3);
  - `ls /` lists `bin` and `etc`;
  - `spin 100000` ticks, Ctrl+C is echoed as `^C`, spin ends, and the prompt comes back;
  - `exit 5`: ssh ends with status 5;
- a wrong password is refused, asked for three times and no more;
- a login copies `/etc/shadow-locked` over `/etc/shadow`, and then root's right password is
  refused;
- the console has Dropbear's log of the three logins and the bad passwords;
- at 32 bits, booted without the MMU: `dropbear` says it needs the MMU, and ends.

### Left for later

- **The images don't have Dropbear yet.** The test lays `dropbearmulti` over the disk. *Done in
  S3:* the images have it in `/bin`, with its names, and test-ssh runs theirs.
- **Root's home is `/`.** *Done in S3:* root's home is `/root`, and its keys are
  `/root/.ssh/authorized_keys`.
- **C4IX's `sh` has no quotes,** so `ssh host CMD` can't pass an argument with a space in it.
  scp (S6) sends only `scp -t PATH`, so that needs none, unless PATH has a space.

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
| `/tmp/dropbear.pid` | the server's task id, which `sshd off` reads | no (`/tmp` never is) |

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

- **`localoptions.h`:** `DROPBEAR_PIDFILE` is `/tmp/dropbear.pid`, not `/var/run`, because `persist`
  keeps `/var/run` and a pid file from another boot would name another task. `DROPBEAR_C4IX_LOG` is
  `/var/log/dropbear`.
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

`src/c4pc/sshd-test.py`, run by `test-sshd.sh` at each word size. C4IX boots on c4pc-host or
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

- **`vm ssh NAME on|off|key`** from the control machine. It would be `vm send NAME sshd ...`, but
  that only types a line: the reply is on the guest's console, which `vm log` shows. A useful `vm
  ssh` waits for that reply and prints it, and `sshd on`'s password prompt there needs an answer at
  the guest's screen (`vm attach`), or a key put there first. That is S4's VM plumbing, and its test
  needs S4's hypervisor in QEMU with a guest, so it is S4's.
- **VM 0:** `sshd on -s` works there as on any machine. S4's test turns it on in QEMU c4pc and
  checks that a fresh ISO boot has nothing on 22.
- **PuTTY:** the user's first try, at S4, against VirtualBox's PC.
