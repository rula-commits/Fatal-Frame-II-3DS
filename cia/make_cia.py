#!/usr/bin/env python3
"""Turn obj/ff2.elf into an installable .cia (New 3DS).

usage: make_cia.py <ff2.elf> <out.cia> <makerom> [out.cxi]

The icon and banner are plain lettering, with no game art.  The banner layout,
LZ11 packer and RGBA4444 tiling follow engine/app/ctr/banner93.py of
OpenSK-New3DS (MIT, see LICENSE.opensk); banner_cgfx_header.bin is bannertool's
static banner model header (BSD-2-Clause, Steveice10)."""
import os, re, struct, subprocess, sys, tempfile
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSerif-Bold.ttf"


def patched_elf(src, out):
    """makerom wants the program as it is loaded: the data part starting where
    the loader puts it (port/hi_copy.s moves it up afterwards), and reaching to
    the end of the zeroed memory, which covers the PS2's addresses."""
    d = bytearray(open(src, "rb").read())
    syms = subprocess.run(["arm-none-eabi-nm", src], capture_output=True, text=True, check=True).stdout
    sym = {p[2]: int(p[0], 16) for p in (l.split() for l in syms.splitlines()) if len(p) == 3}
    load, end = sym["__hi_load_start"], sym["__bss_end__"]
    phoff, = struct.unpack_from("<I", d, 28)
    entsize, num = struct.unpack_from("<HH", d, 42)
    done = 0
    for i in range(num):
        at = phoff + i * entsize
        typ, off, vaddr, paddr, filesz, memsz, flags, align = struct.unpack_from("<8I", d, at)
        if typ == 1 and flags == 6:
            assert paddr == load and vaddr == sym["__hi_start"]
            memsz = (end - load + 0xFFF) & ~0xFFF
            struct.pack_into("<8I", d, at, typ, off, load, load, filesz, memsz, flags, align)
            done += 1
    assert done == 1
    open(out, "wb").write(d)


def check_calls(elf):
    """A .cia may only make the system calls its settings list, so check all of them."""
    rsf = open(os.path.join(HERE, "ff2.rsf")).read()
    allowed = {int(n) for n in re.findall(r"^    [A-Za-z0-9]+: (\d+)$", rsf, re.M)}
    dis = subprocess.run(["arm-none-eabi-objdump", "-d", elf, "--no-show-raw-insn"],
                         capture_output=True, text=True, check=True).stdout
    missing = {int(n, 16) for n in re.findall(r"\tsvc\t(0x[0-9a-f]+)", dis)} - allowed
    if missing:
        sys.exit("ff2.rsf lacks system calls: %s" % ", ".join(map(hex, sorted(missing))))


def morton_pixels(img):
    """Pixels of an image in the console's order: 8x8 tiles, Z order inside."""
    w, h = img.size
    px = img.load()
    for ty in range(0, h, 8):
        for tx in range(0, w, 8):
            for i in range(64):
                x = (i & 1) | ((i >> 1) & 2) | ((i >> 2) & 4)
                y = ((i >> 1) & 1) | ((i >> 2) & 2) | ((i >> 3) & 4)
                yield px[tx + x, ty + y]


def lettering(size, lines):
    img = Image.new("RGB", size, (16, 4, 6))
    g = ImageDraw.Draw(img)
    for text, points, y, colour in lines:
        f = ImageFont.truetype(FONT, points)
        g.text((size[0] / 2, y), text, font=f, fill=colour, anchor="mm")
    return img


