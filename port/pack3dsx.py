#!/usr/bin/env python3
"""Pack an ELF linked with port/3ds_hi.ld into a .3dsx.

The loader puts the three segments one after another at 0x00100000, so the
program is already where it was linked and needs no relocation entries.  The
data segment holds the image of .hi, which port/hi_copy.s moves up at start."""
import struct, sys


def read_elf(path):
    d = open(path, "rb").read()
    shoff, = struct.unpack_from("<I", d, 32)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", d, 46)
    sec = [struct.unpack_from("<10I", d, shoff + i * shentsize) for i in range(shnum)]
    strtab = sec[shstrndx][4]
    cstr = lambda off: d[off:d.index(b"\0", off)].decode("latin1")
    sections = {cstr(strtab + s[0]): s for s in sec}
    symtab = next(s for s in sec if s[1] == 2)
    names = sec[symtab[6]][4]
    symbols = {}
    for off in range(symtab[4], symtab[4] + symtab[5], 16):
        name, value = struct.unpack_from("<II", d, off)
        if name:
            symbols[cstr(names + name)] = value
    return d, sections, symbols


def main(src, out):
    d, sections, sym = read_elf(src)
    base = 0x100000
    load, end = sym["__hi_load_start"], sym["__bss_end__"]
    alloc = [(n, s) for n, s in sections.items() if s[2] & 2 and s[5]]
    rodata = sections[".ARM.extab"][3] & ~0xFFF

    def image(lo, hi):
        buf = bytearray(hi - lo)
        for name, s in alloc:
            stype, addr, offset, size = s[1], s[3], s[4], s[5]
            if stype != 8 and lo <= addr < hi:
                if addr + size > hi:
                    sys.exit("section %s does not fit its segment" % name)
                buf[addr - lo:addr - lo + size] = d[offset:offset + size]
        return bytes(buf)

    code = image(base, rodata)
    ro = image(rodata, load)
    s = sections[".hi"]
    if s[3] != sym["__hi_start"]:
        sys.exit("unexpected .hi address")
    data = d[s[4]:s[4] + s[5]]
    data += bytes(-len(data) % 4)
    if load + len(data) > sym["__hi_start"]:
        sys.exit("the data image reaches the address it is moved to")
    data_size = (end - load + 3) & ~3
    head = struct.pack("<4sHHIIIIII", b"3DSX", 32, 8, 0, 0,
                       len(code), len(ro), data_size, data_size - len(data))
    open(out, "wb").write(head + bytes(3 * 8) + code + ro + data)
    print("code %#x  rodata %#x  data %#x (of which zero %#x)  program %.1f MB  file %d bytes"
          % (len(code), len(ro), data_size, data_size - len(data),
             (load + data_size - base) / 1048576, 32 + 24 + len(code) + len(ro) + len(data)))


main(sys.argv[1], sys.argv[2])
