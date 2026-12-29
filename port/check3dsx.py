"""Compare what the console will have in memory (from the .3dsx) with what the
linker intended (from the ELF), after simulating port/hi_copy.s."""
import struct, subprocess, sys

def segments(p):
    d = open(p, "rb").read()
    phoff, = struct.unpack_from("<I", d, 28)
    phsize, phnum = struct.unpack_from("<HH", d, 42)
    out = []
    for i in range(phnum):
        t, off, va, pa, fsz, msz, fl, al = struct.unpack_from("<8I", d, phoff + i * phsize)
        if t == 1:
            out.append((va, pa, d[off:off + fsz], msz))
    return out

sym = {}
for line in subprocess.check_output(["arm-none-eabi-nm", sys.argv[1]], text=True).split("\n"):
    f = line.split()
    if len(f) == 3:
        sym[f[2]] = int(f[0], 16)

size = sym["__bss_end__"]
mem = bytearray(size)
loaded = bytearray(size)                       # what must be mapped by the loader
for va, _, blob, msz in segments(sys.argv[2]):
    end = min(va + msz, size)
    mem[va:va + len(blob)] = blob
    loaded[va:end] = b"\1" * (end - va)
assert loaded[sym["__bss_start__"]:size].count(1) == size - sym["__bss_start__"], "bss not fully mapped"

lo, hs, he = sym["__hi_load_start"], sym["__hi_start"], sym["__hi_end"]
mem[hs:he] = mem[lo:lo + (he - hs)]

bad = 0
for va, pa, blob, msz in segments(sys.argv[1]):
    if blob and bytes(mem[va:va + len(blob)]) != blob:
        first = next(i for i in range(len(blob)) if mem[va + i] != blob[i])
        print("differs: segment at %#x, first at %#x" % (va, va + first)); bad += 1
    else:
        print("segment %#10x  %8d bytes in file: same" % (va, len(blob)))
print("program ends at %#x (%.1f MB from 0x100000)" % (size, (size - 0x100000) / 1048576))
sys.exit(1 if bad else 0)
