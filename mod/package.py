"""Package build/libNotebook.so as a LeviLauncher .levipack."""

import json
import sys
import zipfile
from pathlib import Path

here = Path(__file__).resolve().parent
lib = here / "build" / "libNotebook.so"
icon = here / "assets" / "icon.png"
third_license = here / ".." / "THIRD_PARTY_LICENSE_Vanilla-Notebook.txt"
license = here / ".." / "LICENSE"
out = Path(sys.argv[1]) if len(sys.argv) > 1 else here / "build" / "Notebook.mcmod"

manifest = {
    "type": "preload-native",
    "name": "Vanilla Notebook",
    "author": "Daremo",
    "description": "A notebook with pages and several books. Port of the Java mod Vanilla Notebook by Juniper (MIT). "
    "Open it with the key or the on-screen button (Mod Menu).",
    "version": "0.10.1",
    "entry": "libNotebook.so",
    "overwrite_folders": ["resources/minecraft_resource_packs/notebook"],
}
if icon.exists():
    manifest["icon"] = "icon.png"
    manifest["overwrite_files"] = ["icon.png"]

# Resource pack: the book art (textures/notebook/) and the font (textures/notebook/font/). LeviLauncher installs and activates everything under
# resources/minecraft_resource_packs/<name>/ when the mod is enabled (same layout as Connected Textures / BedrockReplay).
resources = {}
rp_root = here / "resources" / "minecraft_resource_packs"
for source in sorted(rp_root.rglob("*")):
    if source.is_file():
        resources[
            "resources/minecraft_resource_packs/"
            + source.relative_to(rp_root).as_posix()
        ] = source.read_bytes()
assert "resources/minecraft_resource_packs/notebook/manifest.json" in resources

out.parent.mkdir(parents=True, exist_ok=True)
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    z.writestr("manifest.json", json.dumps(manifest, indent=2) + "\n")
    z.write(lib, "libNotebook.so")
    z.write(third_license, "THIRD_PARTY_LICENSE_Vanilla-Notebook.txt")
    z.write(license, "LICENSE")
    if icon.exists():
        z.write(icon, "icon.png")
    for name, data in resources.items():
        z.writestr(name, data)

with zipfile.ZipFile(out) as z:
    names = sorted(z.namelist())
    expected = ["THIRD_PARTY_LICENSE_Vanilla-Notebook.txt", "LICENSE", "libNotebook.so", "manifest.json", *resources] + (
        ["icon.png"] if icon.exists() else []
    )
    assert names == sorted(expected), names
    assert json.loads(z.read("manifest.json")) == manifest
    assert z.getinfo("libNotebook.so").file_size == lib.stat().st_size
print(out, out.stat().st_size)
