# TLS for C4IX: the plan, and TLS0

C4IX is getting a web browser: NetSurf, chosen by the user on 2026-12-07. The web is https, so
TLS is required. This document tracks the TLS work, which serves the browser, Busybox's wget and
any later tool alike.

The plan comes from the browser study of 2026-12-07 (Part B). In short:
- **The library:** mbedTLS 3.6 LTS, built by c4lc as a C4IX library.
- **Accelerators:** C4IX's own module (`os/c4ix`: `src/c4ix/accel.mjs` on the page,
  `src/c4pc/accel.c` native) takes over the crypto's inner loops.
- **Certificates:** Mozilla's roots on the disk.

| step | what | state |
|---|---|---|
| **TLS0** | the date and random numbers: a world window on libjs and c4pc, the kernel's generator, `/dev/urandom`, `getrandom`, `clock_gettime`, `time()` as the date, `date` | this document |
| TLS1 | probe: Busybox's own TLS in wget (no certificate checks), mbedTLS's `benchmark` under C4IX | to do |
| TLS2 | mbedTLS 3.6's client as a C4IX library | to do |
| TLS3 | certificates: the roots and an index at image build, names, dates; badssl.com | to do |
| TLS4 | symmetric accelerators: SHA-256/512, AES, GHASH, ChaCha20, Poly1305 | the operations for SHA-256, SHA-512, AES encryption, ChaCha20 and Poly1305 exist (SSH's S5, below); left: GHASH, and mbedTLS's callers |
| TLS5 | public-key accelerators: X25519, P-256/P-384, modexp | X25519's operation exists (S5, below); left: P-256/P-384, modexp, and the callers |
| TLS6 | into the browser's fetcher; resumption, keep-alive | to do |

## The accelerators (TLS4 and TLS5)

SSH's S5 (`docs/c4ix-ssh.md`, 2026-12-11) made the crypto operations TLS4 and TLS5 were to make, as
primitives, so that Dropbear and mbedTLS call the same numbers. They are C4IX's own accelerators, in
the `c4ix` module after libarc's two: `src/c4ix/include/c4ix_accel.h` documents each one's arguments,
`src/c4ix/accel.mjs` has them on the page and `src/c4pc/cxcrypt.c` natively. Each is constant time,
gives the same bytes as the C it stands in for, and is asked for with `cx_find()` before each piece of
work; where it is 0 the program runs its own C.

| op | macro | for TLS | state |
|---|---|---|---|
| 2 | `cx_sha256` | SHA-256's compression (TLS 1.2 and 1.3's hashes, HMAC, HKDF) | exists |
| 3 | `cx_sha512` | SHA-512's, SHA-384's (its own H) | exists |
| 4 | `cx_chacha20` | ChaCha20's blocks, a 32-bit counter (RFC 8439) or a 64-bit one | exists |
| 5 | `cx_poly1305` | Poly1305's blocks, poly1305-donna's 26-bit limbs | exists |
| 6 | `cx_aes` | AES encryption of n blocks with FIPS-197's round keys: CTR and GCM's keystream | exists |
| 7 | `cx_x25519` | X25519 (RFC 7748) | exists |
| | | GHASH, GCM's multiplication in GF(2^128) | TLS4 |
| | | P-256 and P-384's scalar multiplications | TLS5 |
| | | modexp, for RSA's signatures | TLS5 |

**What TLS4 and TLS5 add** is mostly callers. mbedTLS 3.6's own hooks fit them, for example:
- `MBEDTLS_SHA256_PROCESS_ALT` and `MBEDTLS_SHA512_PROCESS_ALT` (`mbedtls_internal_sha256_process`
  and `_sha512_process`): one block to `cx_sha256` or `cx_sha512`, its state as it is.
- `MBEDTLS_AES_ENCRYPT_ALT` (`mbedtls_internal_aes_encrypt`): mbedTLS keeps its round keys as
  little-endian words, so its caller gives `cx_aes` them as FIPS-197's (each word's bytes turned
  round), once a key. AES decryption has no operation: CTR and GCM need none, and TLS 1.2's CBC
  suites are not wanted.
- `MBEDTLS_CHACHA20_ALT` and `MBEDTLS_POLY1305_ALT`: contexts of their own around `cx_chacha20`
  and `cx_poly1305`, the C kept for the part blocks.
- X25519: an ECDH for Curve25519 that calls `cx_x25519` (an ECP or PSA driver hook).

The rules they keep: constant time on the page too (int32 arithmetic only, no BigInt near a secret,
no branch or table look-up on one), every operation probes what it touches before it writes, and
each is tested against the C (`dbkat -x`) and against published vectors.

## TLS0: the date and random numbers

Before this, C4IX had neither:
- **The date.** `time()` counted seconds from the boot (the machine's own clock, `TIME`), and the
  desktop's clock knew the time of day only (the display's CLOCK).
- **Random numbers.** There was no source of them anywhere: not in libjs, c4pc, the kernel or libc.

TLS needs both. Without the date, a certificate can't be checked for being in force. Without
unpredictable numbers, its keys can be guessed.

### The world window (0x5A0)

The machines gained a window of registers after the network card's. It is announced by INFO's
`C4I_WORLD` (0x2000000) and never probed: under native c4m those addresses are a program's own
memory.

