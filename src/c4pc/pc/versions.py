#!/usr/bin/env python3
# versions.py check VERSIONS DISKCFG32 DISKCFG64 -- versions.txt (the ways
# an installed C4IX boots, the installer's GRUB entries: plan-installer.md
# 2.5) checked: every stanza whole and sound, and every entry of the menus
# disks were installed with before the installer (grub-disk.cfg,
# grub-disk64.cfg) a version of the same title and word that makes the same
# entry -- so an upgrade, which keeps a disk's default by its title, still
# finds it, and nothing a disk booted changes. Exit 1, saying why, if not.
import re, sys

KEYS = ('id', 'title', 'word', 'machine', 'longmode', 'screen', 'args', 'module', 'offer', 'summary', 'description')
YESNO = ('longmode', 'screen', 'hv', 'bridged', 'recovery')

def stanzas(path):
    out, cur, last = [], {}, None
    for n, line in enumerate(open(path).read().split('\n'), 1):
        if line.startswith('#'):
            continue
        if not line.strip():
            if cur:
                out.append(cur)
            cur, last = {}, None
            continue
        if line.startswith(' '):
            if not last:
                sys.exit(f'{path}:{n}: a carried-on line with nothing before it')
            cur[last] += ' ' + line.strip()
            continue
        k, sep, v = line.partition(':')
        if not sep or not re.fullmatch(r'[a-z0-9-]+', k):
            sys.exit(f'{path}:{n}: not "key: value": {line}')
        if k in cur:
            sys.exit(f'{path}:{n}: {k} twice in one stanza')
        cur[k] = v.strip()
        last = k
    if cur:
        out.append(cur)
    return out

def legacy(v):
    """the entry as grub-disk.cfg had it: the screen GRUB's 1024 x 768"""
    return [f'set gfxpayload={"1024x768x32,1024x768" if v["screen"] == "yes" else "text"}',
            f'multiboot /boot/{v["machine"]} {v["args"]}',
            f'module /boot/{v["module"]} {v["module"]}']

def entries(path):
    out, title, body = {}, None, []
    for line in open(path).read().split('\n'):
        s = line.strip()
        m = re.match(r'menuentry "([^"]*)" \{$', s)
        if m:
            title, body = m.group(1), []
        elif s == '}' and title is not None:
            out[title] = body
            title = None
        elif title is not None and s:
            body.append(' '.join(s.split()))
    return out

def main():
    if len(sys.argv) != 5 or sys.argv[1] != 'check':
        sys.exit('usage: versions.py check VERSIONS DISKCFG32 DISKCFG64')
    vs = stanzas(sys.argv[2])
    bad = []
    ids, titles = set(), set()
    for v in vs:
        name = v.get('id', '?')
        for k in KEYS:
            if not v.get(k):
                bad.append(f'{name}: no {k}')
        for k in YESNO:
            if v.get(k, 'no') not in ('yes', 'no'):
                bad.append(f'{name}: {k} is yes or no')
        if v.get('word') not in ('32', '64'):
            bad.append(f'{name}: word is 32 or 64')
        if v.get('offer') not in ('install', 'advanced', 'no'):
            bad.append(f'{name}: offer is install, advanced or no')
        if v.get('machine') not in ('c4pc.elf', 'c4pc64.elf', 'c4pcw64.elf'):
            bad.append(f'{name}: no such machine {v.get("machine")}')
        if v.get('machine') in ('c4pc64.elf', 'c4pcw64.elf') and v.get('longmode') != 'yes':
            bad.append(f'{name}: {v["machine"]} needs longmode: yes')
        if '@ROOT@' not in v.get('args', ''):
            bad.append(f'{name}: its args have no --root @ROOT@')
        if (v.get('word') == '64') != (v.get('machine') == 'c4pcw64.elf'):
            bad.append(f'{name}: the 64-bit system is c4pcw64.elf\'s, and only it')
        if name in ids:
            bad.append(f'{name}: two versions of that id')
        if v.get('title') in titles:
            bad.append(f'{name}: two versions of that title')
        ids.add(name)
        titles.add(v.get('title'))
    # each hypervisor version has its twin, NAT and bridged, the same but
    # for --control-bridge: the installers' Network choice swaps one for
    # the other (c4si's twin(), setup's and the desktop installer's)
    def plain(v):
        return (v.get('word'), v.get('machine'), v.get('module'), v.get('screen'),
                ' '.join(a for a in v.get('args', '').split() if a != '--control-bridge'))
    for v in vs:
        if v.get('hv') != 'yes':
            if v.get('bridged') == 'yes':
                bad.append(f'{v.get("id")}: bridged: yes but no hv: yes')
            continue
        b = v.get('bridged') == 'yes'
        if b != ('--control-bridge' in v.get('args', '').split()):
            bad.append(f'{v.get("id")}: bridged: says {"yes" if b else "no"}, its args {"lack" if b else "have"} --control-bridge')
        tw = [w for w in vs if w is not v and w.get('hv') == 'yes' and (w.get('bridged') == 'yes') != b and plain(w) == plain(v)]
        if len(tw) != 1:
            bad.append(f'{v.get("id")}: {len(tw)} {"NAT" if b else "bridged"} twins, not one')
    # a short menu (c4si -m short) is the one it starts and the word's
    # recovery entry: one each, offered, and booting init --single
    for word in ('32', '64'):
        rec = [v for v in vs if v.get('word') == word and v.get('recovery') == 'yes']
        if len(rec) != 1:
            bad.append(f'{len(rec)} {word}-bit versions say recovery: yes, not one')
        for v in rec:
            if v.get('offer') != 'install' or '--single' not in v.get('args', '').split():
                bad.append(f'{v.get("id")}: a recovery entry is offered (offer: install) and boots --single')
    for word, cfg in (('32', sys.argv[3]), ('64', sys.argv[4])):
        mine = {v['title']: v for v in vs if v.get('word') == word and v.get('title')}
        for title, body in entries(cfg).items():
            v = mine.get(title)
            if not v:
                bad.append(f'{cfg}: "{title}" is no {word}-bit version')
            elif legacy(v) != body:
                bad.append(f'{cfg}: "{title}" is not version {v["id"]}\'s entry:\n    {body}\n    {legacy(v)}')
    if bad:
        print('versions.py: ' + '\nversions.py: '.join(bad))
        sys.exit(1)
    print(f'versions.py: {len(vs)} versions, the disks\' menus\' entries among them')

main()
