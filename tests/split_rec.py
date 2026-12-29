#!/usr/bin/env python3
"""Splits the generated C++ into parts that compile side by side: split_rec.py rec.cpp <game> <parts> <out dir>"""
import glob, os, re, sys
src, game, parts, out = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4]
s = open(src).read()
first = s.index('\nvoid v60_gen_') + 1
last = s.index('\nstatic void t_') + 1
head, table = s[:first], s[last:]
funcs = re.split(r'(?m)^(?=void v60_gen_)', s[first:last])[1:]
def write(name, text):
    if not os.path.exists(name) or open(name).read() != text: open(name, 'w').write(text)
size, bins = [0] * parts, [[] for _ in range(parts)]
for f in sorted(funcs, key=len, reverse=True):
    i = size.index(min(size)); size[i] += len(f); bins[i].append(f)
for i, b in enumerate(bins):
    if b: write(f'{out}/rec_{game}_{i:02d}.cpp', head + ''.join(b))
write(out + f'/rec_{game}_table.cpp', head + table)
# every game with code in there
games = sorted(re.search(r'rec_(\w+)_table', f)[1] for f in glob.glob(out + '/rec_*_table.cpp'))
open(out + '/rec_games.cpp', 'w').write('#include "rec_rt.h"\n' + ''.join(f'extern const rec_game rec_game_{g};\n' for g in games) +
    'extern const rec_game *const rec_games[]; const rec_game *const rec_games[] = { ' + ''.join(f'&rec_game_{g}, ' for g in games) + 'nullptr };\n')
print(len(funcs), 'functions in', sum(map(bool, bins)), 'parts')
