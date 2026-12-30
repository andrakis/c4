# TLS for C4IX: HTTPS, and the date and random numbers under it

C4IX fetches over https: `/bin/fetch` from the command line, and `pkg` from https repositories.
Certificates are always checked. This document tracks that work. The same TLS will serve the
browser later (NetSurf, chosen by the user on 2026-12-07).

**The pieces:**
- **The library: BearSSL**, a TLS 1.2 client with X.509 checks, vendored in `third_party/bearssl`
  (its `README.c4`) and compiled by c4lc.
- **The API: OpenBSD's libtls**, the part a client needs (`<tls.h>`, `src/c4ix/tls/tls.c`).
  Programs never see BearSSL, so another library could go under it later.
- **The client: `<fetch.h>`** (`src/c4ix/tls/fetch.c`), HTTP/1.1 over http or https, which
  `/bin/fetch` and `pkg` share.
- **Certificates:** Mozilla's roots on the disk, at `/etc/ssl/certs`.
- **Accelerators:** C4IX's own module (`src/c4ix/accel.mjs` on the page, `src/c4pc/cxcrypt.c`
  native) takes over the crypto's inner loops.

**The plan:** `~/gate/plans/plan-https.md` on helios, approved by the user on 2026-12-13
("For Hosting, make it https the default. HTTP on the internet is not really recommended
anymore. Approve the rest as recommended."). It replaced the browser study's mbedTLS 3.6. That
library's LTS ends in March 2027, and its successor, 4.x, moved its crypto behind PSA. BearSSL is
half the code, and its 32-bit arithmetic needs no 64-bit products, which c4lc builds slowly at 32
bits.

| step | what | state |
|---|---|---|
| **TLS0** | the date and random numbers: a world window on libjs and c4pc, the kernel's generator, `/dev/urandom`, `getrandom`, `clock_gettime`, `time()` as the date, `date` | merged (ca931fc), below |
| **H0** | the probe: BearSSL vendored and compiled by c4lc at 32 and 64 bits; its known-answer tests, X.509 suite and timings under C4IX; a first fetch over https | below |
| **H1** | libtls, the CA store in `/etc/ssl/certs`, `/bin/fetch` on both disks, `make test-tls` | below |
| **H2** | accelerators: BearSSL over the existing ops; GHASH, RSA's public operation and ECDSA verification added | below |
| **H3** | `pkg` over https: through `/bin/fetch`, `ca FILE`, the no-date rule, http's redirect to https followed | below |
| **H3b** | the public repository's line in a guest's pkg.conf made https; what Lodestar needs | below |
| later | Busybox `wget https://` (needs `socketpair`); the browser's fetcher; TLS 1.3 under the same API, if ever needed | |

## H0: BearSSL under C4IX

**What was vendored.** BearSSL's git master at 7bea48e5 (2026-04-06), 39 fixes past its 0.6
release, was cloned on helios on 2026-12-13 and read before it was built. `tools/br-vendor.sh`
copies `inc/`, `src/` and three test programs into `third_party/bearssl`, applies its patches and
writes `FILES`. Its `samples/` (private keys), `tools/`, the T0 compiler and the Makefiles stay
out.

**What c4lc made of it.** All 294 units of the library compile at 32 and at 64 bits, as upstream has
them. The patches are to the test programs, in `third_party/bearssl/patches`:
- **0002:** test_crypto.c's vectors overflow c4lc's 256 KB data segment (`g:DMAX`) in one unit.
  `-D TC_PART=1`, `2` or `3` keeps a third of the tests each, so it builds as three programs,
  brtc1-brtc3.
- **0003:** test_crypto's RSA keygen test makes three keys of 1024 to 1026 bits, not 43 up to
  2048 bits, which took 90 minutes at 32 bits. `-D TC_KEYGEN_LAST=42` makes all of them.

Two more went when c4lc was fixed: 0001 left 3DES's timings out of test_speed until c4lc had
preprocessing numbers (`docs/c4lc-design.md` 14.22), and 0004 cast a factor in `i31_moddiv.c` until
an `int64_t` times a `uint32_t` was an `int64_t` at 64 bits (14.23).

**The build:** `tools/br-build.sh BITS LIBC OUTDIR OBJDIR`, as `tools/db-build.sh` builds Dropbear.
- BearSSL's units are linked as library members (`c4rlink --start-lib`), so a program gets only
  the units it reaches.
- It builds `c4ix-fetch.c4r`, BearSSL's tests `c4ix-brtc1..3.c4r` and `c4ix-brx509.c4r`, and its
  timings, `c4ix-brspeed.c4r`.

**Which implementations.** BearSSL has several of each primitive. libtls picks them by word size
(`pick()` in `tls.c`):
- **At 32 bits,** the 15-bit integer and curve code (`i15`, `m15`), constant-time AES (`ct`) and
  the 32-bit GHASH and Poly1305 (`ctmul32`). None of these multiplies into 64 bits.
- **At 64 bits,** the 31-bit code (`i31`, `m31`), `ct64`, `ctmul64` and `ctmul`.

The timings below are what the choice rests on.

### What c4lc needed

BearSSL found four things in c4lc, all from code that runs at one size only. Each has a test in
`src/tests/c4lc_ll.c` or S8's `c4lc_i32.c`, against gcc's answers.
- **A `long long` returned through a function pointer** (32 bits) was cut to a word. `p:fnptrdecl`
  now keeps the return type (`docs/c4lc-design.md` 14.7).
- **A function returning a `long long`, used as a value** (32 bits), read its code as data:
  `g:vartype` now gives its address.
- **Arguments through a function pointer** (32 bits) were pushed as the caller had them. A `long
  long` went as two words to an `int` parameter, and an `int` as one word to a `long long` one.
  BearSSL's `br_multihash_out` makes such calls, and X.509 crashed on them. A pointer with any
  parameters now records its signature, so `g:pushargs` converts each argument as a direct call
  does.
- **`(int32_t)` of a `uint32_t`** (64 bits) gave a positive number where the T0 interpreter of the
  X.509 engine needs a negative one. S8's exact `int32_t` (14.19), merged into this branch from
  c4pc, fixed it.

- **An `int64_t` times a `uint32_t`** (64 bits) was a `uint32_t`, so a negative factor came back as
  its low 32 bits and every RSA key made with i31 was wrong. BearSSL was patched for it (0004) until
  2026-12-17, when c4lc's 64-bit `long` got a type of its own (14.23).

### Results

Under c4pc-host and c4pc-host64w (`-s --mmu -hz 200 -m 64`), as `~/gate/https/h0k.sh` and
`h0run.sh` on helios ran them (2026-12-14). They will be `make test-tls` in H1.

**BearSSL's own tests:**
- **X.509** (`brx509`, its 52 chains and the name extraction): all pass, at 32 and 64 bits.
- **At 64 bits,** the known-answer tests that pass:
  - the hashes, HMAC, HKDF, SHAKE, the two DRBGs and TLS's PRF;
  - every AES (big, small, ct, ct64) with CBC and CTR, ChaCha20, Poly1305 (ctmul, ctmul32, i15),
    the three GHASHes, CCM, EAX and GCM;
  - RSA with i31: the private and public operations, PKCS#1 signatures, OAEP, PSS and key
    generation;
  - the curves: P-256, P-384 and P-521 with i31, P-256 with m31, Curve25519 with m31, the key
    generation of each, and ECDSA with i31 (raw and ASN.1 signatures);
  - Poly1305 `ctmulq` and the x86 and POWER8 versions are not built (no such instructions).
- **At 32 bits,** the tests that pass:
  - MD5, SHA-1 and SHA-224 to SHA-512, MultiHash;
  - AES ct with CBC and CTR, ChaCha20 ct, Poly1305 ctmul32, GHASH ctmul32, CCM, EAX and GCM;
  - the curves: P-256, P-384 and P-521 with i15, P-256 with m15, Curve25519 with m15, and the
    key generation of each.
  - **Not finished** within the 28-minute cap: HMAC (it had reached SHA-384), ECDSA i15, and so
    HKDF, SHAKE, the DRBGs, the PRF and RSA i15, which come after them. Every primitive under them
    passed its own test at 32 bits, and each passes at 64. H1 decides which of them `make
    test-tls` runs at 32 bits, within the time a gate can spend.

**Fetching over https** (`h0run.sh`, a local `openssl s_server` behind C4IX's NAT, test CA):

| case | 32 bits | 64 bits |
|---|---|---|
| RSA-2048 server, ECDHE-RSA-CHACHA20-POLY1305 (TLS 1.2) | 2.9 s, 509M cycles | 1.4 s, 258M cycles |
| P-256 server certificate under a P-384 intermediate, ECDHE-ECDSA-CHACHA20-POLY1305 | 2.7G cycles (13.5 s at 200 MHz) | 1.25G cycles |
| 1 MB over the RSA server; its CRC matches | 4.6 s | 3.6 s |
| two URLs in one run: the second resumes the session | 0.07 s for the second | 0.12 s |
| the server's name isn't the certificate's | refused, `wrong-host`, status 3 | the same |
| no CA file | `can't read CA certificates`, status 1 | the same |

Bulk data costs about 450M cycles a megabyte at 32 bits. The time goes into the handshake's public
key operations: an ECDSA certificate chain costs five times an RSA one at 32 bits. H3 meant to have
`pkg` offer RSA suites first for that, which Lodestar answers with Let's Encrypt's RSA chain; H2
made the ECDSA chain 0.2 s, so it doesn't.

**BearSSL's timings** (`brspeed`, a 28-minute cap at each size; MB/s, or operations a second):

| | 32 bits | 64 bits |
|---|---|---|
| SHA-256 / SHA-512 | 0.50 / 0.08 MB/s | 0.33 / 0.74 |
| ChaCha20 ct / Poly1305 | 0.79 / 0.72 (ctmul32) | 0.51 / 3.04 (ctmul) |
| AES ct / ct64 | 0.19 / 0.04 | — / 0.33 |
| GHASH | 0.39 (ctmul32) | 1.09 (ctmul64) |
| X25519 (m15 / m31) | 6.78 a second | 13.80 |
| P-256 (m15 / m31) | 2.22 (3.33 with a fixed point) | 3.80 (6.00) |
| ECDSA P-256 sign / verify (i15 / i31) | 0.87 / 0.48 | 1.69 / 0.93 |
| ECDSA P-384 sign / verify | 0.31 / 0.17 | 0.71 / 0.39 |
| RSA-2048 private / public (i15 / i31) | 0.15 / 2.40 | 0.45 / 7.46 |
| RSA-1024 key generation | 0.03 | 0.09 |

They confirm `pick()`'s choices: at 32 bits the i31 versions were slower than i15, and ct64 than
ct. H2's accelerators go where the handshake spends: the RSA public operation,
ECDSA verification, X25519 and the hashes.

**Size:** `c4ix-fetch.c4r`, BearSSL and libtls in it, is 683,044 bytes at 32 bits and 1,233,630 at
64.

## H1: `fetch`, and the roots it trusts

`/bin/fetch` is on the 32-bit and 64-bit disks, the ISO and the page. `fetch --help` says what it
takes:

```
fetch https://example.com/            to the terminal
fetch -o FILE URL                     to FILE; -O names it after the URL
fetch -v URL                          and says the TLS version, cipher and certificate
```

- **HTTP:** 1.1, with `Content-Length` and chunked bodies. Redirects are followed to any host, 5
  at most (`-r N`).
- **TLS:** 1.2 only. X25519, P-256 or P-384 key exchange, with ChaCha20-Poly1305 or AES-GCM.
- **Exit status:** 0 fetched, 1 a network error, 2 an HTTP error, 3 a certificate refused, 4 a
  usage error.

### What a server's certificate must pass

| check | refused as |
|---|---|
| its chain leads to a root this machine trusts | `unknown-issuer` (a certificate that is its own issuer too) |
| every signature in the chain is right | `bad-signature`, or `unknown-issuer` for one straight under a root |
| it names the host asked for (a wildcard covers one label) | `wrong-host` |
| every certificate in the chain is in date | `expired`, `not-yet-valid` |

`fetch -k` skips them all, and says so each time.

**With no date** nothing can be in date, so `fetch` refuses. A date earlier than the roots' own
(2026-11-30, `TLS_DATE_FLOOR`) counts as none, since a PC with a dead battery says 1980 or 2000. Set
the date with `sntp -s`, or use `fetch -T`, which skips the dates alone.

**With no source of random numbers** (`/proc/random` says `none`) it refuses too, and no option
changes that. A `weak` source is used, with a warning.

**Not checked:** whether a certificate was revoked (no OCSP, no CRLs).

### The roots

- **`/etc/ssl/certs/ca-certificates.crt`** is Mozilla's set, 112 roots, from
  `third_party/ca-certificates` (its `README.c4`). It is root's and 0644: any user's `fetch` reads
  it.
- **Your own CA** goes in `/etc/ssl/certs/local/`, as a PEM file whose name ends in `.pem`. It is
  trusted beside the others; on a machine that runs from memory, `sync` keeps it.
- **`fetch --ca FILE`** trusts only FILE's.
- **`make ca-refresh`** copies in a newer set from the build host's `ca-certificates` package, and
  writes `VERSION`. `TLS_DATE_FLOOR` in `src/c4ix/tls/tls.c` changes with it, and test-tls fails
  until it does.

**How they are read.** BearSSL's PEM and X.509 decoders are interpreters. Turning all 112 roots
into trust anchors took them more than a thousand million cycles, 5.5 s at 200 MHz, for every
`fetch`. So libtls reads the bundle itself:
- A plain base64 loop splits it into certificates, and a few lines of DER find each one's subject.
- Each certificate a server sends is held until it is whole. A root that has the same name as its
  issuer is then decoded by BearSSL, and becomes a trust anchor.
- BearSSL checks the signature against that anchor as it always did. The name only says which root
  to decode; it is no proof of anything.
- A certificate longer than 64 KB is refused.

The new code reads what a server sends before anything is checked. It was built by gcc with the
address and undefined-behaviour sanitizers, and given 4,000 broken pieces of the bundle and 200,000
broken certificates. On the real bundle it finds the same 112 names BearSSL does.

| a small file over https, whole `fetch` | 32 bits | 64 bits |
|---|---|---|
| all 112 roots decoded | 7.8-9.2 s | 8.5-9.5 s |
| the one root decoded | 1.8 s | 0.9 s |

An ECDSA chain under a P-384 root costs 13 s at 32 bits and 6.5 s at 64, all of it public-key
arithmetic, which H2 took on (below). These are H1's, at 200 MHz.

From real servers, before H2 (2026-12-15, 200 MHz):

| | 32 bits | 64 bits |
|---|---|---|
| `https://pkgs.jaithe.dev/INDEX`, 28 KB; its ECDSA chain ends at a P-384 root | 20.4 s | 11.0 s |
| a file from GitHub, through a redirect: two handshakes | 13.6 s | 6.4 s |

The repository's server has an RSA certificate too, and gives it to a client that asks for RSA
first. After H2 that no longer matters (H2, "What it gained").

### Tests

- **`make test-tls`** (`src/c4pc/tests/test-tls.sh`), in test-c4pc too, at 32 and 64 bits: the disks'
  `fetch` against servers on the build host, whose certificates are under a CA made for the run and
  thrown away. It fetches over RSA and ECDSA chains, as root and as another user, with
  ChaCha20-Poly1305 and AES-GCM, and checks every refusal above by its reason. It also runs
  BearSSL's quicker known answers and its X.509 suite. `TLS_KAT=all` runs every known answer libtls
  depends on, which takes hours at 32 bits.
- **test-c4pc-outside** fetches over https on the bare PC, through the e1000 driver and the NAT.
- **`make test-tls-internet`**, by hand: the package repository at `https://pkgs.jaithe.dev`, a
  file from GitHub, and badssl.com's bad certificates. What it fetches is compared with the build
  host's `curl`.

For the tests, c4pc-host takes `--date S` (the date at the start, seconds since 1970; 0 for a
machine with none) and `--no-random`.

## H2: the accelerators

SSH's S5 (`docs/c4ix-ssh.md`, 2026-12-11) made most of the crypto operations TLS needs, as
primitives that Dropbear and BearSSL both call. They are C4IX's own accelerators, in the `c4ix`
module after libarc's two. `src/c4ix/include/c4ix_accel.h` documents each one's arguments,
`src/c4ix/accel.mjs` has them on the page, and `src/c4pc/cxcrypt.c` and `cxpub.c` natively. H2 added
the last three.

| op | macro | for TLS |
|---|---|---|
| 2 | `cx_sha256` | SHA-256's blocks: the handshake's hash, its key derivation, certificates |
| 3 | `cx_sha512` | SHA-384's and SHA-512's |
| 4 | `cx_chacha20` | ChaCha20's blocks |
| 5 | `cx_poly1305` | Poly1305's blocks |
| 7 | `cx_x25519` | the key exchange |
| 10 | `cx_aes_ctr` | AES-GCM's keystream |
| 11 | `cx_ghash` | AES-GCM's GHASH |
| 12 | `cx_rsa_pub` | x^e mod n, up to 4096 bits: an RSA signature's check |
| 13 | `cx_ecdsa_vrfy` | an ECDSA signature's check, on P-256 and P-384 |

### How BearSSL uses them

BearSSL takes nearly every primitive through a function pointer or a vtable, so
`src/c4ix/tls/tlsaccel.c` gives it one more of each. SHA-2 has no such place; patch 0005 hands over
its blocks.
- **Where there is no accelerator** BearSSL's own C runs: a machine without them, one whose switch
  is off (`--no-osaccel`, `&osaccel=0`, Settings), a curve or size they don't do. They are asked for
  at each call, so a connection goes on if the switch turns under it.
- **Constant time:** operations 2 to 11 are, on the page too. AES's round keys are made in C with
  BearSSL's computed S-box, not its tables.
- **12 and 13 are not, and take public values only:** a public key, a signature, a hash. The page has
  them in BigInt.
- **Still in C:** key exchange on P-256 and P-384, which handles a secret and is used only with a
  server that has no X25519; P-521.

### Two things in the ClientHello

- **X25519 now comes first.** BearSSL's source means to offer it first, but the C it ships was
  generated from an older source and offers it last. Servers that go by the client's order, nginx
  among them, therefore used P-256, slow and not accelerated. libtls moves X25519 to the front of
  the list before the hello is sent (`x25519_first` in `tls.c`).
- **SHA-1 is no longer offered** for the server's handshake signature. It was already refused on
  certificates.

### What it gained

Whole `fetch` runs against the test's own servers, the accelerators off and on in the same run of
`make test-tls` (2026-12-17):

| | 32 bits, off | on | 64 bits, off | on |
|---|---|---|---|---|
| a small file, RSA certificate | 1.9 s | 0.24 s | 1.1 s | 0.24 s |
| a small file, ECDSA chain under a P-384 root | 16.9 s | 0.21 s | 10.5 s | 0.16 s |
| 1 MB, ChaCha20-Poly1305 | 2.5 s | 0.25 s | 3.7 s | 0.35 s |
| 1 MB, AES-GCM, from a server with P-256 only | 6.8 s | 1.1 s | 8.1 s | 1.2 s |

The primitives, 16 KB of each (`tlskat -t`):

| | 32 bits, C | 64 bits, C | accelerated |
|---|---|---|---|
| SHA-256 | 70 ms | 52 ms | under 0.1 ms |
| SHA-384 | 431 ms | 23 ms | 0.1 ms |
| ChaCha20-Poly1305 | 89 ms | 41 ms | 0.3 ms |
| AES-128-CTR | 174 ms | 49 ms | 0.3 ms |
| GHASH | 85 ms | 15 ms | under 0.1 ms |
| X25519, once | 301 ms | 73 ms | 0.1 ms |

An accelerator is one instruction to the machine, so its time there says little; what it costs the
host is the other measure. Natively, an RSA-2048 to 4096 check takes 0.7 ms and an ECDSA one 0.9 ms.
On the page, in node, they take 0.1 to 0.4 ms and 2 to 5 ms.

### Tests

- **`libjs/tests/cxcrypt.mjs`** checks the page's operations against node's crypto.
- **`libjs/tests/tlsvec.mjs`** makes keys and signatures for it, and for `tlskat`. Half of them must
  be refused: values at or past the order, zeros, a key off the curve, a changed byte. It includes
  the odd sums too: a key that is the base point or its opposite, a sum at infinity.
- **`tlskat`** (`src/c4ix/tls/tlskat.c`) runs in C4IX: libtls's primitives against BearSSL's C on
  random inputs, then `tlsvec.mjs`'s cases.
- **`make test-tls`** runs all of these, at 32 and 64 bits and on libjs. It also boots a machine with
  the accelerators off, where the fetches must still pass.
- The native code was also run under gcc's sanitizers, over 2,116 of `tlsvec.mjs`'s cases at each
  word size.

## H3: `pkg` over https

`pkg` (`src/c4ix/user/pkg.c`, docs/c4ix-packages.md) takes `https://` repositories, in
`/etc/pkg.conf` and `--repo`. It has `/bin/fetch` get each file, and has no TLS of its own. pkg is
built on libc4ix alone, and it must still run on a system with older libraries, as `pkg-new` brings
it to one. Linking libc, libtls and BearSSL into it would undo both.

- **What that costs:** each file is a connection and a handshake. The plan had one TLS session kept
  per host, but pkg already needs the accelerators for the INDEX's Ed25519 signature, and with them a
  handshake is 0.2 s at 32 bits. 20 packages cost about 4 s more than one session would.
- **`ca FILE`** in pkg.conf, or `--ca FILE`, trusts only the roots in FILE (fetch's `--ca`): a LAN
  repository with a CA of its own.
- **No date:** where `uclock` gives no date, or one before `TLS_DATE_FLOOR`, pkg passes `-T`. Only
  the certificates' dates are skipped, and pkg says so once. This is section 4's rule.
- **Why it failed:** `fetch -e FILE` (new) also writes its reason to FILE. pkg says it after its own
  words: `its certificate was refused: REASON`, `the server says no: URL: HTTP 404`, `could not be
  fetched: can't connect to ...`. A `/bin/fetch` from before has no `-e`; pkg then asks it again
  without, and gives no reason.
- **The signature is still required.** TLS says which host answered, the signature whose packages
  they are.
- **`http://` that redirects to `https://`** is followed into https_get, with a note to change the
  line: for a server that moves to https. pkg's own http client followed no redirect before, so such
  a server must keep answering http for older machines. Lodestar does: it serves both, with no
  redirect (2026-12-23).

Not done: `fetch` follows a redirect from https to plain http, as curl does. The signature still
holds over it, so pkg leaves it.

### H3b: the public repository

c4si writes `repo https://pkgs.jaithe.dev/` into a hypervisor guest's pkg.conf, and makes the
`http://` line it wrote before https where it finds it (docs/c4ix-install.md). The live disks' own
pkg.conf is as it was: the CD, and the page's `/usr/share/pkgs`. Lodestar serves the repository over
https (two certificates, ECDSA and RSA) and over plain http with no redirect, for older machines,
until the user turns http off: that, and anything else there, is the user's root step.

### Tests

`make test-pkg-net` (src/c4pc/tests/test-pkg-net.sh) runs its HTTP checks over https too, against
test-tls's server and throwaway CA. It also checks:
- refusals without the CA and of an expired certificate, with their reasons;
- pkg.conf's `ca` line, and an http line used where the https one is refused;
- the redirect from http to https;
- a machine with no date.

## libcurl: libtls under another's engine

`ports/curl` (andrakis/c4-curl, curl 8.14.1, for NetSurf) runs BearSSL's
engine itself, in curl's `lib/vtls/bearssl.c`: its own buffers, its own
reads and writes through curl's connection filters, its ALPN and sessions.
Alone, that file would set the client up with `br_ssl_client_init_full`:
BearSSL's plain C for every primitive, and every root of the CA file
decoded by BearSSL's PEM and X.509 interpreters at each connection. So
libtls lends it its own setup instead (`tls.h`, under `BR_BEARSSL_H__`):

- `tls_c4_client_setup(cc, x, cfg, flags, buf, len)` sets the program's
  `br_ssl_client_context` up as `tls_connect` sets its own: TLS 1.2 with
  libtls's suites, the accelerated primitives (`pick`), libtls's X.509
  engine `x` (`tls_c4_x509_size()` bytes, the program's, kept as long as
  the context) checking the chain against `cfg`'s roots, decoded when a
  certificate names one, the name and the dates, the I/O buffer and the
  entropy. `flags` (`TLS_C4_NOVERIFYCERT`, `NAME`, `TIME`) turns checks off
  for this context alone: curl's `CURLOPT_SSL_VERIFYPEER` and `VERIFYHOST`.
- `tls_c4_client_started(cc)`, after `br_ssl_client_reset`: X25519 first
  among the ClientHello's curves, as `tls_connect` has it.
- `tls_c4_refusal(x, err)`: the word for a refused certificate
  (`expired`, `wrong-host`, ...), or 0.
- `tls_c4_x509_free(x)`: the certificate it was holding.

`tls_connect_socket` is built on the same code (`client_setup` in
`tls.c`), so `fetch` and `pkg` are as they were. curl keeps one
`tls_config` for the default roots for the whole process, and makes one of
a connection's own for `CURLOPT_CAINFO` or `CURLOPT_CAINFO_BLOB`.

### Tests

In `make test-tls`, where `ports/curl` is here: `ports/curl/c4/tests/curlget.c`
is linked with `.curl/BITS/libcurl.c4l`, `.zlib/BITS/libz.c4l`, libtls and
BearSSL (`tools/br-build.sh`'s `curlget`, `BR_CURLGET`), and on both
machines fetches what `fetch` fetches -- the RSA and ECDSA chains (each
with its ChaCha20 suite), 1 MB, a chunked body, a redirect followed, HTTP
404, plain http -- and the test server's `/gzip/N` and `/deflate/N` bodies
inflated by curl, a `POST /echo`, and three URLs at once on one multi
handle (`curl_multi_poll`, which curl's socketpair wakes). The expired,
wrong-host and unknown-issuer certificates are refused in libtls's words,
`-k` takes the self-signed one, and the TLS 1.1 server is refused.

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
| 0x5B0 `WHOST` | r | the program that is the machine: bits 24-31 its kind (1 libjs, 2 c4pc on a PC, 3 c4pc-host), below them its version, MAJOR, MINOR and PATCH a byte each (0 from libjs). 0 from a host before it (2026-12-26). C4IX's boot, /proc/cpuinfo and /proc/version name it ([c4pc.md](c4pc.md), "Version") |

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
