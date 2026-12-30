#!/usr/bin/env python3
# opsub.py -- put opcodes c4lc does not emit into a compiled image, in place.
#
#   python3 -I tools/opsub.py [-n COUNT] [--mark M] IN.c4r OUT.c4r
#
# A call __c4_opcode(M + op, a1, ..., an) -- M a marker (default
# 1462968320, 0x5733A000), op the opcode wanted -- is, as c4lc writes it,
#   IMM M+op; PSH; <a1>; PSH; ...; <an>; PSH; OPCD; ADJ n+1
# This rewrites each such call, word for word, as
#   PSH; ADJ 1; <a1>; PSH; ...; <an>; op; PSH; ADJ 1
# PSH; ADJ 1 does nothing (a pushed and popped), so op runs with a = an and
# a1 .. an-1 on the stack, as the machine's own opcode would be emitted:
# for LW LWU SXW (n = 1) on a = the argument, for SW (n = 2) with the
# address on the stack. Nothing moves, so the patches, symbols and source
# map stay right; a patch on a rewritten word is refused. Used by
# src/tests/c4lc_w32op.c (docs/c4-32bit-access.md); any word size (the
# header says). -n: fail unless exactly COUNT calls were rewritten.
import sys

IMM, PSH, ADJ, OPCD = 1, 13, 7, 48
# words that take an operand (c4m.c c4m_has_operand)
def has_operand(op):
    return op <= ADJ or op in (61, 62) or 79 <= op <= 84 or op == 87
# what may sit between the marker and its OPCD: no control transfer, no
# other syscall (an argument is a load, a constant or arithmetic)
def plain(op):
    return op in (0, 1, 9, 10, 13, 79, 80, 85, 86, 88) or 14 <= op <= 29 or 90 <= op <= 98
# what each does to the stack's depth: PSH and the fused pushes (PSHL PSHG
# LEAP IMMP LIP) push a word; an operator (OR..MOD), ADDL, POPA, SH, LSR
# and SW pop one. The arguments are what is left pushed at the OPCD
def depth(op):
    if op == 13 or 81 <= op <= 85: return 1
    if 14 <= op <= 29 or op in (86, 88, 92, 93, 97): return -1
    return 0
NARGS = {95: 1, 96: 1, 97: 2, 98: 1}

def main(argv):
    want = None; mark = 1462968320
    args = argv[1:]
    while args and args[0].startswith('-'):
        if args[0] == '-n': want = int(args[1]); args = args[2:]
        elif args[0] == '--mark': mark = int(args[1], 0); args = args[2:]
        else: sys.exit('opsub: unknown option ' + args[0])
    if len(args) != 2: sys.exit('usage: opsub.py [-n COUNT] [--mark M] IN.c4r OUT.c4r')
    img = bytearray(open(args[0], 'rb').read())
    if img[:3] != b'C4R': sys.exit('opsub: %s is not a .c4r image' % args[0])
    wb = img[4] // 8
    if wb not in (4, 8): sys.exit('opsub: a %d-bit image?' % img[4])
    def rd(off):
        return int.from_bytes(img[off:off + wb], 'little', signed=True)
    def wr(off, v):
        img[off:off + wb] = (v & ((1 << (8 * wb)) - 1)).to_bytes(wb, 'little')
    p = 13
    hdr = [rd(p + k * wb) for k in range(7)]
    entry, code_len, data_len, patch_len = hdr[0], hdr[1], hdr[2], hdr[3]
    code_off = p + 8 * wb                     # the seven words, then 'C'
    code = [rd(code_off + i * wb) for i in range(code_len)]
    # instruction starts: walk the code as the machine would
    starts = []; i = 0
    while i < code_len:
        starts.append(i); i += 2 if has_operand(code[i]) else 1
    sset = set(starts)
    changed = {}; sites = 0
    for j in starts:
        if not (code[j] == IMM and j + 2 < code_len and mark + 95 <= code[j + 1] <= mark + 98
                and code[j + 2] == PSH and (j + 2) in sset):
            continue
        op = code[j + 1] - mark
        k = j + 3; pushes = 0; prev = None; ok = False; n = 0
        while k < code_len and n < 48:
            c = code[k]
            if c == OPCD:
                ok = prev == PSH and k + 2 < code_len and code[k + 1] == ADJ
                break
            if not plain(c): break
            pushes += depth(c); prev = c
            k += 2 if has_operand(c) else 1; n += 1
        if not ok:
            sys.exit('opsub: the call at code[%d] (op %d) is not one this rewrites' % (j, op))
        if pushes != NARGS[op] or code[k + 2] != pushes + 1:
            sys.exit('opsub: op %d at code[%d] has %d arguments (ADJ %d), not %d'
                     % (op, j, pushes, code[k + 2], NARGS[op]))
        # IMM M+op; PSH -> PSH; ADJ 1      PSH; OPCD; ADJ n+1 -> op; PSH; ADJ 1
        for idx, v in ((j, PSH), (j + 1, ADJ), (j + 2, 1),
                       (k - 1, op), (k, PSH), (k + 1, ADJ), (k + 2, 1)):
            changed[idx] = v
        sites += 1
    # a patch on a rewritten word would undo it
    q = code_off + code_len * wb
    q += wb + data_len + wb                   # 'D', the data, 'P'
    for t in range(patch_len):
        typ, addr = rd(q), rd(q + wb)
        if typ != -3 and addr in changed:
            sys.exit('opsub: a patch (type %d) is on code[%d], a word this rewrites' % (typ, addr))
        q += 3 * wb
    for idx, v in changed.items():
        wr(code_off + idx * wb, v)
    if want is not None and sites != want:
        sys.exit('opsub: %d calls rewritten in %s, not %d' % (sites, args[0], want))
    open(args[1], 'wb').write(img)
    print('opsub: %d calls rewritten (%d-bit image)' % (sites, 8 * wb))

if __name__ == '__main__':
    main(sys.argv)
