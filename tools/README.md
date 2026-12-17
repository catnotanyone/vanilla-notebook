# Tools

Helpers for working on the mod without the Android NDK or a phone. All of them run from anywhere, on a normal
computer or in Termux (`pkg install clang python python-pillow git curl`).

| Tool | What it does |
| --- | --- |
| `check.sh` | The whole check: host tests, the same under AddressSanitizer + UBSan, a syntax check of `mod/src/Mod.cpp` against the real preloader headers, and a packaging dry run. `check.sh --quick` runs only the host tests. |
| `fetch_deps.sh` | Downloads what the checks need into `../.deps` (preloader headers, `jni.h`). Run once before `check.sh`. |
| `fake_android/` | Tiny stand-ins for the NDK headers `Mod.cpp` includes (`android/log.h`, `asset_manager*.h`), only used by the syntax check. |
| `preview.sh` | Renders the notebook screen to PNG (`tools/out/preview_<scenario>.png`) with the pack's real art and font, for the scenarios `book`, `editing`, `empty`, `books`, `name`. `-s 1280x576` renders another screen size. |
| `preview/preview_ops.cpp` | The C++ half of the preview: drives `BookUi` through taps and typing and prints its drawing operations. |
| `preview/render.py` | The Python half: draws those operations (9-slice, glyph images, integer GUI scale) like `Mod.cpp` does. |
| `preview/make_icons.py` | Draws the notebook's own icon `book_newline_*.png` into the resource pack. |
| `bundle_art.py` | Copies the vanilla book art and `font/default8.png` from an extracted vanilla pack into the resource pack (our own `textures/notebook/` folder). |
| `bundle_java_sprites.py` | Copies the Java mod's scroll arrows (MIT) into the resource pack from the Java mod's source folder. |
| `sounds/make_sounds.py` | Synthesises the notebook's own sounds (`open`, `close`, `flip`, `click`) into the pack's `sounds/notebook/`; pure Python, deterministic, tweak and rerun. |
| `dex/make_dex.py` | Generates `mod/src/UiTaskDex.hpp`, the tiny Java class (`notebook.UiTask implements Runnable`) that lets native code run things on the UI thread. Reproduces BedrockTools' dex byte for byte (`--check`), `--verify` is part of `check.sh`. |
| `sounds/fsb5_decode.py` | Python decoder for the game's `.fsb` sounds (FADPCM / PCM16): writes a WAV so you can listen to the official sounds; the independent reference the C++ decoder `mod/src/Fsb5.hpp` is tested against. |
| `gen_lang.py` | Generates `mod/src/LangData.hpp` from the Java mod's language files. |

`packs_state.txt`, `art_layers.txt`, `probe_res.txt` and `events.txt` are written by the mod into its folder on the phone (see `HANDOFF.md`) and are what to ask the owner for.

## What the checks do and do not prove

They run the model, storage, text editing, the bitmap font and the whole `BookUi` (layout, hit tests, typing, pages,
books) on the host, and compile `Mod.cpp` against the real headers. They cannot run the game: touch coordinates,
what the launcher's keyboard sends and the overlay's real rendering still need a device test (`debug_events`
in the mod folder logs `KEY`, `TEXT` and `KEYBOARD` lines to `events.txt`, `probe_res` writes `probe_res.txt`).