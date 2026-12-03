#!/usr/bin/env python3
"""Snap an image's off-colours to the real frontend palette (no resizing).

    python tools/fix_frontend_palette.py femenu.bmp              # fixes in place (keeps a .orig copy)
    python tools/fix_frontend_palette.py *.bmp --out fixed/      # writes fixed copies instead
    python tools/fix_frontend_palette.py cityback.bmp --ref original/cityback.bmp
    python tools/fix_frontend_palette.py art.png --dither

Every pixel becomes the nearest colour of the palette. Default palette: the main menu's
16 colours (same as make_frontend_bmp.py). --ref takes the palette from a 4/8-bit BMP
(use the extracted original of the screen you are editing: each stock screen has its own).
Output is a 4-bit BMP when the palette has <=16 colours, else 8-bit. Needs Pillow.
"""
import argparse, os, shutil, struct, sys, warnings
warnings.simplefilter("ignore")
from PIL import Image

MENU = [(8, 8, 8), (156, 140, 49), (214, 206, 189), (90, 66, 0), (181, 173, 132), (132, 107, 0),
        (115, 107, 82), (156, 148, 107), (198, 181, 156), (49, 41, 33), (255, 255, 247),
        (99, 90, 66), (132, 123, 90), (82, 74, 57), (173, 156, 74), (140, 115, 16)]


def to15(c):  # PSX 5-5-5, expanded the way the loader does
    v = c >> 3
    return (v << 3) | (v >> 2)


def ref_palette(path):
    d = open(path, "rb").read()
    bits = struct.unpack("<H", d[28:30])[0]
    if bits > 8:
        sys.exit(f"--ref {path}: need a 4/8-bit (palette) BMP, got {bits}-bit")
    hdr = struct.unpack("<I", d[14:18])[0]
    n = struct.unpack("<I", d[46:50])[0] or (1 << bits)
    pal = [tuple(to15(c) for c in (d[14 + hdr + i * 4 + 2], d[14 + hdr + i * 4 + 1], d[14 + hdr + i * 4])) for i in range(n)]
    return list(dict.fromkeys(pal))  # unique, order kept


def write_bmp(path, img, pal):
    w, h = img.size
    bits = 4 if len(pal) <= 16 else 8
    ncol = 1 << bits
    row = ((w * bits + 31) // 32) * 4
    ptab = b"".join(bytes((b, g, r, 0)) for r, g, b in pal) + b"\0\0\0\0" * (ncol - len(pal))
    off = 54 + len(ptab)
    out = bytearray(b"BM" + struct.pack("<IHHI", off + row * h, 0, 0, off))
    out += struct.pack("<IiiHHIIiiII", 40, w, h, 1, bits, 0, row * h, 2835, 2835, ncol, 0)
    out += ptab
    px = img.tobytes()
    for y in range(h - 1, -1, -1):
        line = px[y * w:(y + 1) * w]
        if bits == 4:
            line = bytes((line[x] << 4) | (line[x + 1] if x + 1 < w else 0) for x in range(0, w, 2))
        out += line + b"\0" * (row - len(line))
    open(path, "wb").write(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("files", nargs="+")
    ap.add_argument("--ref")
    ap.add_argument("--out", help="write fixed copies into this folder instead of in place")
    ap.add_argument("--dither", action="store_true")
    a = ap.parse_args()

    pal = ref_palette(a.ref) if a.ref else MENU
    flat = [c for rgb in pal for c in rgb]
    p = Image.new("P", (1, 1))
    p.putpalette(flat + list(pal[0]) * (256 - len(pal)))  # pad with colour 0: never picked over a real one

    for f in a.files:
        img = Image.open(f).convert("RGB")
        total = img.width * img.height
        have = set(img.getdata())
        off = sum(1 for c in have if tuple(to15(v) for v in c) not in set(pal))
        q = img.quantize(palette=p, dither=Image.Dither.FLOYDSTEINBERG if a.dither else Image.Dither.NONE)
        if a.out:
            os.makedirs(a.out, exist_ok=True)
            dst = os.path.join(a.out, os.path.basename(os.path.splitext(f)[0]) + ".bmp")
        else:
            dst = os.path.splitext(f)[0] + ".bmp"
            if os.path.exists(f) and not os.path.exists(f + ".orig"):
                shutil.copyfile(f, f + ".orig")
        write_bmp(dst, q, pal)
        print(f"{f}: {len(have)} colours, {off} off-palette -> {dst} ({len(pal)}-colour, {img.width}x{img.height})")


if __name__ == "__main__":
    main()
