#!/usr/bin/env python3
# pkgabi.py -- what a C4IX package needs of base's shared libraries
# (docs/c4ix-packages.md, "The base a package needs"):
#
#   pkgabi.py syms FILE.c4r|FILE.c4s...     what each needs (libraries) and
#                                           imports, and what it exports
#   pkgabi.py table OUT BASE.pkg...         the symbol table: each symbol
#                                           base's libraries export, with the
#                                           oldest of those bases that has it
#   pkgabi.py check REPO [BASE.pkg...]      the lint: every package's
#                                           imports are in the base its
#                                           needs-base: names (REPO's own
#                                           base, and the BASE.pkg given)
#
# A program linked against shared libraries (c4rlink -l) names each one in a
# __c4_needed symbol (its path, in the data), and every symbol reference
# still to be resolved is a patch whose type is a symbol's id. The loader
# (src/c4ix/loader.c, link_modules) resolves each of those against the
# libraries' exports: their functions and globals that are neither static
# nor extern. A name none of them has stops the program ("needs 'X', which
# none of its libraries has"). So a package's programs need of base exactly
# the names they import that base's libraries give.
import gzip, io, os, re, sys, tarfile

SCLASS_FUN, SCLASS_GLO, SATTR_STATIC, SATTR_EXTERN = 129, 131, 8, 16


class C4R:
    """a .c4r program or .c4s library: needs (library paths), imports, exports"""

    def __init__(self, d):
        if d[:3] != b'C4R' or len(d) < 13:
            raise ValueError('not a C4R')
        w = d[4] // 8
        if w not in (4, 8):
            raise ValueError('a word size of %d bits' % d[4])

        def word(at):
            if at + w > len(d):
                raise ValueError('short')
            return int.from_bytes(d[at:at + w], 'little', signed=True)

        code, data, patches, syms, cons, des = (word(13 + w * i) for i in range(1, 7))
        at = 13 + 7 * w + w + code * w
        dat = at + w
        at = dat + data + w
        pat = at
        at = pat + patches * 3 * w + w + cons * w + w + des * w + w
        self.bits = w * 8
        byid, needed, exports = {}, [], set()
        for _ in range(syms):
            sid, cls, attrs = word(at), word(at + 2 * w), word(at + 3 * w)
            n = d[at + 4 * w]
            name = d[at + 4 * w + 1:at + 4 * w + 1 + n].decode('latin-1')
            val = word(at + 4 * w + 1 + n)
            at += 4 * w + 1 + n + w
            byid.setdefault(sid, name)
            if name == '__c4_needed' and cls == SCLASS_GLO:
                if 0 <= val < data:
                    e = d.find(b'\0', dat + val, dat + data)
                    needed.append(d[dat + val:e if e >= 0 else dat + data].decode('latin-1'))
            elif cls in (SCLASS_FUN, SCLASS_GLO) and not attrs & (SATTR_STATIC | SATTR_EXTERN):
                exports.add(name)
        imports = set()
        for i in range(patches):
            t = word(pat + i * 3 * w)
            if t >= 0 and t in byid and byid[t] != '__c4_dbase':
                imports.add(byid[t])
        self.needed, self.imports, self.exports = needed, imports, exports


def read(path_or_bytes):
    d = path_or_bytes if isinstance(path_or_bytes, bytes) else open(path_or_bytes, 'rb').read()
    try:
        return C4R(d)
    except (ValueError, IndexError):
        return None


def pkg_members(pkg):
    """a .pkg's +PKG (as a dict) and its files, path -> bytes"""
    t = tarfile.open(fileobj=io.BytesIO(gzip.decompress(open(pkg, 'rb').read())))
    meta, files = {}, {}
    for m in t.getmembers():
        if not m.isfile():
            continue
        b = t.extractfile(m).read()
        if m.name == '+PKG':
            last = None
            for l in b.decode().split('\n'):
                if l.startswith(' ') and last:
                    meta[last] += '\n' + l
                elif ': ' in l or l.endswith(':'):
                    k, _, v = l.partition(':')
                    meta[k], last = v.strip(), k
        elif not m.name.startswith('+'):
            files['/' + m.name] = b
    return meta, files


