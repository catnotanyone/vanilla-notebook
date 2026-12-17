#!/usr/bin/env python3
"""Copy the vanilla book art and font the notebook needs into its resource pack.

    python3 tools/bundle_art.py <extracted vanilla pack folder> [more folders...]

The folders are the owner's "vanilla-stripped-rp" extraction (Mojang's bedrock-samples resource pack: textures/ui,
ui, font ...). Files land in mod/resources/minecraft_resource_packs/notebook/textures/notebook/ (textures/ui/<name>
becomes textures/notebook/<name>, font/default8.png becomes textures/notebook/font/default8.png): our own folder, so no
vanilla texture is overridden in the game. At runtime the mod asks the player's active packs for the vanilla path
first (so a re-textured pack re-themes the book) and falls back to this copy.
Mojang's art is all rights reserved (Minecraft EULA): decide before publishing a release that contains it.
"""
import fnmatch, shutil, sys
from pathlib import Path

WANTED = [
    "textures/ui/book_*",
    "textures/ui/button_border*",
    "textures/ui/button_borderless*",
    "textures/ui/edit_box_indent*",
    "textures/ui/close_button*",
    "textures/ui/close_X_button*",
    "font/default8.png",
]

def target(rel: str) -> str:
    if rel.startswith("textures/ui/"):
        return "textures/notebook/" + rel[len("textures/ui/"):]
    if rel.startswith("font/"):
        return "textures/notebook/font/" + rel[len("font/"):]
    return rel

def main(folders):
    out = Path(__file__).resolve().parent.parent / "mod" / "resources" / "minecraft_resource_packs" / "notebook"
    copied = 0
    for folder in map(Path, folders):
        for f in sorted(folder.rglob("*")):
            if not f.is_file() or f.stat().st_size == 0:
                continue
            rel = f.relative_to(folder).as_posix()
            if any(fnmatch.fnmatch(rel, pat) for pat in WANTED):
                dst = out / target(rel)
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(f, dst)
                copied += 1
    print(f"{copied} files -> {out}")
    print("book_newline_*.png (the new line icon) is the notebook's own art, drawn by tools/preview/make_icons.py")

if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    main(sys.argv[1:])
