#!/usr/bin/env python3
# check-b4k.py - C4IX's in-machine build files (BUILD.B4K) against the
# host's build (`make check-b4k`, which test-c4ix and test-c4ix-rebuild
# run first). test-c4ix-rebuild rebuilds C4IX inside C4IX from the
# BUILD.B4K files and compares the results with the host's images, but
# the merge gate does not run it, so a module added to the Makefile and
# build-images.sh but not to BUILD.B4K went unseen: appwin.c and wkapp.c
# (plan-wkapp) left the in-machine desktop unlinkable and its libc4ix.c4s
# different from the disk's (2027-01-02). This compares the module lists
# themselves, in a fraction of a second:
#
#   - the kernel: build-images.sh's C4IX_MODS, src/c4ix/BUILD.B4K's OBJS;
#   - the desktop: the Makefile's C4IX_DESKTOP + WINKIT and C4PC_DESK_MODS,
#     build-images.sh's desktop loop, src/c4ix/user/desktop/BUILD.B4K's OBJS;
#   - libc: the Makefile's C4IX_LIBC, build-images.sh's libc loop and its
#     link, src/c4ix/libc/BUILD.B4K's OBJS;
#   - libc4ix.c4s: build-images.sh's link, the Makefile's .c4pc/lib one,
#     src/c4ix/lib/BUILD.B4K's.
#
# Each list is compared in order: the link order decides the image.
import re, sys

def read(p):
    with open(p) as f:
        return f.read()

def joined(text):
    # shell and make continuation lines, joined
    return re.sub(r"\\\n\s*", " ", text)

MK = joined(read("Makefile"))
BI = joined(read("src/c4bb/tests/build-images.sh"))
fails = []

def mkvar(name):
    m = re.search(r"^" + re.escape(name) + r"\s*:?=\s*(.*)$", MK, re.M)
    if not m:
        fails.append("Makefile: no %s" % name)
        return []
    return m.group(1).split()

def one(pattern, text, what):
    m = re.findall(pattern, text, re.M)
    if len(m) != 1:
        fails.append("%s: %d matches, not 1" % (what, len(m)))
        return None
    return m[0]

def b4k_objs(path):
    t = read(path)
    m = re.findall(r"^SET OBJS (.*)$", t, re.M)
    if len(m) != 1:
        fails.append("%s: %d SET OBJS lines, not 1" % (path, len(m)))
        return [], t
    objs = [re.sub(r"\.c4o$", "", o.split("/")[-1]) for o in m[0].split()]
    # every object is made by a RUN line of the file
    for o in m[0].split():
        name = o.split("/")[-1]
        if not re.search(r"^RUN .*[/ ]" + re.escape(name) + r"\s*$", t, re.M):
            fails.append("%s: nothing makes %s" % (path, name))
    return objs, t

def same(what, lists):
    (n0, l0) = lists[0]
    for (n, l) in lists[1:]:
        if l != l0:
            gone = [x for x in l0 if x not in l]
            extra = [x for x in l if x not in l0]
            why = []
            if gone: why.append("lacks " + " ".join(gone))
            if extra: why.append("has " + " ".join(extra) + " too")
            if not why: why.append("the order differs")
            fails.append("%s: %s %s, against %s" % (what, n, ", ".join(why), n0))

# the kernel
mods = one(r'^C4IX_MODS="([^"]*)"', BI, "build-images.sh C4IX_MODS")
objs, _ = b4k_objs("src/c4ix/BUILD.B4K")
if mods is not None:
    same("the kernel", [("build-images.sh", mods.split()), ("src/c4ix/BUILD.B4K", objs)])

# the desktop (fp.c, libc's, is linked in last everywhere)
loop = one(r"^\s*for m in (shell tools host [^;]*); do", BI, "build-images.sh's desktop loop")
objs, _ = b4k_objs("src/c4ix/user/desktop/BUILD.B4K")
if objs and objs[-1] == "fp":
    objs = objs[:-1]
