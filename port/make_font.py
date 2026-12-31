#!/usr/bin/env python3
"""port/panel_font.h: the menu's letters, four bits a dot, from the two open fonts in port/fonts."""
import os
from PIL import Image, ImageDraw, ImageFont
here = os.path.dirname(os.path.abspath(__file__))
CH = ''.join(map(chr, range(32, 127))) + '\u00d7\u00b7'
SETS = (('kTitle', 'IMFellEnglishSC.ttf', 19, None, 1.0), ('kBody', 'Alegreya.ttf', 16, 650, 1.0), ('kSmall', 'Alegreya.ttf', 13, 650, 1.0))
K = 8
out = ['/* made by make_font.py; the fonts are under the SIL Open Font License (licenses/OFL-*.txt) */',
       'struct Glyph { unsigned short at; unsigned char w, h; signed char x, y; unsigned short step; }; /* step: 1/16 dot */',
       'struct Face { const Glyph *glyph; const unsigned char *bits; int rise; };']
for name, file, size, weight, _ in SETS:
    f = ImageFont.truetype(os.path.join(here, 'fonts', file), size * K, layout_engine=ImageFont.Layout.BASIC)
    if weight: f.set_variation_by_axes([weight])
    rise = round(f.getmetrics()[0] / K); bits = bytearray(); rows = []
    for c in CH:
        W, H, O = 40, 40, 6
        im = Image.new('L', (W * K, H * K)); ImageDraw.Draw(im).text((O * K, O * K), c, font=f, fill=255)
        im = im.resize((W, H), Image.BOX); box = im.point(lambda v: 255 if v > 9 else 0).getbbox()
        step = round(f.getlength(c) * 16 / K) + (18 if c == ' ' else 0)
        if not box: rows.append((len(bits), 0, 0, 0, 0, step)); continue
        g = im.crop(box); at = len(bits); w, h = g.size; q = [min(15, round((v / 255) ** 0.8 * 15)) for v in g.tobytes()]
        if len(q) & 1: q.append(0)
        bits += bytes(q[i] | q[i + 1] << 4 for i in range(0, len(q), 2))
        rows.append((at, w, h, box[0] - O, box[1] - O, step))
    out.append(f'static const unsigned char {name}Bits[{len(bits)}] = {{' + ','.join(map(str, bits)) + '};')
    out.append(f'static const Glyph {name}Glyphs[{len(rows)}] = {{' + ','.join('{%d,%d,%d,%d,%d,%d}' % r for r in rows) + '};')
    out.append(f'static const Face {name} = {{{name}Glyphs, {name}Bits, {rise}}};')
    print(name, len(bits), 'bytes')
open(os.path.join(here, 'panel_font.h'), 'w').write('\n'.join(out) + '\n')
