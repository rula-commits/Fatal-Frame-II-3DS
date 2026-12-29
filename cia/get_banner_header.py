#!/usr/bin/env python3
"""Make banner_cgfx_header.bin, which make_cia.py needs.

usage: python3 -I get_banner_header.py <path to OpenSK-New3DS>

The bytes are bannertool's static banner model header (BSD-2-Clause,
Steveice10), taken from the text constant in engine/app/ctr/banner93.py of
https://github.com/ponuno/OpenSK-New3DS (tag 0.2). Nothing from that file is run."""
import base64, os, re, sys, zlib
src = open(os.path.join(sys.argv[1], "engine/app/ctr/banner93.py")).read()
text = re.search(r'_CGFX_HEADER_B85 = """(.*?)"""', src, re.S).group(1)
blob = zlib.decompress(base64.b85decode("".join(text.split())))
assert len(blob) == 0x1580 and blob[:4] == b"CGFX"
open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "banner_cgfx_header.bin"), "wb").write(blob)