def is_lib(path):
    return path.startswith('/lib/') and path.endswith('.c4s')


def lib_exports(files):
    """{library path: its exports} of the libraries among FILES (path -> bytes)"""
    out = {}
    for p, b in files.items():
        if is_lib(p):
            c = read(b)
            if c:
                out[p] = c.exports
    return out


def vkey(v):
    """pkg.c's vercmp as a sort key: digits as numbers, the rest as bytes"""
    # (a run of digits against another character: the digit's byte against
    # its byte, as vercmp does; both are digits only within a run)
    return [(0x30, int(x)) if x.isdigit() else (ord(x), 0) for x in re.findall(r'\d+|\D', v)]


# ---- the table: SYMBOL VERSION a line, under "arch ARCH", oldest base first ----
def read_table(path):
    """{arch: {'floor': version or None, 'bases': [versions], 'syms': {name: version}}}"""
    t, arch = {}, None
    if not path or not os.path.exists(path):
        return t
    for l in open(path):
        w = l.split()
        if not w or w[0].startswith('#'):
            continue
        if w[0] == 'arch':
            arch = w[1]
            t[arch] = {'floor': None, 'bases': [], 'syms': {}}
        elif w[0] == 'floor':
            t[arch]['floor'] = w[1]
        elif w[0] == 'base':
            t[arch]['bases'].append(w[1])
        else:
            t[arch]['syms'][w[0]] = w[1]
    return t


def make_table(out, pkgs, keep=None):
    t = read_table(keep) if keep else {}
    bases = []
    for p in pkgs:
        meta, files = pkg_members(p)
        if meta.get('name', '').rsplit('-', 1)[0] != 'base':
            sys.exit(f'pkgabi: {p} is not a base package')
        bases.append((meta['arch'], meta['version'], lib_exports(files)))
    bases.sort(key=lambda b: (b[0], vkey(b[1])))
    for arch, ver, libs in bases:
        a = t.setdefault(arch, {'floor': None, 'bases': [], 'syms': {}})
        if ver not in a['bases']:
            a['bases'].append(ver)
        for names in libs.values():
            for s in names:
                if s not in a['syms'] or vkey(ver) < vkey(a['syms'][s]):
                    a['syms'][s] = ver
    with open(out + '.tmp', 'w') as f:
        f.write('# pkgs/base-symbols.list: each symbol the base packages\' libraries (/lib/*.c4s)\n'
                '# export, with the oldest base known to have it (tools/pkgabi.py table;\n'
                '# docs/c4ix-packages.md, "The base a package needs"). mkpkg gives a package\n'
                '# needs-base: the newest of these over what its programs import, and a symbol\n'
                '# missing here the version being built. floor VERSION: no package needs less.\n')
        for arch in sorted(t):
            a = t[arch]
            f.write(f'arch {arch}\n')
            if a['floor']:
                f.write(f'floor {a["floor"]}\n')
            for v in sorted(a['bases'], key=vkey):
                f.write(f'base {v}\n')
            for s in sorted(a['syms']):
                f.write(f'{s} {a["syms"][s]}\n')
    os.replace(out + '.tmp', out)


def needs_base(imports, base_exports, table_arch, current):
    """the oldest base that has every name of IMPORTS that the base being built
    exports (BASE_EXPORTS): the newest of their versions in the table, CURRENT
    for one the table has not; the table's floor at least. None: none needed"""
    want = [s for s in imports if s in base_exports]
    if not want:
        return None
    vs = [table_arch['syms'].get(s, current) if table_arch else current for s in want]
    if table_arch and table_arch.get('floor'):
        vs.append(table_arch['floor'])
    return max(vs, key=vkey)


def program_imports(files):
    """what the C4R files among FILES (path -> bytes) that need libraries import"""
    imps = set()
    for b in files.values():
        if b[:3] == b'C4R':
            c = read(b)
            if c and c.needed:
                imps |= c.imports
    return imps