def smdh(out):
    big = lettering((48, 48), [("FF2", 19, 18, (232, 224, 214)), ("3DS", 12, 37, (190, 40, 48))])
    if os.environ.get("FF2_ICON"):  # a square picture of your own, for your own console
        big = Image.open(os.environ["FF2_ICON"]).convert("RGB").resize((48, 48), Image.LANCZOS)
    small = big.resize((24, 24), Image.LANCZOS)
    def text(s, n):
        return s.encode("utf-16-le")[:2 * n - 2].ljust(2 * n, b"\0")
    title = text("FF2 3DS", 64) + text("Fatal Frame II, personal port test", 128) + text("Homebrew", 64)
    settings = bytes(16) + struct.pack("<I", 0x7FFFFFFF) + bytes(12) + struct.pack("<IHHfI", 0x101, 0, 0, 0.0, 0)
    def rgb565(img):
        return b"".join(struct.pack("<H", ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
                        for r, g, b in morton_pixels(img))
    data = b"SMDH" + bytes(4) + title * 16 + settings + bytes(8) + rgb565(small) + rgb565(big)
    assert len(data) == 0x36C0, hex(len(data))
    open(out, "wb").write(data)


def lz11(data):
    out = bytearray(struct.pack("<I", 0x11 | (len(data) << 8)))
    table, p, n = {}, 0, len(data)
    def note(k):
        if k + 3 <= n:
            table.setdefault(data[k:k + 3], []).append(k)
    while p < n:
        flag_at, flags = len(out), 0
        out.append(0)
        for bit in range(8):
            if p >= n:
                break
            best, disp = 0, 0
            for q in reversed(table.get(data[p:p + 3], [])[-64:]):
                if p - q > 0x1000:
                    break
                run, most = 0, min(n - p, 0x1110)
                while run < most and data[q + run] == data[p + run]:
                    run += 1
                if run > best:
                    best, disp = run, p - q
                    if run == most:
                        break
            if best >= 3:
                flags |= 0x80 >> bit
                d = disp - 1
                if best <= 0x10:
                    out += bytes((((best - 1) << 4) | (d >> 8), d & 0xFF))
                elif best <= 0x110:
                    v = best - 0x11
                    out += bytes((v >> 4, ((v & 0xF) << 4) | (d >> 8), d & 0xFF))
                else:
                    v = best - 0x111
                    out += bytes((0x10 | (v >> 12), (v >> 4) & 0xFF, ((v & 0xF) << 4) | (d >> 8), d & 0xFF))
                for k in range(p, p + best):
                    note(k)
                p += best
            else:
                out.append(data[p])
                note(p)
                p += 1
        out[flag_at] = flags
    return bytes(out)


def unlz11(data):
    size = struct.unpack_from("<I", data)[0] >> 8
    out, p = bytearray(), 4
    while len(out) < size:
        flags = data[p]; p += 1
        for bit in range(8):
            if len(out) >= size:
                break
            if not flags & (0x80 >> bit):
                out.append(data[p]); p += 1
                continue
            ind = data[p] >> 4
            if ind == 0:
                n = (((data[p] & 0xF) << 4) | (data[p + 1] >> 4)) + 0x11
                d = (((data[p + 1] & 0xF) << 8) | data[p + 2]) + 1; p += 3
            elif ind == 1:
                n = (((data[p] & 0xF) << 12) | (data[p + 1] << 4) | (data[p + 2] >> 4)) + 0x111
                d = (((data[p + 2] & 0xF) << 8) | data[p + 3]) + 1; p += 4
            else:
                n = ind + 1
                d = (((data[p] & 0xF) << 8) | data[p + 1]) + 1; p += 2
            for _ in range(n):
                out.append(out[-d])
    return bytes(out)


def silent_cwav(rate=32000, frames=8000):
    """One channel of silence, 16 bits, a quarter of a second."""
    info_size, data_size = 0x40, 0x20 + frames * 2
    head = struct.pack("<4sHHIIHHHHIIHHII", b"CWAV", 0xFEFF, 0x40, 0x02010000, 0x40 + info_size + data_size, 2, 0,
                       0x7000, 0, 0x40, info_size, 0x7001, 0, 0x40 + info_size, data_size).ljust(0x40, b"\0")
    info = struct.pack("<4sIBBHIIIII", b"INFO", info_size, 1, 0, 0, rate, 0, frames, 0, 1)
    info += struct.pack("<HHI", 0x7100, 0, 0xC)                  # to the channel record, from the count
    info += struct.pack("<HHIHHII", 0x1F00, 0, 0x18, 0, 0, 0xFFFFFFFF, 0)  # samples, then no ADPCM
    return head + info.ljust(info_size, b"\0") + struct.pack("<4sI", b"DATA", data_size).ljust(data_size, b"\0")


def banner_from_icon(path):
    """The icon's picture on the left, fading into its own dark, and the name beside it."""
    pic = Image.open(path).convert("RGB")
    side = min(pic.size)
    pic = pic.crop(((pic.width - side) // 2, (pic.height - side) // 2, (pic.width + side) // 2, (pic.height + side) // 2))
    dark = (10, 7, 9)
    img = Image.new("RGB", (256, 128), dark)
    fade = Image.new("L", (128, 128), 255)
    for x in range(100, 128):
        fade.paste(255 * (127 - x) // 27, (x, 0, x + 1, 128))
    img.paste(pic.resize((128, 128), Image.LANCZOS), (0, 0), fade)
    g = ImageDraw.Draw(img)
    for text, points, y, colour in [("FATAL", 26, 36, (232, 224, 214)), ("FRAME II", 22, 66, (232, 224, 214)),
                                    ("3DS port", 14, 96, (205, 50, 56))]:
        g.text((190, y), text, font=ImageFont.truetype(FONT, points), fill=colour, anchor="mm")
    return img


def upright(header, shape):
    """The panel, 26 by 13 as it comes, stood on end for a picture lying on its side."""
    h = bytearray(header)
    assert struct.unpack_from("<20f", h, 0x1508) == (-13, -7.5, 0, 0, 0, 13, -7.5, 0, 1, 0, -13, 5.5, 0, 0, 1, 13, 5.5, 0, 1, 1)
    assert struct.unpack_from("<2f", h, 0xDC8) == (26, 13)
    tall = 19.5
    x, low, high = tall * shape / 2, -1 - tall / 2, -1 + tall / 2
    struct.pack_into("<20f", h, 0x1508, -x, low, 0, 0, 1, x, low, 0, 0, 0, -x, high, 0, 1, 1, x, high, 0, 1, 0)
    struct.pack_into("<2f", h, 0xDC8, 2 * x, tall)  # the box it is in
    return bytes(h)


def in_16_steps(img):
    """The banner has 16 steps of each colour: spread what is lost, so that dark parts show no bands."""
    grey = Image.new("P", (1, 1))
    grey.putpalette([i // 3 * 17 for i in range(48)] + [255] * 720)
    return Image.merge("RGB", [c.convert("RGB").quantize(palette=grey, dither=Image.FLOYDSTEINBERG).convert("L") for c in img.split()])


def banner(out):
    img = lettering((256, 128), [("FATAL FRAME II", 24, 52, (232, 224, 214)),
                                 ("3DS port test", 16, 88, (190, 40, 48))])
    header = open(os.path.join(HERE, "banner_cgfx_header.bin"), "rb").read()
    if os.environ.get("FF2_BANNER"):  # a picture of your own, for your own console: 2 to 1, or upright
        img = Image.open(os.environ["FF2_BANNER"]).convert("RGB")
        if img.height > img.width:
            header = upright(header, img.width / img.height)
            img = img.resize((128, 256), Image.LANCZOS).transpose(Image.ROTATE_270)  # its top to the right
        img = in_16_steps(img.resize((256, 128), Image.LANCZOS))
    elif os.environ.get("FF2_ICON"):
        img = banner_from_icon(os.environ["FF2_ICON"])
    def rgba4444(c):
        r, g, b = c
        return ((r >> 4) << 12) | ((g >> 4) << 8) | ((b >> 4) << 4) | 0xF
    tiles = b"".join(struct.pack("<H", rgba4444(c)) for c in morton_pixels(img))
    cgfx = header + tiles
    assert len(cgfx) == 0x11580 and struct.unpack_from("<I", cgfx, 0x0C)[0] == len(cgfx)
    packed = lz11(cgfx)
    assert unlz11(packed) == cgfx
    end = 0x88 + len(packed)
    sound_at = (end + 0xF) & ~0xF
    head = bytearray(0x88)
    head[0:4] = b"CBMD"
    struct.pack_into("<I", head, 0x08, 0x88)
    struct.pack_into("<I", head, 0x84, sound_at)
    open(out, "wb").write(bytes(head) + packed + bytes(sound_at - end) + silent_cwav())


def main():
    elf, cia, makerom = sys.argv[1:4]
    check_calls(elf)
    with tempfile.TemporaryDirectory() as t:
        p = lambda n: os.path.join(t, n)
        patched_elf(elf, p("ff2.elf"))
        smdh(p("icon.smdh"))
        banner(p("banner.bnr"))
        rsf = open(os.path.join(HERE, "ff2.rsf")).read()
        open(p("ff2.rsf"), "w").write(rsf)
        common = ["-rsf", p("ff2.rsf"), "-elf", p("ff2.elf"),
                  "-icon", p("icon.smdh"), "-banner", p("banner.bnr")]
        subprocess.run([makerom, "-f", "cia", "-target", "t"] + common + ["-o", cia], check=True)
        if len(sys.argv) > 4:
            subprocess.run([makerom, "-f", "ncch", "-target", "t"] + common + ["-o", sys.argv[4]], check=True)


main()
