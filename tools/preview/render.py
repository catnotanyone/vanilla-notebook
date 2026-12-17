#!/usr/bin/env python3
"""Draws the operations printed by preview_ops into a PNG, with the pack's real art and bitmap font.

    render.py <ops.tsv> <out.png> <width> <height> <pack folder>

It mirrors what Mod.cpp does with the same operations (9-slice with the textures' json, integer GUI scale,
glyph images from font/default8.png), so what you see is what the phone should draw. Needs Pillow
(Termux: pkg install python-pillow).
"""
import json
import sys
from pathlib import Path

from PIL import Image


def main(ops_path, out_path, width, height, pack):
    art = Path(pack) / "textures" / "notebook"
    scale = max(1, min(int(height / 231), int(width / 440)))
    font = Image.open(art / "font" / "default8.png").convert("RGBA")

    def glyph_width(cp):
        cx, cy = (cp % 16) * 8, (cp // 16) * 12
        widest = -1
        for x in range(8):
            for y in range(12):
                if font.getpixel((cx + x, cy + y))[3] > 0:
                    widest = max(widest, x)
        return 3 if (widest < 0 and cp == 32) else widest + 1

    def mapped(ch):
        return ord(ch) if 32 <= ord(ch) <= 126 else 63

    def glyph(ch, color):
        cp = mapped(ch)
        w = glyph_width(cp)
        if cp == 32 or w <= 0:
            return None
        cx, cy = (cp % 16) * 8, (cp // 16) * 12 + 3
        g = font.crop((cx, cy, cx + w, cy + 8))
        r, gr, b = (color >> 16) & 255, (color >> 8) & 255, color & 255
        px = g.load()
        for y in range(8):
            for x in range(w):
                px[x, y] = (r, gr, b, px[x, y][3] * ((color >> 24) & 255) // 255)
        return g.resize((w * scale, 8 * scale), Image.NEAREST)

    def texture(path):
        name = path.split("/")[-1]
        image = Image.open(art / (name + ".png")).convert("RGBA")
        borders = None
        meta = art / (name + ".json")
        if meta.exists():
            n = json.loads(meta.read_text())["nineslice_size"]
            borders = [n, n, n, n] if isinstance(n, int) else n
        return image, borders

    def nine(image, b, w, h):
        sw, sh = image.size
        left, top, right, bottom = b
        out = Image.new("RGBA", (w, h))
        cl, ct, cr, cb = left * scale, top * scale, right * scale, bottom * scale
        if cl + cr > w:
            cl = w * cl // max(1, cl + cr); cr = w - cl
        if ct + cb > h:
            ct = h * ct // max(1, ct + cb); cb = h - ct
        xs, ys = [0, left, sw - right, sw], [0, top, sh - bottom, sh]
        dx, dy = [0, cl, w - cr, w], [0, ct, h - cb, h]
        for i in range(3):
            for j in range(3):
                sx, sy = xs[i], ys[j]
                sw2, sh2 = xs[i + 1] - xs[i], ys[j + 1] - ys[j]
                if i == 1 and sw2 <= 0:
                    sx, sw2 = min(max(left, 0), sw - 1), 1
                if j == 1 and sh2 <= 0:
                    sy, sh2 = min(max(top, 0), sh - 1), 1
                tw, th = dx[i + 1] - dx[i], dy[j + 1] - dy[j]
                if sw2 > 0 and sh2 > 0 and tw > 0 and th > 0:
                    piece = image.crop((sx, sy, sx + sw2, sy + sh2)).resize((tw, th), Image.NEAREST)
                    out.alpha_composite(piece, (dx[i], dy[j]))
        return out

    canvas = Image.new("RGBA", (int(width), int(height)), (135, 190, 235, 255))  # a fake game: sky and grass
    canvas.paste(Image.new("RGBA", (int(width), int(height) // 2), (95, 150, 60, 255)), (0, int(height) // 2))

    for line in Path(ops_path).read_text().splitlines():
        kind, x, y, w, h, color, tex, sliced, text = (line.split("\t") + [""] * 9)[:9]
        x, y, w, h, color = float(x), float(y), float(w), float(h), int(color, 16)
        if kind == "fill":
            overlay = Image.new("RGBA", (max(1, int(w)), max(1, int(h))),
                                ((color >> 16) & 255, (color >> 8) & 255, color & 255, (color >> 24) & 255))
            canvas.alpha_composite(overlay, (int(x), int(y)))
        elif kind == "image":
            image, borders = texture(tex)
            if sliced == "1":
                image = nine(image, borders, int(round(w)), int(round(h))) if borders else image.resize((int(w), int(h)), Image.NEAREST)
                canvas.alpha_composite(image, (int(x), int(y)))
            else:  # keeps its own size, centred in the box
                image = image.resize((image.width * scale, image.height * scale), Image.NEAREST)
                canvas.alpha_composite(image, (int(x + (w - image.width) / 2), int(y + (h - image.height) / 2)))
        else:
            pen = x
            for ch in text:
                g = glyph(ch, color)
                if g:
                    canvas.alpha_composite(g, (int(pen), int(y)))
                pen += (glyph_width(mapped(ch)) + 1) * scale
    canvas.convert("RGB").save(out_path)


if __name__ == "__main__":
    if len(sys.argv) != 6:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2], float(sys.argv[3]), float(sys.argv[4]), sys.argv[5])
