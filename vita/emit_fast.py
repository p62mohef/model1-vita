#!/usr/bin/env python3
"""tools/recomp/emit.py's C++, lighter: emit_fast.py <tools/recomp> <maincpu.bin> <listing.txt> <out.cpp> <game>

Every instruction is still MAME's handler body. What changes is what surrounds it (rec_fast.h):
 - PC is a constant in the code, written to the CPU only when something can look at it;
 - the handlers' scratch members are locals, so most of them vanish;
 - ROM and RAM are read and written through a page table, everything else as before;
 - the cycles are kept in a register, and the interrupt line is looked at only after what can move it
   or unmask it: the devices' accesses, the instructions that write PSW and MAME's own handlers;
 - calls to a known function are plain calls;
 - a loop that waits (idle_loop) goes round once and then takes the rest of its turns off the cycles at once."""
import re, sys
sys.path.insert(0, sys.argv[1])
import emit as E

# Instructions whose reads or writes a game's gameplay callbacks look at (game.h's read_pc_*, read32_pcs, work_ram_pcs):
# they go the long way. model1::map_pages checks these against what the callbacks say.
WATCHED = {'swa': [(0x0db1dd, 0x0dce68), (0x0c18aa, 0x0c18aa), (0x0c18af, 0x0c18af)],
 'vr': [(x, x) for x in (0xfedd6b, 0xfe48dc, 0xff5e33, 0xff848a, 0xff84a2, 0xff7dc5, 0xfe401a, 0xfea426,
  0xffaac4, 0xffabe0, 0xffb0eb, 0xffb57e, 0xffb679, 0xffb769, 0xffbf7b, 0xffc1b2, 0xffd0e2, 0xffd644, 0xffd77a, 0xffd928, 0xffdaba, 0xffdc4d)],
 'wingwar': [(0x01f142, 0x01fd6f)]}

RE_OPREAD = re.compile(r'OpRead(8|16|32)\(PC \+ (\d+)\)')
MEM = [('m_program->read_byte(', 'RD8('), ('m_program->read_word_unaligned(', 'RD16('), ('m_program->read_dword_unaligned(', 'RD32('),
       ('m_program->read_dword(', 'RD32('),
       ('m_program->write_byte(', 'WR8('), ('m_program->write_word_unaligned(', 'WR16('), ('m_program->write_dword_unaligned(', 'WR32('),
       ('m_io->read_byte(', 'IOR8('), ('m_io->read_word_unaligned(', 'IOR16('), ('m_io->read_dword_unaligned(', 'IOR32('),
       ('m_io->write_byte(', 'IOW8('), ('m_io->write_word_unaligned(', 'IOW16('), ('m_io->write_dword_unaligned(', 'IOW32(')]

def light(text, a):
    text = RE_OPREAD.sub(lambda m: hex({'8': E.u8, '16': E.u16, '32': E.u32}[m[1]](a + int(m[2]))), text)
    text = re.sub(r'\bPC\b', 'pc_', text)
    for x, y in MEM: text = text.replace(x, y)
    return text

RE_MEM = re.compile(r'([0-9A-F]+)(?:\[(PC|R\d+)\])?$')
RE_LOAD = re.compile(r'(mov|movz|movs)\.(b|h|w|bh|bw|hw)$')

