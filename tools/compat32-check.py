#!/usr/bin/env python3
# tools/compat32-check.py [SYS_C TAB C4IX_H] -- src/c4ix/compat32.tab against
# sys.c's sys_argsin (plan-compat32, C0; make test-compat32-table).
#
# Every call sys_argsin has a case for must have one line in the table, and
# the table may name no other; each name must be one of c4ix.h's SYS_*; each
# line's ARGS is 3 or 4 and its items are of the table's forms. Exit 0 when
# it all holds, 1 with each fault said when it does not.
#   --selftest   the same, then again with a call left out, a call added and
#                an item misspelt, each of which must be refused
import re, sys, os, tempfile

ITEM = re.compile(r"^(-|ptr|hand:[A-Za-z0-9_.-]+|(path|vec|bytes)@[0-3]|(in|out|io)@[0-3]:"
                  r"([0-9]+|k[0-3]|k[0-3]\*[0-9]+|stat\(k[0-3]\)|[A-Z][A-Z0-9_]*))$")
COND = re.compile(r"^[A-Za-z0-9_!=<>&|()]+$")

def argsin_calls(sysc):
    src = open(sysc, encoding="utf-8", errors="replace").read()
    m = re.search(r"^static int sys_argsin\(.*?^}", src, re.S | re.M)
    if not m:
        return None
    return re.findall(r"case SYS_([A-Z0-9_]+)", m.group(0))

def sys_names(hdr):
    return set(re.findall(r"\bSYS_([A-Z0-9_]+)\s*=", open(hdr, encoding="utf-8", errors="replace").read()))

def check(sysc, tab, hdr):
    faults = []
    calls = argsin_calls(sysc)
    if calls is None:
        return ["sys.c: no sys_argsin found"]
    known = sys_names(hdr)
    seen = {}
    for n, line in enumerate(open(tab, encoding="utf-8"), 1):
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        f = line.split()
        if len(f) < 3:
            faults.append("%s:%d: a name, ARGS and an item at least" % (tab, n)); continue
        name, args, items = f[0], f[1], f[2:]
        if name in seen:
            faults.append("%s:%d: %s again (first at line %d)" % (tab, n, name, seen[name]))
        seen[name] = n
        if name not in known:
            faults.append("%s:%d: %s is not a SYS_ of c4ix.h" % (tab, n, name))
        if args not in ("3", "4"):
            faults.append("%s:%d: %s: ARGS %s, not 3 or 4" % (tab, n, name, args))
        i = 0
        while i < len(items):
            it = items[i]
            if not ITEM.match(it):
                faults.append("%s:%d: %s: %r is not an item" % (tab, n, name, it))
            i += 1
            if i < len(items) and items[i] == "if":
                if i + 1 >= len(items) or not COND.match(items[i + 1]):
                    faults.append("%s:%d: %s: 'if' with no condition" % (tab, n, name))
                i += 2
    for c in sorted(set(calls) - set(seen)):
        faults.append("%s: SYS_%s is in sys_argsin and not here" % (tab, c))
    for c in sorted(set(seen) - set(calls)):
        faults.append("%s: SYS_%s is here and not in sys_argsin" % (tab, c))
    return faults

def main():
    a = [x for x in sys.argv[1:] if not x.startswith("--")]
    sysc, tab, hdr = a if len(a) == 3 else ("src/c4ix/sys.c", "src/c4ix/compat32.tab", "src/c4ix/c4ix.h")
    faults = check(sysc, tab, hdr)
    for f in faults:
        print("compat32-check: " + f)
    if faults:
        print("compat32-check: FAILED, %d faults" % len(faults)); return 1
    print("compat32-check: %d calls, the table and sys_argsin agree" % len(set(argsin_calls(sysc))))
    if "--selftest" in sys.argv:
        lines = open(tab, encoding="utf-8").read().splitlines(True)
        body = [k for k, l in enumerate(lines) if l.strip() and not l.lstrip().startswith("#")]
        cases = {
            "a call left out": [l for k, l in enumerate(lines) if k != body[0]],
            "a call added": lines + ["NOSUCHCALL 3 -\n"],
            "an item misspelt": lines[:body[0]] + [lines[body[0]].replace(" -", " frob@9", 1)] + lines[body[0] + 1:],
        }
        bad = 0
        for what, text in cases.items():
            fd, p = tempfile.mkstemp(suffix=".tab"); os.close(fd)
            open(p, "w", encoding="utf-8").writelines(text)
            got = check(sysc, p, hdr)
            os.unlink(p)
            print("compat32-check: selftest, %s: %s" % (what, "refused" if got else "NOT refused"))
            bad += not got
        if bad:
            print("compat32-check: selftest FAILED"); return 1
        print("compat32-check: selftest passed")
    return 0

sys.exit(main())
