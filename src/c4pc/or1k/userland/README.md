# The guests' programs whose shipped sources are gone

Most of the full set's programs are jor1k-sysroot's, built from upstream
releases. Their sources are in `~/git/or1k-dl/userland`, checked against distro
or upstream records (`~/git/or1k-dl/NOTES.md`). For three of them no copy of
the shipped version's source survives anywhere, so they are handled here, as
the user decided on 2026-12-25.

| shipped | source | here |
|---|---|---|
| DirectFB 1.7.6 | gone: no archive, distro or Wayback copy | **rebuilt from 1.7.7** (Debian's `directfb_1.7.7.orig.tar.gz`, sha1 205d8249...), with the shipped one's plugins: fbdev, devmem and dummy; keyboard, linux_input and tslib; the bmp, dfiff, gif, jpeg, mpeg2, png and pnm image providers; dgiff and ft2 fonts; gif and v4l video. Every 1.7.6 file is taken out of the set (`remove.txt`). The set's programs linked against 1.7.6 crash on 1.7.7 (links did: a link from 1.7.6's names was tried), so they are rebuilt against it too, from their own sources, the same versions: **links 2.8** and **DirectFB-examples 1.6.0** |
| coremark 1.0 | gone: EEMBC handed it out behind a registration form | **rebuilt from 1.01** (GitHub eembc/coremark tag v1.01, commit cfa9ab37...), its linux port, `-O2 -lrt` as the shipped one was |
| Frodo 4.1b | gone: frodo.cebix.net, no archive or distro copy | **left out**: FrodoPC, FrodoSC and Frodo are taken out of the set (`remove.txt`) |

frotz 2.43d needs nothing here: its exact source is in the set itself
(`var/compilepackages/frotz-2.43d.tar.gz`, the guest's own compile demo). The
set's copies of bc and lua there are byte for byte the upstream releases.

## How

`build.sh` uses the cross gcc that `src/c4pc/or1k/gcc` builds (its
`xgcc.tar.gz`), and jor1k's own recipe for each program (or1k-toolchain's
progs.make): DirectFB with its `directfb-sigval.patch` and flags, openssl with
its two patches, links and DirectFB-examples with theirs. It builds zlib,
libpng 1.6.2, libjpeg-turbo 1.2.1, freetype 2.5.0.1 and openssl 1.0.1h into a
staging folder, only to build against (the guests have those libraries
already, built from the same versions), with tslib 1.1's header and the
guests' own libts. Then it builds DirectFB, links, DirectFB-examples and
coremark, and puts them in the shipped layout: stripped, with no headers,
static libraries or libtool files. What they need is all in the set.

`make or1k-user` (which `make or1k-set` runs) gets the result through
`user.sh`, from a cache in `~/git/or1k-dl/build`, as the kernel and gcc do. The
cache is keyed by build.sh, SHA256SUMS and the gcc build.

## Licences

DirectFB is LGPL-2.1-or-later. coremark is under EEMBC's CoreMark licence,
which lets anyone copy and run it. Their sources ship with the rest.
