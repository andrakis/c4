# c4pc/tests: the tests that run C4IX on c4pc

Most of what is checked on c4pc is checked here. That covers C4IX on
`c4pc-host` and `c4pc-host64w`, and the PC builds in QEMU. Each test is a
`make` target of the same name (`make test-c4pc-net` runs `test-c4pc-net.sh`),
and the target builds what the test needs first. Run them from the tree's root
through make, not by hand. A test's comment at its top says what it checks,
what it needs, and the docs it follows.

`make check` and `make check-full` run them with the rest of the tree.
[tools/check.txt](../../../tools/check.txt) says which tier each is in and what
it needs. [docs/testing.md](../../../docs/testing.md) covers the tiers.

## What the tests need

- **QEMU** for every test that boots `c4pc.elf`, `c4pc64.elf` or `c4pcw64.elf`.
  Most of those want **KVM**. Without it they skip (`skip.sh`).
- **python3** for the helpers, and **OpenSSH**'s `ssh`, `scp`, `sftp` and
  `ssh-keygen` for the SSH tests, `openssl` for the TLS ones, `node` for
  hvweb's page and the libjs legs.
- The tree's images (`make c4bb-images`, `.c4pc/disk.tar`, `.c4pc/disk64.tar`).
  The targets depend on them.

Each test works in a folder of its own under `.c4pc/` (`.c4pc/net`,
`.c4pc/sshd`...). It is kept after a failure, so that the machines' consoles
can be read. The QEMU tests remove theirs when they pass.

`C4_NO_SKIP=1` makes a skip a failure, for a host that is meant to run
everything.

## The tests

| Family | What they check |
|---|---|
| `test-c4pc.sh` | C4IX on libjs, c4pc-host and QEMU, byte for byte and in the same cycles, without an MMU and with one. It also runs `test-c4pc-mmu.sh`, `test-c4pc-progs.sh`, `test-c4pc64.sh`, `test-c4pc-version.sh` and many of the `test-c4ix-*` below |
| `test-c4ix-*.sh` | C4IX's kernel, files and tools on c4pc-host at 32 and 64 bits: pipes, FIFOs, locks, links, modes and owners, users and permissions, the kernel's boundary, mmap, fork, `/proc/N`, long file names, files past 4 GB, the disk cache and write-behind, the shell (Busybox's ash tests, `$(...)`, `exec`, `#!`), `c99` and `configure`, building the BSD games inside C4IX |
| `test-c4pc-*.sh` (the PC) | The PC builds in QEMU: SATA, virtio, NCQ and merged disk writes, UEFI and its menu, the clock, machines with no PIT, typing ahead, the installer (`test-c4pc-install`, `-instbr`), the fuzzer (`-fuzz`, under ASan and UBSan) and PRTF's widths (`-printf`) |
| `test-c4pc-*.sh` (the hypervisor) | Guests of both words together (`-mixed`), placing a guest on a processor (`-place`), Machines' view (`-view`), the screen's tiles (`-screen`), answer buffers (`-answerbuf`), sparse images and TRIM (`-sparse`, `-trim`), disk flushes (`-flush`), a sync while a sparse disk's helper is gone (`-spflush`), VM 0's hypervisor calls beside another program's (`-hvrace`), Linux on OpenRISC (`-or1k`) |
| `test-c4pc-*.sh` (the network) | The switch between guests (`-net`), the card outside the hypervisor (`-hostnet`), NAT to the outside (`-outside`), bridged guests (`-bridge`), the card under load (`-nicload`), long and lossy round trips (`-longrtt`), FTP from a real client (`-ftp`) |
| SSH | `test-dropbear.sh`, `test-ssh.sh` (password logins), `test-sshd.sh` (`sshd on`, `off`, keys), `test-c4pc-ssh.sh`, `-ssh6.sh`, `-sftp.sh` (into the hypervisor's guests), `test-ptytail.sh` |
| TLS | `test-tls.sh` (HTTPS against servers made here, under a CA made for the run), `test-tls-internet.sh` (real servers: by hand, never in the gate) |
| Packages | `test-pkg.sh`, `-net`, `-keep`, `-boot`, `-kernel`, `-revert`, `-hist`; `test-c4si-net.sh` (the installer's internet source) |
| hvweb | `test-hvweb.sh` with `test-hvweb.py` (login, sessions), `-admin.py`, `-view.py` and `-view.js`, `-proxy.py` (behind nginx), `-scale.js`, `-measure.py` |
| Metrics | `test-c4exporter.sh` with `exporter-test.py` |
| On Linux, in C | `test-e1000.c`, `test-tulip.c` (the cards' rings against a card played here), `test-vmbus.c` (Hyper-V played here), `test-mb2.c`, `test-tiles.c`, `test-posted.c` (`test-par-posted.sh`), `compat-test.c` (`test-c4pc-compat-engine`: a 32-bit task on the 64-bit engine's MMU, no C4IX) |

The Raspberry Pi's test is [../pi/test-pi.sh](../pi/test-pi.sh), with the Pi's kit.

## The helpers

| File | What it does |
|---|---|
| `skip.sh` | `skip_all WHY`: the whole test cannot run here (no KVM, a tool missing). A skip line, or a failure under `C4_NO_SKIP=1` |
| `qser.py` | Drives QEMU's COM1 over a unix socket: send a line, wait for a prompt or a text |
| `ports.sh` | Host ports for tests that run servers here, looked for free and seen to be taken by the right program, so tests can run side by side |
| `pkgcheck.py` | Packages crafted for what `pkg` must refuse, and the checks of a repository |
| `c4pc-ssh-test.py`, `c4pc-ssh6-test.py`, `c4pc-sftp-test.py`, `sshd-test.py`, `ssh-pty.py`, `ssh-leave.py`, `ssh-hostkey.py`, `ptytail-client.py` | The SSH tests' clients and sessions |
| `tls-test-ca.sh`, `tls-test-server.py`, `tls-manifest.py`, `tls-asuser.c` | The TLS tests' CA, web server, disk manifest and a program run as a user. `test-c4dos-tls` uses them too |
| `ftpcheck.py`, `nicflood.py`, `rttrelay.py` | An FTP client, a flood on QEMU's LAN, a long lossy wire between two PCs |
| `viewcheck.py`, `clock-test.py`, `exporter-test.py`, `or1k-expect.py`, `test-c4ix-login.py`, `test-c4ix-users.py`, `longnames-fix.py` | Each test's own checks |
| `fuzz.c`, `printf-widths.c`, `clockrate.c`, `diskrec.c`, `diskspeed-links.hush` | Programs and scripts the tests build and run |

## Paths

The scripts start with `cd "$(dirname "$0")/../../.."`, the tree's root, and
name everything from there (`src/c4pc/tests/qser.py`, `.c4pc/...`). The
Makefile names this folder `$(C4PC_TESTS)`.