def idle_loop(insns, i, code, watched):
    """The loop that the branch insns[i] closes: (its first address, its instructions, the register it counts
    down or None, what it reads), if it only waits: no writes to memory, no other way in to a different
    state, and no register that a turn takes from the turn before."""
    a, ln, kind, targets, text = insns[i]
    if kind != 'branch' or len(targets) != 1 or not 0 < a - targets[0] < 64: return None
    j = i
    while j > 0 and insns[j][0] > targets[0]:
        if insns[j - 1][0] + insns[j - 1][1] != insns[j][0]: return None
        j -= 1
    if insns[j][0] != targets[0]: return None
    loop, set_, base, reads = insns[j:i + 1], set(), set(), []
    if any(x[0] not in code or 'v60WritePSW' in code[x[0]][0] or any(lo <= x[0] <= hi for lo, hi in watched) for x in loop): return None
    if any(x[2] != 'normal' for x in loop[:-1]): return None
    written = {o.split(', ')[-1] for o in (x[4] for x in loop[:-1]) if not re.match(r'(test1?|cmp)[. ]', o)}
    def source(o):
        if re.match(r'#[0-9A-F]+$', o): return True
        if re.match(r'R\d+$', o): return o not in written or o in set_
        m = RE_MEM.match(o)
        if not m: return False
        if m[2] and m[2] != 'PC':
            base.add(m[2]); reads.append(f'm_reg[{m[2][1:]}] + 0x{m[1]}')
        else: reads.append('0x' + m[1])
        return True
    for x in loop[:-1]:
        op, _, rest = x[4].strip().partition(' ')
        o = [y.strip() for y in rest.split(',')]
        if re.match(r'test\.[bhw]$', op) and len(o) == 1 or re.match(r'(test1|cmp\.[bhw])$', op) and len(o) == 2:
            if not all(source(y) for y in o): return None
        elif len(o) == 2 and re.match(r'R\d+$', o[1]) and RE_LOAD.match(op) and source(o[0]): set_.add(o[1])
        elif len(o) == 2 and re.match(r'and\.[bhw]$', op) and re.match(r'#[0-9A-F]+$', o[0]) and o[1] in set_: pass
        else: return None
    down = None
    op, _, rest = text.strip().partition(' ')
    if op == 'dbge':
        down = rest.split(',')[0].strip()
        if not re.match(r'R\d+$', down) or any(re.search(r'\b' + down + r'\b', x[4]) for x in loop[:-1]): return None
    elif not re.match(r'b(e|ne|l|nl|h|nh|lt|ge|le|gt|n|p|v|nv)$', op): return None
    if not reads or base & (written | {down}): return None
    return targets[0], len(loop), down, sorted(set(reads))

