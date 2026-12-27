# Testing the tree

    make check          # the quick tier: the compilers, the kernel and its boundary, the engines
    make check-full     # every test there is, but those that want a person or hours

One command, one verdict. It ends with `check quick: all N passed`, or with
`FAILED:` and what did, and its exit status says the same. Logs are in
`.check/`, one for each test, and `.check/result.txt` has the run.

Run them in a clone of the repository with a C compiler (gcc, with -m32), GNU
make, Python 3 and Node 24 or later. The first `make check` builds everything
`make` and `make c4bb-images` do, about 25 minutes on four processors. The
first `make check-full` builds far more besides (the 64-bit disk, the packages,
the ISO, the games' host builds): from an empty tree that took 1 hour 44 minutes
on four processors, before its first test (helios, 2026-12-18). Nothing else is
asked for silently: `make check` looks for what its tests use before it builds
anything, and names what is not there.

## It says "passed" only when it may

- **A build that fails ends the run.** No test runs on what an older build left.
  (`CHECK_ARGS=--keep-going` runs them, and the run fails all the same.)
- **A test that skips has failed**, unless `tools/check.txt` says that it may,
  and why; then the verdict repeats the reason. Tests are told so too
  (`C4_NO_SKIP=1`).
- **Every `test-*` in the Makefile is in `tools/check.txt`**, with its tier, or
  with the reason it is run by hand. One that is not stops the run before it
  starts, so a new test cannot be forgotten.
- **What this machine has not** (KVM, e2fsprogs, the games ...) stops it too.
  `make check-full CHECK_WITHOUT="kvm games"` leaves those tests out, and the
  verdict says `N LEFT OUT`, with their names.
- **A QEMU test's machine is as big as the test needs.** Its `-m` is
  `${QEMU_MEM:-N}`, N the smallest it passed at on 2026-12-19 (384 MB to 2 GB;
  those running machines of their own need room for them), so its run is
  measured and placed by that. `QEMU_MEM=1536 make test-X` gives the machines
  more, for a test that has grown.
- **A failure of long standing** is let by line by line (`known` in
  `tools/check.txt`), and the verdict says `WITH KNOWN FAILURES`. A line that is
  not named there fails the test as ever.

`make test-check` is the test of all this.

## The tiers

Tests are packed, as many at once as the machine has processors and memory for,
the longest first; two that use one port or one scratch folder are never run at
once. What each needed is kept in `.suite-stats.json` and the next run packs by
it, so a second run is shorter than the first. `CHECK_ARGS="-j 4 --mem 16000"`
passes options on (`tools/suite.mjs` has them all).

| | What it is for |
|---|---|
| `make TEST` | one test, while working on what it tests |
| `make test-quick` | what `git diff` touches, of test-libjs and test-c4bb |
| `make check` | before a commit or a merge |
| `make check-full` | before a push, a package or an ISO |
| `make suite` | the older list: every test and game of 2026-11, with a failed build carried on from |

## Adding a test

1. A target `test-NAME` in the Makefile, with what it is built from as its
   prerequisites. It exits with a status, and prints `  ok    ...` or
   `  FAIL  ...` for each thing it checks.
2. A line in `tools/check.txt`: the tier, what it needs of the machine (`needs=`),
   and what it shares with others (`with=`).
3. If it cannot run somewhere, it says `  skip  ...` there, or uses
   `src/c4pc/tests/skip.sh`. It must not pass in silence.

Some that are easy to look for in the wrong place:

- **The kernel's boundary** (what a program may hand it): `test-c4ix-bound`.
- **libc at 64 bits:** `test-c4ix-libc64`. At 32 bits it is in `test-libjs`.
- **`&&` and `||`** give an operand's value, not 1: `test-c4lc-land` holds every
  compiler to it.
- **c4pc's devices under a sanitizer:** `test-c4pc-fuzz`.