| register | | |
|---|---|---|
| 0x5A0 `WALL_S` | r | the host's time, whole seconds since 1970-01-01 UTC, unsigned (good to 2106); 0 with no clock |
| 0x5A4 `WALL_MS` | r | the milliseconds past the current second. Not latched: read `WALL_S`, `WALL_MS`, `WALL_S`, and again while the seconds differ |
| 0x5A8 `RANDOM` | r | 32 bits of the host's random numbers |
| 0x5AC `WCAPS` | r | 1 a clock, 2 random numbers, 4 from a cryptographic source |

**Kernel only.** The window belongs to the kernel. The MMU's IOPM gives user mode none of it,
because neither `lowOk` (libjs) nor `low_ok` (c4pc) lists it.

**Writes** do nothing: the host's clock is not the guest's to set.

**Where each machine gets them:**

| machine | the date | random numbers |
|---|---|---|
| libjs (`libjs/world.js`; the page, node) | `Date.now()` | `crypto.getRandomValues` (strong) |
| libjs, CPUs on threads (`ap.js`) | the same, read in each CPU's own thread, never through CPU 0 | the same |
| c4pc-host (`host.c`) | `clock_gettime(CLOCK_REALTIME)` | `getrandom()` (strong), else the clock's bits mixed (weak) |
| bare c4pc (`pc/pc.c`) | VMware's host time where it gives one; else the RTC's date and time, read once at boot as UTC (VirtualBox and QEMU keep it so for a Linux guest) and carried on by the millisecond clock | RDSEED, else RDRAND, where CPUID has them (strong); else the TSC's bits mixed (weak) |

**Runs that must repeat:** a run whose output must be the same every time passes boot.js's
`wallNow` and `wallRandom`, or `world: false` for no window at all.

**TIME is unchanged.** The machine's own milliseconds, which test cycle counts rely on, stay as
they were. The world window is the world's, which no run can repeat.

### The kernel (`src/c4ix/sys.c`)

**The date** (`k_wall`) is read from the window once, when it is first asked for, and carried
on from there by the machine's own clock (`TIME`). Every clock in C4IX then runs at one rate. A
timeout, which runs on `TIME`, measured with `gettimeofday`, which gives the date, takes the time it
says, even in a run slower than the host's clock: test-c4ix-smp's nettest found this. The date
drifts from the host's only as far as the machine falls behind it, which a certificate's dates
don't notice. The bare libc's `uclock` does the same.

**`SYS_CLOCK` (279)** fills `out[0]` with seconds and `out[1]` with nanoseconds:
- `which` 0 is the date (`CLOCK_REALTIME`), or -1 with no window;
- `which` 1 is the time since the start (`CLOCK_MONOTONIC`).

**ext2** stamps its files with the date where there is one; before, it carried on the disk's own
last time.

**Random numbers** come from the kernel's own generator:
- **Algorithm:** ChaCha20's block function (RFC 8439).
- **Key:** taken from the window's `RANDOM`, and the window's numbers and the cycle counter are
  mixed into it again every 64 requests.
- **Fast key erasure:** after each request the key is replaced by the next block's first words, so
  what a request was made with can't be had back.
- **Locking:** a request takes its key and counters under the lock and makes its bytes outside it.
- **Word size:** words are 32 bits whatever the word size; the sums are masked.
- **The log:** without a source, or with a weak one, the kernel says so once
  (`random: ...`).

**Where programs get them:**
- `SYS_GETRANDOM` (278): at most 4096 bytes a call.
- `/dev/urandom` and `/dev/random`: neither ever waits, as Linux's haven't since 5.6. Writes to
  them go nowhere.
- `/proc/random` (2026-12-10) says where they come from: `strong` (a cryptographic source),
  `weak` (a source that is not one, as a PC's TSC) or `none`, from `WCAPS`, which only the kernel
  can read. `sshd on` refuses all but `strong` (docs/c4ix-ssh.md, S3).

### libc and libc4ix

- **libc4ix:** `ugetrandom(buf, len)` and `uclock(which, out)`.
- **`time()`, `gettimeofday()`:** the date where the machine has one, else the boot's seconds as
  before.
- **`clock_gettime()` and `clock_getres()`:** Linux's clock numbers. The realtime ones give the date
  (or the boot's seconds without one); every other clock is the time since the start.
- **`getrandom(buf, len, flags)`** (`<sys/random.h>`): it asks again for more than 4096 bytes.
  `GRND_NONBLOCK`, `GRND_RANDOM` and `GRND_INSECURE` change nothing; any other flag is `EINVAL`.
- **`getentropy(buf, len)`:** at most 256 bytes, all or none (`EIO`).

### `date`

`/bin/date` (`src/c4ix/user/date.c`):
- `date` prints the date in UTC, as `Tue Dec  8 04:12:33 UTC 2026`. C4IX keeps no time zone.
- `date +%s` prints the seconds since 1970.
- A machine without a date says so.

### Tests

**randtest** (`src/c4ix/libc/tests/randtest.c`) prints `randtest.txt` line by line. It checks:
- `getrandom`: two draws differ, about half the bits are set, a call over 4096 bytes, and flags;
- `getentropy`'s limit;
- `/dev/urandom` and `/dev/random`;
- the date from `clock_gettime`, `time()`, `gettimeofday()` and `gmtime`;
- that the monotonic clock and the date both go forward.

**Where it runs:**
- **test-libjs:** randtest and `date`, under libjs.
- **test-c4pc:** randtest and `date` on c4pc-host, and on the bare PC in QEMU (its RTC; RDRAND
  under KVM's `-cpu host`).