def emit(listing, out, game):
    E.mem = open(sys.argv[2], 'rb').read()
    funcs, cur = [], None
    for line in open(listing):
        if line.startswith('F '):
            cur = (int(line.split()[1], 16), []); funcs.append(cur)
        elif line.startswith('I '):
            head, _, text = line.rstrip('\n').partition(' ; ')
            p = head.split()
            cur[1].append((int(p[1], 16), int(p[2]), p[3], [int(t, 16) for t in p[4:]], text))
    entries = {f for f, _ in funcs}
    watched = WATCHED.get(game, [])
    native = via = left = 0; waits = set()
    o = open(out, 'w')
    w = o.write
    w("// Generated by vita/emit_fast.py from the user's own ROM. Do not commit.\n#include \"rec_fast.h\"\n\n")
    macros = '\n'.join(E.MACROS)
    for x, y in MEM: macros = macros.replace(x, y)
    w(macros + '\n\nstruct v60_gen_' + game + ' : v60_device {\n' + ''.join(f'\tvoid f_{e:06x}();\n' for e, _ in funcs) + '};\n')
    for entry, insns in funcs:
        body = {i[0] for i in insns}
        code = {}
        for a, ln, kind, targets, text in insns:
            if kind == 'bad': continue
            try: name, b, pre = E.handler_for(a)
            except E.Unsupported: continue
            if re.search(r'\bop[A-Z]\w*\(|m_program->\w*qword', b): continue
            code[a] = (b, pre)
        # (a jump through a table whose targets the listing doesn't say: anywhere in the function)
        need = set(body) | {entry} if any(k == 'jump' and not t for _, _, k, t, _ in insns) else {entry}
        for i, (a, ln, kind, targets, text) in enumerate(insns):
            nxt = a + ln
            if kind in ('branch', 'jump'): need |= {t for t in targets if t in body}
            if kind == 'call' and nxt in body: need.add(nxt)
            if kind == 'normal' and (a not in code or 'm_stall_io' in code[a][0]): need |= {x for x in (a, nxt) if x in body}
            if kind not in ('jump', 'ret', 'bad') and (insns[i + 1][0] if i + 1 < len(insns) else None) != nxt and nxt in body: need.add(nxt)
        idle = {}
        for i, x in enumerate(insns):
            found = idle_loop(insns, i, code, watched)
            if found: idle[x[0]] = found; waits.add(x[0])
        heads = {x[0] for x in idle.values()}
        w(f'\nvoid v60_gen_{game}::f_{entry:06x}()\n{{\n\tREC_LOCALS\n\tif (PC != 0x{entry:06x}) goto dispatch;\n')
        for i, (a, ln, kind, targets, text) in enumerate(insns):
            nxt = a + ln
            if a in need: w(f'L_{a:06x}:' + (' IDLE_HEAD();' if a in heads else ''))
            w(f'\t// {a:06x} ' + text.replace('\\', '/').replace('*/', '* /') + '\n')
            if kind == 'bad':
                w(f'\tBAD(0x{a:06x});\n'); continue
            if a in code:
                b, pre = code[a]
                native += 1
                lam = '\n\t\t'.join(x.strip() for x in light(b, a).strip().split('\n') if x.strip())
                left += lam.count('OpRead') + lam.count('m_program') + lam.count('m_io->')
                if any(x <= a <= y for x, y in watched): lam = re.sub(r'\b(RD|WR)(8|16|32)\(', r'\1W\2(', lam)
                w(f'\tpc_ = 0x{a:06x};\n\tn = [&]() __attribute__((always_inline)) -> uint32_t {{ {light(" ".join(pre), a)}\n\t\t{lam}\n\t}}();\n')
                tick = 'TICKF' if 'v60WritePSW' in b else 'TICK'
            else:
                via += 1
                w(f'\tpc_ = 0x{a:06x}; HANDLER();\n')
                tick = 'TICKF'
            gotos = ''.join(f' if (pc_ == 0x{t:06x}) goto L_{t:06x};' for t in dict.fromkeys(targets) if t in body) if kind in ('branch', 'jump') else ''
            if a in idle:
                t, count, down, reads = idle[a]
                same = ' && '.join(f'rec::still({x})' for x in reads)
                gotos = f' if (pc_ == 0x{t:06x}) {{ ' + (f'IDLED({count}, m_reg[{down[1:]}], {same})' if down else f'IDLE({count}, {same})') + f'; goto L_{t:06x}; }}'
            if kind == 'normal' and a in need: gotos = f' if (pc_ == 0x{a:06x}) goto L_{a:06x};'
            if kind == 'ret':
                w(f'\tif (n) pc_ += n;\n\t{tick}(pc_); LEAVING(); return;\n'); continue
            falls = kind != 'jump'
            w('\tif (!n) { ' + f'{tick}(pc_);')
            if kind == 'call':
                w(' LEAVING();')
                t = targets[0] if targets and targets[0] in entries else None
                w(f' if (pc_ == 0x{t:06x}) f_{t:06x}(); else CALL(pc_);' if t is not None else ' CALL(pc_);')
                w(f' BACK(); if (PC != 0x{nxt:06x}) goto dispatch;' + ('' if nxt in body else '') + ' }\n')
            else:
                w(f'{gotos} PC = pc_; goto dispatch; }}\n')
            if kind == 'call': w(f'\telse {{ LENGTH(0x{a:06x}, {ln}); {tick}(0x{nxt:06x}); }}\n')
            else: w(f'\tLENGTH(0x{a:06x}, {ln}); {tick}(0x{nxt:06x});\n')
            if falls:
                if (insns[i + 1][0] if i + 1 < len(insns) else None) != nxt:
                    if nxt in body: w(f'\tgoto L_{nxt:06x};\n')
                    else: w(f'\tpc_ = 0x{nxt:06x}; LEAVING(); JUMP(0x{nxt:06x}); return;\n')
            else: w(f'\tPC = 0x{nxt:06x}; goto dispatch;\n')
        w('dispatch:\n\tswitch (PC) {\n' + ''.join(f'\tcase 0x{a:06x}: goto L_{a:06x};\n' for a in sorted(need)))
        w(f'\t}}\n\trec::cycles = cyc; LEAVE(0x{entry:06x}); JUMP(PC);\n}}\n')
    w('\n' + ''.join(f'static void t_{e:06x}(v60_device &c) {{ static_cast<v60_gen_{game} &>(c).f_{e:06x}(); }}\n' for e, _ in funcs))
    w('\nstatic const rec_entry table[] = {\n' + ''.join(f'\t{{ 0x{e:06x}, t_{e:06x} }},\n' for e in sorted(entries)))
    w('};\n')
    w('static const uint32_t watched[][2] = { ' + ''.join(f'{{ 0x{x:x}, 0x{y:x} }}, ' for x, y in watched) + '{ 1, 0 } };\n')
    w(f'extern const rec_game rec_game_{game}; const rec_game rec_game_{game} = {{ "{game}", table, {len(funcs)}, watched }};\n')
    o.close()
    print(f'{len(funcs)} functions: {native} instructions native, {via} via MAME\'s handler; {left} reads left to run time; waiting loops: {" ".join(f"{x:x}" for x in sorted(waits))}')

emit(sys.argv[3], sys.argv[4], sys.argv[5])
