import sys, subprocess, collections
exe, f, pics = sys.argv[1], sys.argv[2], float(sys.argv[3])
rows = [l.split() for l in open(f)]
pcs = sorted({r[1] for r in rows})
out = subprocess.run(['addr2line', '-e', exe, '-f', '-C', '-i', '-a'] + pcs, capture_output=True, text=True).stdout.split('\n')
info = {}; cur = None
for l in out:
    if l.startswith('0x'): cur = f'{int(l,16):x}'; info[cur] = []
    elif cur and l: info[cur].append(l)
def where(pc):
    v = info.get(pc, ['?', '?'])
    fr = list(zip(v[0::2], v[1::2]))
    mine = [(a, b) for a, b in fr if '/src/' in b and 'mame_lite' not in b] or fr
    a, b = mine[0]
    top = fr[-1][0].split('(')[0].split('::')[-1] if fr else '?'
    return f"{b.split('/')[-1].split(' ')[0]:<28} in {top[:40]}"
tot = collections.defaultdict(lambda: [0, 0, 0, 0]); side = collections.defaultdict(lambda: [0, 0, 0])
for t, pc, n, l1, l2, wb in rows:
    k = ('game ' if t == '-1' else 'draw ') + where(pc)
    for i, v in enumerate((n, l1, l2, wb)): tot[k][i] += int(v)
    s = side['game' if t == '-1' else 'draw']
    s[0] += int(l1); s[1] += int(l2); s[2] += int(wb)
for k, s in side.items(): print(f'{k}: a picture {s[0]*32/pics/1e6:.2f} MB from L2, {s[1]*32/pics/1e6:.2f} MB read from memory, {s[2]*32/pics/1e6:.2f} written')
for k, v in sorted(tot.items(), key=lambda x: -x[1][2] - x[1][3])[:int(sys.argv[4]) if len(sys.argv) > 4 else 25]: print(f'{v[2]*32/pics/1e3:8.0f} KB read {v[3]*32/pics/1e3:7.0f} KB written {v[1]*32/pics/1e3:8.0f} L1  {k}')
