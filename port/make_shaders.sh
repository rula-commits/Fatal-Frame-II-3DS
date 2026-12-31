#!/bin/bash
# make_shaders.sh picasso: assembles shaders/*.v.pica into the headers the game is built with
cd "$(dirname "$0")" || exit 1
for n in quad mesh mesh_lit mesh_quick shadow; do
    "$1" -o /tmp/$n.$$.shbin shaders/$n.v.pica || exit 1
    python3 -I - $n /tmp/$n.$$.shbin shaders/$n.v.pica <<'P' || exit 1
import collections, re, sys
n, b, src = sys.argv[1:4]
seen = collections.Counter()
for line in open(src):
    m = re.match(r'\s*\w+\s+(out\w+)(?:\.(\w+))?\s*,', line)
    for c in (m[2] or 'xyzw') if m else '':
        seen[m[1] + '.' + c] += 1
twice = [k for k, v in seen.items() if v > 1]
if twice:
    sys.exit(f'{src}: written twice, which the chip does not allow: {twice}')
d = open(b, 'rb').read()
text = (f'/* shaders/{n}.v.pica, assembled with picasso (make_shaders.sh). */\n'
        f'alignas(4) static const unsigned char {n}_shbin[{len(d)}] = {{' + ','.join(map(str, d)) + '};\n')
import os
if not os.path.exists(f"{n}_shbin.h") or open(f"{n}_shbin.h").read() != text:
    open(f'{n}_shbin.h', 'w').write(text); print('assembled', n)
P
    rm -f /tmp/$n.$$.shbin
done
