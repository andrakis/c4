# Remote login to C4IX: SSH, and S0

C4IX machines are getting encrypted remote login: PuTTY (or any SSH client) into a VM of the
hypervisor, bridged or NATed. This document tracks that work. The plan, reviewed by the user on
2026-12-09, is helios `~/gate/plans/plan-ssh.md`. In short:
- **The server:** Dropbear, built by c4lc as a C4IX program, beside Busybox and never replacing
  C4IX's own tools.
- **The missing piece:** pseudo-terminals (S1).
- **The algorithms:** curve25519 key exchange, ed25519 host keys, chacha20-poly1305 and aes-ctr
  with hmac-sha2. Nothing older.
- **Every login is root:** C4IX's kernel has no users. Treat an SSH login like root on a router.

| step | what | state |
|---|---|---|
| **S0** | probe: Dropbear 2026.94 built by c4lc, its crypto checked and timed under C4IX | this document |
| S1 | pseudo-terminals: `/dev/ptmx`, `/dev/pts/N`, a line discipline, sessions | branch `c4pc-pty` |
| S2 | password logins on a pty | to do |
| S3 | host keys made by `sshd on`, `authorized_keys` | to do; waits on the blocker below |
| S4 | reaching VMs: NAT forwards, bridged leases, `dbclient` from VM 0 | to do |
| S5 | accelerators, shared with TLS4/TLS5 | to do |
| S6 | scp and forwarding | to do |
| S7 | sftp | later |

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

The images do not ship it yet; S2 puts it on the disk.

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

### The blocker: `dropbearkey -t` stops the machine

`dropbearkey -t ed25519 -f K` prints "Generating 256 bit ed25519 key", and then nothing more
happens. The host process runs flat out until it is killed. This happens at both word sizes,
with the MMU and without, and the dropbearkey step of test-dropbear leaves it out.

**It is the whole machine, not the program.** With dropbearkey started in the background (`&`)
and `ps` and dbkat queued after it, the shell never runs the next command.

**The same code runs elsewhere:**
- `gen_ed25519_priv_key` makes keys in dbkat and in the test program.
- It works after `crypto_init` and under 64 KB of extra stack.
- The real `signkey_generate`, called from the test program, finished when it ran third in a
  session after `ps` and another program. It stopped every time it ran first.

**Where it stops:** traces put it partway through the Ed25519 scalar multiply. The pass counter
stops between two prints, in arithmetic that makes no system call and has no loop that depends
on its data.

**Not the cause:**
- c4lc's `-O`: units built without it stop the same way.
- The stack's depth.
- The key's bits.
- Boot's background unpack being reaped: `c4ix-persist` stays a zombie throughout, and is
  never reaped in these sessions.

**What to look at next:** a fault the kernel retries forever, or a scheduler that never comes
back to the task. Dropbear's code is out of the question for this, so it is C4IX's to fix.

**Why it blocks S3:** `sshd on` makes the host key with this same path. Until the kernel is
fixed, a key can be made by the test program's step-by-step path, or on the build host. The plan
says a key is never made outside its VM, so the second is not an answer.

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
- **`tcgetpgrp`:** S1 brings it. scp's progress meter waits for it.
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
