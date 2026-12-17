#!/usr/bin/env python3
"""Draws the notebook's own icon, book_newline_{default,hover,pressed}.png (16x16), in the style of the vanilla
book tool icons: tan outline; grey fill + white outline when hovered; grey fill + black outline when pressed.

    python3 tools/preview/make_icons.py          writes into the resource pack's textures/notebook/
"""
from pathlib import Path

from PIL import Image

OUT = Path(__file__).resolve().parents[2] / "mod" / "resources" / "minecraft_resource_packs" / "notebook" / "textures" / "notebook"
TAN, GREY, WHITE, BLACK = (187, 162, 134, 255), (155, 155, 155, 255), (255, 255, 255, 255), (0, 0, 0, 255)

# a "return" arrow: down the right side, then left, with an arrow head
POINTS = {(x, 9) for x in range(2, 13)} | {(12, y) for y in range(3, 10)} | {(3, 8), (4, 7), (3, 10), (4, 11)}


def icon(fill, line):
    image = Image.new("RGBA", (16, 16), (0, 0, 0, 0))
    if fill:
        for x in range(16):
            for y in range(16):
                image.putpixel((x, y), fill)
    for point in POINTS:
        image.putpixel(point, line)
    return image


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    icon(None, TAN).save(OUT / "book_newline_default.png")
    icon(GREY, WHITE).save(OUT / "book_newline_hover.png")
    icon(GREY, BLACK).save(OUT / "book_newline_pressed.png")
    print("wrote book_newline_{default,hover,pressed}.png to", OUT)
