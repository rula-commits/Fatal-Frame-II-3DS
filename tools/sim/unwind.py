import os
# Exact call chains for the samples, from the program's own unwind tables.
import sys, subprocess, bisect, struct, collections, re
from elftools.elf.elffile import ELFFile
from elftools.dwarf.callframe import FDE
elf = os.environ['FF2_ROOT'] + '/obj/ff2.elf'
nm = subprocess.run(['arm-none-eabi-nm', '-n', '-C', elf], capture_output=True, text=True).stdout
syms = []
for l in nm.splitlines():
    p = l.split(' ', 2)
    if len(p) == 3 and p[1] in 'tTwW' and not p[2].startswith('$'): syms.append((int(p[0], 16), p[2]))
addrs = [a for a, _ in syms]
def name(a):
    i = bisect.bisect_right(addrs, a) - 1
    return syms[i][1] if i >= 0 else '?'
ef = ELFFile(open(elf, 'rb'))
fdes = sorted((e for e in ef.get_dwarf_info().CFI_entries() if isinstance(e, FDE)), key=lambda e: e['initial_location'])
starts = [e['initial_location'] for e in fdes]
tables = {}
def row(pc):
    i = bisect.bisect_right(starts, pc) - 1
    if i < 0: return None
    e = fdes[i]
    if pc >= e['initial_location'] + e['address_range']: return None
    if i not in tables: tables[i] = e.get_decoded().table
    best = None
    for r in tables[i]:
        if r['pc'] <= pc: best = r
    return best
def unwind(regs, stack):
    regs = list(regs); sp0 = regs[13]; chain = [name(regs[15])]; pc = regs[15]
    for depth in range(60):
        r = row(pc if depth == 0 else pc - 2)
        if r is None or r['cfa'].reg is None:
            if depth == 0: pc = regs[14]; chain.append(name(pc)); continue
            break
        cfa = regs[r['cfa'].reg] + r['cfa'].offset
        new = list(regs)
        for reg, rule in r.items():
            if isinstance(reg, int) and reg < 16 and rule.type == 'OFFSET':
                a = cfa + rule.arg - sp0
                if not 0 <= a <= len(stack) - 4: return chain
                new[reg] = struct.unpack_from('<I', stack, a)[0]
        saved_lr = 14 in r and r[14].type == 'OFFSET'
        ret = new[14]
        if not saved_lr and depth > 0: break
        new[13] = cfa; regs = new; pc = ret
        if pc < 0x100000 or pc > 0x400000: break
        chain.append(name(pc - 2))
    return chain
short = lambda s: re.sub(r'\(.*', '', s.replace('(anonymous namespace)::', 'anon::'))[:80]
selfc = collections.Counter(); incl = collections.Counter(); stacks = []; n = 0
for l in open(sys.argv[1]):
    p = l.split()
    regs = [int(x, 16) for x in p[:16]]; st = bytes.fromhex(p[16]) if len(p) > 16 else b''
    ch = [short(x) for x in unwind(regs, st)]
    n += 1; selfc[ch[0]] += 1; stacks.append(ch)
    for f in set(ch): incl[f] += 1
