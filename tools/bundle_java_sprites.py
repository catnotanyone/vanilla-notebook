#!/usr/bin/env python3
"""Copy the Java mod's scroll arrows into the resource pack (MIT licence, see THIRD_PARTY_LICENSE_Vanilla-Notebook.txt).

    python3 tools/bundle_java_sprites.py <Minecraft-Vanilla-Notebook source folder>

next_book (green up arrow) -> nb_arrow_up_{default,pressed}.png, last_book (red down arrow) -> nb_arrow_down_{default,pressed}.png.
"unfocused" is the normal look, "focused" the pressed one. Written as RGBA PNGs into textures/notebook/.
"""
import sys
from pathlib import Path

from PIL import Image

SPRITES = {"next_book": "nb_arrow_up", "last_book": "nb_arrow_down"}
STATES = {"unfocused": "default", "focused": "pressed"}


def main(source):
    base = next(Path(source).rglob("textures/gui/sprites"), None)
    if base is None:
        sys.exit("textures/gui/sprites not found under " + source)
    out = Path(__file__).resolve().parent.parent / "mod/resources/minecraft_resource_packs/notebook/textures/notebook"
    out.mkdir(parents=True, exist_ok=True)
    for sprite, name in SPRITES.items():
        for state, suffix in STATES.items():
            Image.open(base / sprite / f"{state}.png").convert("RGBA").save(out / f"{name}_{suffix}.png")
    print("wrote", ", ".join(f"{n}_{s}.png" for n in SPRITES.values() for s in STATES.values()))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