def read_index(repo):
    out = []
    for block in open(os.path.join(repo, 'INDEX')).read().split('\n\n'):
        d, last = {}, None
        for l in block.split('\n'):
            if not l:
                continue
            if l[0] == ' ' and last:
                d[last] += '\n' + l
                continue
            k, _, v = l.partition(': ')
            d[k.rstrip(':')], last = v, k.rstrip(':')
        if d:
            out.append(d)
    return out


def check(repo, more_bases):
    """the lint (make test-pkgs-build): for each package of REPO, 0 if all is well
      - a package whose programs import from base says needs-base:, and no
        less than mkpkg's rule gives it (that table, this base);
      - where the base it names is at hand (REPO's own, MORE_BASES), that
        base's libraries export every one of those names;
      - every name a program imports is exported by base or by a library some
        package of its arch holds"""
    st = read_index(repo)
    bases = {}                          # (arch, version) -> exports
    for p in more_bases:
        meta, files = pkg_members(p)
        bases[(meta['arch'], meta['version'])] = set().union(set(), *lib_exports(files).values())
    cur, libs, pk = {}, {}, {}
    for s in st:
        if s.get('arch') == 'all':
            continue
        meta, files = pkg_members(os.path.join(repo, s['file']))
        pk[s['name']] = (s, files)
        ex = lib_exports(files)
        if s['name'].rsplit('-', 1)[0] == 'base':
            cur[s['arch']] = (s['version'], set().union(set(), *ex.values()))
            bases[(s['arch'], s['version'])] = cur[s['arch']][1]
        else:
            for names in ex.values():
                libs.setdefault(s['arch'], set()).update(names)
    table = read_table(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'pkgs', 'base-symbols.list'))
    bad = checked = 0
    for name, (s, files) in sorted(pk.items()):
        arch = s['arch']
        if name.rsplit('-', 1)[0] in ('base', 'kernel') or arch not in cur:
            continue
        imps = program_imports(files)
        if not imps:
            continue
        cver, cex = cur[arch]
        nowhere = sorted(i for i in imps if i not in cex and i not in libs.get(arch, ()))
        if nowhere:
            print(f'FAIL  {name}: imports {" ".join(nowhere[:8])}, which no library of base or any package has')
            bad += 1
        rule = needs_base(imps, cex, table.get(arch), cver)
        nb = s.get('needs-base')
        if rule and not nb:
            print(f'FAIL  {name}: imports from base but says no needs-base: (the rule gives {rule})')
            bad += 1
            continue
        if not nb:
            continue
        if rule and vkey(nb) < vkey(rule):
            print(f'FAIL  {name}: needs-base: {nb}, less than the rule gives ({rule})')
            bad += 1
        if (arch, nb) in bases:
            miss = sorted(i for i in imps if i in cex and i not in bases[(arch, nb)])
            if miss:
                print(f'FAIL  {name}: needs-base: {nb}, whose libraries lack {" ".join(miss[:8])}')
                bad += 1
            else:
                checked += 1
    print(f'pkgabi: {len(pk)} packages; {checked} held against the base they name; {bad} wrong')
    return bad


if __name__ == '__main__':
    a = sys.argv[1:]
    if a and a[0] == 'syms':
        for p in a[1:]:
            c = read(p)
            if not c:
                print(f'{p}: not a C4R')
                continue
            print(f'{p}: {c.bits} bits')
            for n in c.needed:
                print(f'  needs {n}')
            for s in sorted(c.imports):
                print(f'  imports {s}')
            print(f'  {len(c.exports)} exports')
    elif a and a[0] == 'table' and len(a) > 2:
        keep = None
        if a[1] == '--keep':
            keep, a = a[2], a[2:]
        make_table(a[1], a[2:], keep)
    elif a and a[0] == 'check' and len(a) > 1:
        more = []
        i = 2
        while i < len(a):
            if a[i] == '--bases' and i + 1 < len(a):
                more += [p for p in a[i + 1].split(',') if p]
                i += 2
            else:
                more.append(a[i])
                i += 1
        sys.exit(1 if check(a[1], more) else 0)
    else:
        sys.exit('usage: pkgabi.py syms FILE... | table [--keep OLD] OUT BASE.pkg... | check REPO [BASE.pkg...]')