else:
    fails.append("src/c4ix/user/desktop/BUILD.B4K: OBJS does not end in fp.c4o")
lists = [("the Makefile's C4IX_DESKTOP + WINKIT", mkvar("C4IX_DESKTOP") + mkvar("WINKIT")),
         ("the Makefile's C4PC_DESK_MODS", mkvar("C4PC_DESK_MODS"))]
if loop is not None:
    lists.append(("build-images.sh", loop.split()))
lists.append(("src/c4ix/user/desktop/BUILD.B4K", objs))
same("the desktop", lists)

# libc: its units, then opcodes.c and libc4ix's syscall layer
loop = one(r"^\s*for m in (string stdlib [^;]*); do", BI, "build-images.sh's libc loop")
link = one(r"c4rlink32 -r ((?:\.c4bb_ix_libc_\w+\.c4o\s+)+)-o \.c4bb_lib/libc\.c4s", BI, "build-images.sh's libc link")
objs, _ = b4k_objs("src/c4ix/libc/BUILD.B4K")
tail = ["opcodes", "libc4ix"]
lists = [("the Makefile's C4IX_LIBC", mkvar("C4IX_LIBC") + tail)]
if loop is not None:
    lists.append(("build-images.sh's loop", loop.split() + tail))
if link is not None:
    # its libc4ix.c4o is .c4bb_ix_libc_u.c4o
    units = [re.sub(r"^\.c4bb_ix_libc_(\w+)\.c4o$", r"\1", o) for o in link.split()]
    lists.append(("build-images.sh's link", ["libc4ix" if u == "u" else u for u in units]))
lists.append(("src/c4ix/libc/BUILD.B4K", objs))
same("libc", lists)

# libc4ix.c4s: libc4ix.c, window.c, wkapp.c, cpustat.c, -fpic
link = one(r"c4rlink32 -r ((?:\.c4bb_ix_s_\w+\.c4o\s+)+)-o \.c4bb_lib/libc4ix\.c4s", BI, "build-images.sh's libc4ix.c4s link")
pc = one(r"^\tfor m in (lib/libc4ix [^;]*); do", MK, "the Makefile's .c4pc/lib/libc4ix.c4s")
t = read("src/c4ix/lib/BUILD.B4K")
b4 = one(r"^RUN c4rlink -r (.*) -o \$\(OUT\)/lib/libc4ix\.c4s$", t, "src/c4ix/lib/BUILD.B4K's libc4ix.c4s link")
dp = one(r"^DEPS \$\(OUT\)/lib/libc4ix\.c4s : (.*)$", t, "src/c4ix/lib/BUILD.B4K's libc4ix.c4s DEPS")
lists = []
if link is not None:
    lists.append(("build-images.sh", [re.sub(r"^\.c4bb_ix_s_(\w+)\.c4o$", r"\1", o) for o in link.split()]))
if pc is not None:
    lists.append(("the Makefile's .c4pc/lib", [m.split("/")[-1] for m in pc.split()]))
if b4 is not None:
    lists.append(("src/c4ix/lib/BUILD.B4K's link", [re.sub(r"^.*/shared-(\w+)\.c4o$", r"\1", o) for o in b4.split()]))
if dp is not None:
    lists.append(("src/c4ix/lib/BUILD.B4K's DEPS", [re.sub(r"^.*/shared-(\w+)\.c4o$", r"\1", o) for o in dp.split()]))
if len(lists) > 1:
    same("libc4ix.c4s", lists)
for m in (lists[0][1] if lists else []):
    if not re.search(r"^RUN \$\(LCPIC\) .*\$\(OUT\)/lib/shared-" + m + r"\.c4o$", t, re.M):
        fails.append("src/c4ix/lib/BUILD.B4K: nothing makes shared-%s.c4o" % m)

for f in fails:
    print("check-b4k: " + f, file=sys.stderr)
if fails:
    print("check-b4k: BUILD.B4K is out of step with the host's build (tools/check-b4k.py)", file=sys.stderr)
    sys.exit(1)
print("check-b4k: OK")
