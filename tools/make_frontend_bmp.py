#!/usr/bin/env python3
"""Turn any image into a JERICHO frontend background that matches the real one.

The stock Driver 2 menu background (DATA/GFX.RAW) is 640x512, 4-bit: 16 colours, each
5-5-5 PSX colour. This quantises your picture to exactly that palette and writes a
4-bit BMP the game loads from JERICHO/CORE/custom_frontend/femenu.bmp.

    python tools/make_frontend_bmp.py my_art.png                       # -> JERICHO/CORE/custom_frontend/femenu.bmp
    python tools/make_frontend_bmp.py my_art.png out.bmp --fit cover --no-dither
    python tools/make_frontend_bmp.py my_art.png --truecolor           # 24-bit, no palette limit

Needs Pillow (pip install pillow).
"""
import argparse, os, struct, sys
from PIL import Image

W, H = 640, 512
# The stock background's CLUT (GFX.RAW @0x58000, first 16 entries), expanded from 5 bits.
PALETTE = [(8, 8, 8), (156, 140, 49), (214, 206, 189), (90, 66, 0), (181, 173, 132),
           (132, 107, 0), (115, 107, 82), (156, 148, 107), (198, 181, 156), (49, 41, 33),
           (255, 255, 247), (99, 90, 66), (132, 123, 90), (82, 74, 57), (173, 156, 74),
           (140, 115, 16)]


def fit(img, mode):
    img = img.convert("RGB")
    if mode == "stretch":
        return img.resize((W, H), Image.LANCZOS)
    sw, sh = img.size
    s = max(W / sw, H / sh) if mode == "cover" else min(W / sw, H / sh)
    r = img.resize((max(1, round(sw * s)), max(1, round(sh * s))), Image.LANCZOS)
    canvas = Image.new("RGB", (W, H), PALETTE[0])
    canvas.paste(r, ((W - r.width) // 2, (H - r.height) // 2))
    return canvas


def write_bmp(path, img, palette):
    """Uncompressed bottom-up BMP: 4-bit with `palette`, or 24-bit when palette is None."""
    if palette is None:
        bits, pal, row = 24, b"", (W * 3 + 3) // 4 * 4
    else:
        bits, row = 4, (W // 2 + 3) // 4 * 4
        pal = b"".join(bytes((b, g, r, 0)) for r, g, b in palette) + b"\0\0\0\0" * (16 - len(palette))
    off = 54 + len(pal)
    out = bytearray(b"BM" + struct.pack("<IHHI", off + row * H, 0, 0, off))
    out += struct.pack("<IiiHHIIiiII", 40, W, H, 1, bits, 0, row * H, 2835, 2835, 16 if bits == 4 else 0, 0)
    out += pal
    px = img.tobytes()
    for y in range(H - 1, -1, -1):
        line = px[y * W * (3 if bits == 24 else 1):(y + 1) * W * (3 if bits == 24 else 1)]
        if bits == 24:
            b = bytearray()
            for x in range(W):
                b += bytes((line[x * 3 + 2], line[x * 3 + 1], line[x * 3]))
        else:
            b = bytearray((line[x] << 4) | line[x + 1] for x in range(0, W, 2))
        out += b + b"\0" * (row - len(b))
    open(path, "wb").write(out)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    default = os.path.join(here, "..", "JERICHO", "CORE", "custom_frontend", "femenu.bmp")
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("src")
    ap.add_argument("dst", nargs="?", default=default)
    ap.add_argument("--fit", choices=("cover", "contain", "stretch"), default="cover")
    ap.add_argument("--no-dither", action="store_true")
    ap.add_argument("--truecolor", action="store_true")
    a = ap.parse_args()

    img = fit(Image.open(a.src), a.fit)
    if a.truecolor:
        write_bmp(a.dst, img, None)
    else:
        p = Image.new("P", (1, 1))
        flat = [c for rgb in PALETTE for c in rgb]
        p.putpalette(flat + list(PALETTE[0]) * (256 - len(PALETTE)))  # pad with colour 0 so only 0-15 are used
        q = img.quantize(palette=p, dither=Image.Dither.NONE if a.no_dither else Image.Dither.FLOYDSTEINBERG)
        write_bmp(a.dst, q, PALETTE)
    print("wrote", os.path.abspath(a.dst))


if __name__ == "__main__":
    sys.exit(main())
