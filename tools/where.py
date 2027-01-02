#!/usr/bin/env python3
"""Names for the numbers in stuck.txt.
    where.py ff2_lto.elf stuck.txt
The program must be the very build that wrote the file.  The list starts with the oldest call.
After the place where the game stands come leftovers of earlier calls."""
import re, subprocess, sys
elf, text = sys.argv[1], open(sys.argv[2]).read()
for who, words in re.findall(r"^([^:\n]*calls):((?: [0-9a-f]+)+)$", text, re.M):
    print(who)
    at = ["%x" % (int(w, 16) - 4) for w in words.split()]
    out = subprocess.run(["arm-none-eabi-addr2line", "-Cfe", elf] + at, capture_output=True, text=True, check=True).stdout.split("\n")
    for i, a in enumerate(at):
        print("  %s  %s  %s" % (a, out[2 * i], out[2 * i + 1].split("/")[-1]))
